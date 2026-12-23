/*
 * NUNCHUK -> ESP-NOW — manette sans fil pour SIGNAL (signal_128x64)
 * Version : 1  (voir CHANGELOG.md ; sauvegardes dans versions/)
 *
 * Cet ESP ne fait QUE lire un Nunchuk Nintendo et diffuser son etat par
 * ESP-NOW. Il n'a besoin d'aucun reseau, d'aucune box, d'aucune adresse MAC
 * saisie a la main : il emet en diffusion et c'est le jeu qui s'accroche au
 * premier emetteur valide qu'il entend (voir PROTOCOLE-SANSFIL.md).
 *
 * ── Pourquoi ESP-NOW et pas autre chose ────────────────────────────────────
 *   Un bouton de saut se juge a la milliseconde. ESP-NOW envoie une trame
 *   802.11 brute, sans association, sans DHCP, sans pile IP : 2 a 5 ms d'un
 *   ESP a l'autre, et une coupure se rattrape a la trame suivante. En WiFi
 *   classique il faudrait une box (un point de panne de plus en installation)
 *   et une reconnexion prend des secondes ; en BLE, la negociation de
 *   connexion et l'intervalle radio ajoutent 15 a 40 ms — sensible au saut.
 *
 * ── Robustesse : ce n'est pas un flux de « fronts » ────────────────────────
 *   On n'envoie PAS « le bouton vient d'etre presse ». On envoie un COMPTEUR
 *   d'appuis, et le jeu regarde de combien il a avance depuis la trame
 *   precedente. Une trame perdue ne fait donc jamais disparaitre un saut :
 *   la suivante rattrape le compte. C'est le seul detail qui separe une
 *   manette agreable d'une manette qui « rate des appuis » en salle.
 *
 * ── Cablage du Nunchuk ─────────────────────────────────────────────────────
 *   Connecteur vu de face, ergot vers le bas :
 *       broche haut-gauche  = SDA        broche haut-droite = 3V3
 *       broche bas-gauche   = GND        broche bas-droite  = SCL
 *   (la broche du milieu ne sert pas)
 *   Un adaptateur « WiiChuck » evite de charcuter le cable. Si l'adaptateur
 *   n'a pas de resistances de tirage, en ajouter deux de 4,7 kOhm entre SDA
 *   et 3V3, et entre SCL et 3V3 : les pull-ups internes de l'ESP sont trop
 *   faibles pour le cable du Nunchuk.
 *   ALIMENTER EN 3V3, jamais en 5 V.
 *
 * Carte : n'importe quel ESP32 / ESP32-S3 (aucune contrainte de broches).
 * Librairies : aucune — Wire et ESP-NOW sont fournis par le coeur ESP32.
 */

#include <Arduino.h>
#include <Wire.h>
#include <WiFi.h>
#include <esp_now.h>
#include <esp_wifi.h>

// ═══════════════════════════════════════════════════════════════════════════
//  REGLAGES
// ═══════════════════════════════════════════════════════════════════════════
// Broches I2C. Valeurs par defaut d'un ESP32-S3 nu ; sur un ESP32 classique
// prendre plutot SDA=21 / SCL=22.
#define PIN_SDA   8
#define PIN_SCL   9
#define I2C_FREQ  100000        // le Nunchuk n'aime pas au-dela de 400 kHz

// Canal radio. DOIT ETRE LE MEME QUE DANS signal_128x64.ino, sinon les deux
// cartes ne s'entendent pas — c'est la panne numero un en ESP-NOW.
#define RADIO_CHANNEL 1

#define SEND_HZ       100       // trames d'etat par seconde en regime normal
#define POLL_MS       5         // periode de lecture du Nunchuk (200 Hz)
#define BTN_DEBOUNCE  15        // ms de stabilite avant de valider un appui

// LED de diagnostic, facultative : allumee = Nunchuk lu ET jeu qui repond,
// clignotement lent = pas de Nunchuk, rapide = Nunchuk ok mais jeu muet.
// Mettre -1 s'il n'y a pas de LED simple sur la carte.
#define STATUS_LED_PIN -1
#define STATUS_LED_ON  HIGH

#define LOG_SERIAL    true
// ═══════════════════════════════════════════════════════════════════════════

// ─── Protocole (copie conforme cote jeu — voir PROTOCOLE-SANSFIL.md) ────────
// Toute modification de cette structure doit etre reportee a l'identique dans
// signal_128x64.ino ET s'accompagner d'une incrementation de PROTO_VER : le
// recepteur refuse les versions qu'il ne connait pas, ce qui evite de passer
// une soiree a debugger une manette qui envoie du charabia.
#define PROTO_MAGIC 0x434E      // "NC" en petit-boutiste
#define PROTO_VER   1

typedef struct __attribute__((packed)) {
    uint16_t magic;
    uint8_t  ver;
    uint8_t  pad;        // numero de manette (0 = la seule) — pour un futur 2 joueurs
    uint32_t seq;        // numero de trame : detecte les doublons et les pertes
    uint8_t  jx, jy;     // manche normalise 0..255, 128 = centre
    uint8_t  buttons;    // bit0 = Z enfonce, bit1 = C enfonce
    uint8_t  cntZ, cntC; // compteurs d'appuis (c'est EUX qui font foi)
    uint8_t  ax, ay, az; // accelerometre (poids fort) — reserve
    uint8_t  flags;      // bit0 = Nunchuk present, bit1 = secousse
} CtrlPacket;

// Trame de retour du jeu : juste de quoi allumer la LED « lien etabli ».
typedef struct __attribute__((packed)) {
    uint16_t magic;
    uint8_t  ver;
    uint8_t  kind;       // 1 = accuse de reception du jeu
} PongPacket;

uint8_t BROADCAST[6] = { 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF };

CtrlPacket pkt;
uint32_t   seq = 0;

// ─── Etat Nunchuk ────────────────────────────────────────────────────────────
#define NUNCHUK_ADDR 0x52

bool     chukOk       = false;
uint32_t lastInitTry  = 0;
uint8_t  rawJX = 128, rawJY = 128;
uint8_t  accX = 128, accY = 128, accZ = 128;

// Centre du manche releve au demarrage : d'un Nunchuk a l'autre le repos se
// promene entre 118 et 138. Sans ce releve, la « frequence » du jeu partirait
// de travers alors que le joueur ne touche a rien.
uint8_t  centerX = 128, centerY = 128;
bool     centered = false;

bool     btnZ = false, btnC = false;         // etats stables
bool     rawZ = false, rawC = false;         // dernieres lectures brutes
uint32_t lastChangeZ = 0, lastChangeC = 0;
uint8_t  cntZ = 0, cntC = 0;                 // compteurs d'appuis

uint32_t lastPong = 0;                       // derniere reponse du jeu
uint32_t lastSend = 0, lastPoll = 0;
uint32_t sentCount = 0;

// ─── Nunchuk : initialisation « sans chiffrement » ──────────────────────────
// La sequence historique (0x40/0x00) renvoie des donnees chiffrees qu'il faut
// decoder octet par octet. La sequence 0xF0/0x55 puis 0xFB/0x00 demande au
// Nunchuk de parler en clair : c'est plus court, plus sur, et c'est ce que
// comprennent aussi les clones tiers.
bool nunchukInit() {
    Wire.beginTransmission(NUNCHUK_ADDR);
    Wire.write(0xF0); Wire.write(0x55);
    if (Wire.endTransmission() != 0) return false;
    delay(5);
    Wire.beginTransmission(NUNCHUK_ADDR);
    Wire.write(0xFB); Wire.write(0x00);
    if (Wire.endTransmission() != 0) return false;
    delay(5);
    return true;
}

// Renvoie faux si la manette n'a pas repondu (debranchee, mal alimentee).
bool nunchukRead() {
    Wire.beginTransmission(NUNCHUK_ADDR);
    Wire.write(0x00);                         // pointer sur le debut du bloc
    if (Wire.endTransmission() != 0) return false;
    delayMicroseconds(200);                   // le Nunchuk a besoin de ce repos

    if (Wire.requestFrom(NUNCHUK_ADDR, 6) != 6) return false;
    uint8_t d[6];
    for (int i = 0; i < 6; i++) d[i] = Wire.read();

    // Un Nunchuk absent laisse le bus a 0xFF ; un Nunchuk qui a perdu son
    // initialisation renvoie du 0x00. Les deux cas doivent etre rejetes,
    // sinon le jeu croit a un manche colle en butee.
    if ((d[0] == 0xFF && d[1] == 0xFF && d[5] == 0xFF) ||
        (d[0] == 0x00 && d[1] == 0x00 && d[5] == 0x00)) return false;

    rawJX = d[0]; rawJY = d[1];
    accX  = d[2]; accY  = d[3]; accZ = d[4];
    // Boutons actifs a l'etat BAS dans la trame.
    rawZ = !(d[5] & 0x01);
    rawC = !(d[5] & 0x02);
    return true;
}

// ─── Anti-rebond des deux boutons ────────────────────────────────────────────
void debounceButtons() {
    uint32_t now = millis();

    if (rawZ != btnZ && (now - lastChangeZ) >= BTN_DEBOUNCE) {
        btnZ = rawZ; lastChangeZ = now;
        if (btnZ) { cntZ++; if (LOG_SERIAL) Serial.printf("[Z] appui #%u\n", cntZ); }
    } else if (rawZ == btnZ) lastChangeZ = now;

    if (rawC != btnC && (now - lastChangeC) >= BTN_DEBOUNCE) {
        btnC = rawC; lastChangeC = now;
        if (btnC) { cntC++; if (LOG_SERIAL) Serial.printf("[C] appui #%u\n", cntC); }
    } else if (rawC == btnC) lastChangeC = now;
}

// Secousse : la norme de l'accelerometre s'ecarte franchement du repos. Pas
// utilise par le jeu aujourd'hui, mais transmis pour ne pas avoir a changer
// le protocole le jour ou on en voudra un verbe de plus.
bool shakeDetected() {
    int dx = (int)accX - 128, dy = (int)accY - 128, dz = (int)accZ - 128;
    return (dx * dx + dy * dy + dz * dz) > 9000;
}

// ─── ESP-NOW ─────────────────────────────────────────────────────────────────
#if ESP_ARDUINO_VERSION_MAJOR >= 3
void onRecv(const esp_now_recv_info_t *info, const uint8_t *data, int len) {
#else
void onRecv(const uint8_t *mac, const uint8_t *data, int len) {
#endif
    if (len < (int)sizeof(PongPacket)) return;
    PongPacket p;
    memcpy(&p, data, sizeof(p));
    if (p.magic != PROTO_MAGIC || p.ver != PROTO_VER || p.kind != 1) return;
    lastPong = millis();
}

void sendState() {
    pkt.magic   = PROTO_MAGIC;
    pkt.ver     = PROTO_VER;
    pkt.pad     = 0;
    pkt.seq     = ++seq;
    pkt.jx      = rawJX;
    pkt.jy      = rawJY;
    pkt.buttons = (btnZ ? 0x01 : 0) | (btnC ? 0x02 : 0);
    pkt.cntZ    = cntZ;
    pkt.cntC    = cntC;
    pkt.ax = accX; pkt.ay = accY; pkt.az = accZ;
    pkt.flags   = (chukOk ? 0x01 : 0) | (shakeDetected() ? 0x02 : 0);
    esp_now_send(BROADCAST, (uint8_t *)&pkt, sizeof(pkt));
    sentCount++;
}

// ─── Setup ───────────────────────────────────────────────────────────────────
void setup() {
    Serial.begin(115200);
    delay(200);
    Serial.println("\nNUNCHUK -> ESP-NOW (manette sans fil pour SIGNAL)");

    if (STATUS_LED_PIN >= 0) pinMode(STATUS_LED_PIN, OUTPUT);

    Wire.begin(PIN_SDA, PIN_SCL, I2C_FREQ);
    chukOk = nunchukInit() && nunchukRead();
    if (chukOk) {
        centerX = rawJX; centerY = rawJY; centered = true;
        Serial.printf("[NUNCHUK] ok — centre releve X=%u Y=%u "
                      "(NE PAS TOUCHER AU MANCHE AU DEMARRAGE)\n", centerX, centerY);
    } else {
        Serial.printf("[NUNCHUK] muet sur SDA=%d SCL=%d — verifier 3V3, GND "
                      "et les tirages 4,7k\n", PIN_SDA, PIN_SCL);
    }

    // Station sans association : la radio est allumee, mais on ne se connecte
    // a rien. C'est exactement ce dont ESP-NOW a besoin.
    WiFi.mode(WIFI_STA);
    WiFi.disconnect();
    esp_wifi_set_ps(WIFI_PS_NONE);            // pas de sommeil radio = pas de gigue
    esp_wifi_set_channel(RADIO_CHANNEL, WIFI_SECOND_CHAN_NONE);
    Serial.print("[WiFi] MAC emetteur : "); Serial.println(WiFi.macAddress());
    Serial.printf("[WiFi] canal %d\n", RADIO_CHANNEL);

    if (esp_now_init() != ESP_OK) {
        Serial.println("[ESP-NOW] init impossible - redemarrage dans 3 s");
        delay(3000); ESP.restart();
    }
    esp_now_register_recv_cb(onRecv);

    // Diffusion : aucune MAC a saisir, aucune manipulation avant le spectacle.
    // C'est le jeu qui choisit a qui il obeit (premier emetteur valide entendu).
    esp_now_peer_info_t peer = {};
    memcpy(peer.peer_addr, BROADCAST, 6);
    peer.channel = RADIO_CHANNEL;
    peer.encrypt = false;
    if (esp_now_add_peer(&peer) != ESP_OK) Serial.println("[ESP-NOW] peer diffusion refuse");
    else                                   Serial.println("[ESP-NOW] diffusion prete");
}

// ─── Loop ────────────────────────────────────────────────────────────────────
void loop() {
    uint32_t now = millis();

    // 1) Lecture du Nunchuk a 200 Hz. S'il ne repond pas, on retente son
    //    initialisation deux fois par seconde : debrancher/rebrancher la
    //    manette en cours de soiree doit se rattraper tout seul.
    if (now - lastPoll >= POLL_MS) {
        lastPoll = now;
        bool ok = nunchukRead();
        if (!ok && (now - lastInitTry) > 500) {
            lastInitTry = now;
            chukOk = nunchukInit() && nunchukRead();
            if (chukOk && !centered) { centerX = rawJX; centerY = rawJY; centered = true; }
        } else if (ok) {
            chukOk = true;
        }
        if (chukOk) debounceButtons();
        else { rawZ = rawC = false; btnZ = btnC = false; rawJX = centerX; rawJY = centerY; }
    }

    // 2) Emission : a cadence fixe, MAIS immediatement des qu'un bouton change.
    //    Un saut ne doit pas attendre la prochaine trame periodique — c'est la
    //    difference entre 2 ms et 10 ms de latence sur le seul geste qui compte.
    static uint8_t lastSentZ = 0, lastSentC = 0;
    bool urgent = (cntZ != lastSentZ) || (cntC != lastSentC);
    if (urgent || (now - lastSend) >= (1000 / SEND_HZ)) {
        lastSend  = now;
        lastSentZ = cntZ; lastSentC = cntC;
        sendState();
    }

    // 3) LED de diagnostic : l'etat du lien se lit sans ordinateur.
    if (STATUS_LED_PIN >= 0) {
        bool linked = (now - lastPong) < 1500;
        bool on;
        if (!chukOk)      on = (now / 500) & 1;      // clignotement lent : pas de manette
        else if (!linked) on = (now / 120) & 1;      // rapide : manette ok, jeu muet
        else              on = true;                 // fixe : tout va bien
        digitalWrite(STATUS_LED_PIN, on ? STATUS_LED_ON : !STATUS_LED_ON);
    }

    // 4) Trace periodique : de quoi diagnostiquer sans debrancher quoi que ce soit.
    static uint32_t lastLog = 0;
    if (LOG_SERIAL && now - lastLog >= 2000) {
        lastLog = now;
        Serial.printf("[ETAT] nunchuk %s | manche %3u/%3u | Z%u C%u | trames %lu | jeu %s\n",
                      chukOk ? "ok" : "ABSENT", rawJX, rawJY, cntZ, cntC,
                      (unsigned long)sentCount,
                      (now - lastPong) < 1500 ? "en ligne" : "silencieux");
    }

    delay(1);
}
