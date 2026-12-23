/*
 * MANETTE CAPTEURS -> ESP-NOW (+ OSC/TouchDesigner) — pilote sans fil
 * Version : 18  (voir CHANGELOG.md ; sauvegardes dans versions/)
 *
 * Cet ESP lit des entrees (boutons + pot) et : (1) diffuse leur etat par ESP-NOW
 * aux matrices — appairage automatique, aucune MAC a saisir ; (2) EN OPTION, se
 * connecte a la box et envoie le meme etat en OSC (UDP) a TouchDesigner, comme
 * une manette MIDI sans fil. Les deux fonctionnent EN MEME TEMPS.
 *
 * ── Quand veux-tu le mode OSC ? (activation A LA DEMANDE) ────────────────────
 *   Le mode OSC change le canal radio de TOUT le systeme (voir plus bas), donc on
 *   ne l'allume PAS a chaque boot : il faut MAINTENIR le bouton WIFI_BOOT_BUTTON
 *   (defaut = GLITCH/GPIO16) enfonce pendant le reset. Sinon -> ESP-NOW seul,
 *   comportement habituel. Le moniteur serie confirme le mode choisi au demarrage.
 *
 * ── ESP-NOW + WiFi : LE point a comprendre ──────────────────────────────────
 *   Une seule radio 2,4 GHz -> ESP-NOW et le WiFi de la box partagent le meme
 *   CANAL. En se connectant, c'est la BOX qui impose le canal. Il faut donc que
 *   TOUS les ESP (matrices) soient sur CE canal : au boot, la manette imprime le
 *   canal obtenu ; reporte-le dans RADIO_CHANNEL de matrice_effets.ino (ou fixe
 *   ta box sur un canal 2,4 GHz stable). WIFI_ENABLE=0 = ancien comportement.
 *
 * ── Entrees ─────────────────────────────────────────────────────────────────
 *   4 BOUTONS + 1 POTENTIOMETRE (config minimale, broche -> role) :
 *       12 -> SUIVANT    (effet suivant)
 *       14 -> PRECEDENT  (effet precedent)
 *       27 -> VARIANTE   (variante de l'effet en cours, MEMORISEE par effet)
 *       16 -> GLITCH     (bascule la surcouche glitch ON/OFF)
 *     Tout se declenche A L'APPUI (front descendant), pas au relachement.
 *     Effet, variante et etat glitch sont un ETAT renvoye ~50 fois par seconde :
 *     une trame perdue est sans consequence.
 *
 *       POT (GPIO4) -> quand GLITCH est OFF : reglage de l'effet en cours ;
 *                      quand GLITCH est ON  : intensite des glitchs.
 *
 *   Pas de capteurs A/B ici (SENSOR_COUNT 0) : vitesse et couleur restent aux
 *   valeurs medianes cote recepteur. On pourra les recabler plus tard.
 *
 * ── Cablage des boutons ─────────────────────────────────────────────────────
 *   Chaque bouton entre sa broche et GND. Le pull-up interne suffit (pas de
 *   panneau LED a cote ici), donc rien a ajouter : appui = niveau BAS.
 *
 * ── Cablage des capteurs resistifs (pont diviseur) ──────────────────────────
 *   Comme le capteur de contact deja fait : le capteur et une resistance fixe
 *   forment un pont, on lit le milieu sur une broche ADC.
 *
 *       3V3 --- CAPTEUR ---+--- (broche ADC)
 *                          |
 *                         R_FIXE --- GND
 *
 *   R_FIXE ~= la resistance mediane du capteur (ex. 10k pour un FSR courant,
 *   ou n'importe quelle valeur pour degrossir puis affiner a la calibration).
 *   Un potentiometre se cable directement : extremites sur 3V3 et GND, curseur
 *   sur la broche ADC — pas de R_FIXE.
 *   IMPORTANT : n'utiliser que des broches ADC1 si la radio est active
 *   (ADC2 est monopolise par le WiFi). Sur ESP32-S3, GPIO 1..10 = ADC1.
 *
 * Carte : n'importe quel ESP32 / ESP32-S3.
 * Librairies : aucune — Wire, WiFi et ESP-NOW sont fournis par le coeur ESP32.
 */

#include <Arduino.h>
#include <WiFi.h>
#include <WiFiUdp.h>
#include <esp_now.h>
#include <esp_wifi.h>

// ═══════════════════════════════════════════════════════════════════════════
//  REGLAGES
// ═══════════════════════════════════════════════════════════════════════════
// Configuration MINIMALE : 4 boutons + 1 potentiometre (pas de capteurs A/B).
// Les 4 boutons naviguent et commandent ; il n'y a pas de selection directe
// d'effet (on parcourt les effets avec SUIVANT / PRECEDENT).
// Valeurs pour un ESP32-S3 ; adapte-les a TES 4 broches si besoin.
#define BTN_NEXT     18         // -> effet SUIVANT
#define BTN_PREV     5         // -> effet PRECEDENT
#define BTN_VARIANT  17         // -> VARIANTE de l'effet en cours (memorisee par effet)
#define BTN_GLITCH   16         // -> bascule la surcouche GLITCH (ON/OFF)
#define BTN_DEBOUNCE_MS 25

// Broches ADC des 2 capteurs resistifs (ADC1 obligatoire avec la radio).
#define PIN_SENSOR_A 1          // -> vitesse
#define PIN_SENSOR_B 2          // -> couleur

// Calibration des capteurs : bornes brutes (0..4095) qui correspondent au 0 et
// au 255 envoyes. A relever au moniteur serie (les valeurs brutes sont
// tracees) puis a reporter ici. Inverser MIN et MAX retourne le sens.
#define SENSOR_A_MIN 200
#define SENSOR_A_MAX 3900
#define SENSOR_B_MIN 200
#define SENSOR_B_MAX 3900
#define SENSOR_SMOOTH 0.20f     // lissage exponentiel (0 = fige, 1 = brut)

// Nombre de capteurs resistifs A/B cables. 0 = aucun (config minimale) : le
// recepteur garde alors vitesse/couleur medianes. Passer a 1 ou 2 le jour ou
// tu recables les capteurs sur PIN_SENSOR_A / _B.
#define SENSOR_COUNT 0

// Potentiometre : 3e reglage continu qui modifie l'effet en cours.
// IMPORTANT : sur ESP32 CLASSIQUE, il DOIT etre sur une broche ADC1
// (32/33/34/35/36/39) : l'ADC2 (dont GPIO4) est INUTILISABLE quand la radio est
// allumee. GPIO34 = entree seule, parfait pour un pot. (Sur ESP32-S3, ADC1 =
// GPIO 1..10.) Extremites du pot sur 3V3 et GND, curseur sur PIN_POT.
// Mettre POT_ENABLE a 0 s'il n'est pas cable.
#define POT_ENABLE 1
#define PIN_POT    34           // ADC1 (ESP32 classique). PAS GPIO4 (=ADC2, mort avec la radio)
#define POT_MIN    80           // bornes brutes (0..4095), a caler au moniteur serie
#define POT_MAX    4000

// Canal radio. DOIT ETRE LE MEME QUE DANS matrice_effets.ino.
// ATTENTION avec WIFI_ENABLE : quand la manette se connecte a ta box, c'est LA
// BOX qui impose le canal. ESP-NOW et le WiFi partageant la meme radio, TOUS les
// ESP (matrice comprise) doivent alors etre sur CE canal. Au demarrage, la
// manette imprime le canal reel obtenu : reporte-le ici ET dans matrice_effets.ino
// (ou fixe ta box sur un canal 2,4 GHz stable et mets-le partout).
#define RADIO_CHANNEL 1
#define SEND_HZ       50        // trames d'etat par seconde

// ═══════════════════════════════════════════════════════════════════════════
//  LIAISON PC — OSC vers TouchDesigner (V16, en PLUS de l'ESP-NOW)
// ═══════════════════════════════════════════════════════════════════════════
// La manette continue de piloter les matrices en ESP-NOW ET, si WIFI_ENABLE=1,
// se connecte a ta box pour envoyer son etat en OSC (UDP) a l'ordi qui fait
// tourner TouchDesigner. Cote TD : un « OSC In CHOP » qui ecoute OSC_PORT ; les
// adresses ci-dessous (/manette/...) deviennent des canaux.
//   Continu (chaque trame)  : /manette/pot /sensorA /sensorB (float 0..1),
//                             /manette/effet /variante /glitch /boutons (int)
//   Impulsion (a l'appui)   : /manette/next /prev /variante_trig /glitch_trig (int 1)
// Mets WIFI_ENABLE a 0 pour retirer completement la partie WiFi/OSC du binaire
// (ancien comportement, ESP-NOW seul).
#define WIFI_ENABLE   1
#define WIFI_SSID     "TON_RESEAU_WIFI"      // <-- a remplir (2,4 GHz)
#define WIFI_PASS     "TON_MOT_DE_PASSE"     // <-- a remplir
#define PC_IP         "192.168.1.20"         // <-- IP de l'ordi TouchDesigner
#define OSC_PORT      9000                    // port ecoute par le OSC In CHOP
#define OSC_HZ        50                      // cadence d'envoi OSC (continu)
#define WIFI_TIMEOUT_MS 8000                  // au-dela : on continue en ESP-NOW seul

// ── Activation A LA DEMANDE (pas a chaque boot) ─────────────────────────────
// Le mode OSC/TouchDesigner change le canal radio de TOUT le systeme : on ne
// veut donc PAS l'activer par defaut. Regle : on n'allume le WiFi/OSC QUE si un
// bouton est MAINTENU ENFONCE pendant le reset/mise sous tension. Sinon la
// manette demarre normalement (ESP-NOW seul, canal RADIO_CHANNEL).
//   -> quand tu veux bosser dans TD : maintiens WIFI_BOOT_BUTTON et appuie sur
//      RESET (ou branche l'alim), garde-le ~1 s, relache. Le moniteur serie
//      confirme « mode OSC ».
// Mets WIFI_BOOT_BUTTON a -1 pour revenir a l'ancien reflexe « WiFi toujours ON
// au boot ». WIFI_BOOT_HOLD_MS = duree d'appui exigee (anti-faux positif).
#define WIFI_BOOT_BUTTON  BTN_GLITCH          // bouton a maintenir au boot (GPIO 16)
#define WIFI_BOOT_HOLD_MS 400

// LED de diagnostic facultative (-1 si absente) : fixe = recepteur en ligne,
// clignotement = recepteur muet.
#define STATUS_LED_PIN -1
#define STATUS_LED_ON  HIGH

#define LOG_SERIAL    true
// ═══════════════════════════════════════════════════════════════════════════

// ─── Protocole (copie conforme cote recepteur) ──────────────────────────────
#define PROTO_MAGIC 0x4D45      // "EM" (Effets Matrice)
#define PROTO_VER   2

// Ordre IDENTIQUE au recepteur (l'index d'effet est transmis tel quel).
enum Effect { EFF_ONDE = 0, EFF_VERTICAL, EFF_OSCILLO, EFF_SPECTRE,
              EFF_ECLAIRS, EFF_ZONES, EFF_VISAGE, EFF_CIEL, EFF_ECLIPSE,
              EFF_VBLOCKS, EFF_POINTS,
              EFF_FEN_CONTOURS, EFF_FEN_NAPPES, EFF_FEN_DIAG, EFF_FEN_DAMIER, EFF_FEN_GRILLE, EFF_FEN_THRESH,
              EFF_VIE, EFF_CUBE, EFF_LIGNE, EFF_CADRE, EFF_FORME, EFF_JEU,
              EFF_CARRE, EFF_TUNNEL, EFF_STROBE, EFF_COUNT };

// Effets en service : le bouton SUIVANT et la demo ne cyclent que sur ceux-la.
// CARRE/TUNNEL/STROBE restent dans le code (recepteur) mais ne sont pas proposes.
// DOIT etre identique cote recepteur.
#define EFF_ACTIVE 23

typedef struct __attribute__((packed)) {
    uint16_t magic;
    uint8_t  ver;
    uint8_t  variant;   // compteur de variante (bouton VARIANTE, +1 par appui)
    uint32_t seq;
    uint8_t  effect;    // 0..6 : effet courant (etat latche)
    uint8_t  buttons;   // bitmap des boutons enfonces (diagnostic)
    uint8_t  sensorA;   // capteur -> vitesse (0..255)
    uint8_t  sensorB;   // capteur -> couleur / parametre (0..255)
    uint8_t  flags;     // bit0 = capteurs valides, bit1 = potentiometre valide
    uint8_t  pot;       // potentiometre -> 3e reglage (0..255)
} CtrlPacket;

typedef struct __attribute__((packed)) {
    uint16_t magic;
    uint8_t  ver;
    uint8_t  kind;      // 1 = accuse de reception du recepteur
} PongPacket;

uint8_t    BROADCAST[6] = { 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF };
CtrlPacket pkt;
uint32_t   seq = 0;

// ─── Boutons ─────────────────────────────────────────────────────────────────
#define NBTN 4
// roles : -1 = suivant ; -4 = precedent ; -2 = variante ; -3 = glitch.
const uint8_t BTN_PIN[NBTN]  = { BTN_NEXT, BTN_PREV, BTN_VARIANT, BTN_GLITCH };
const int8_t  BTN_ROLE[NBTN] = {   -1,       -4,        -2,          -3      };
bool     btnState[NBTN]  = { 0 };
uint32_t btnChange[NBTN] = { 0 };
uint8_t  curEffect = EFF_ONDE;         // effet courant (latche)
bool     glitchOn  = false;            // surcouche glitch (bascule par BTN_GLITCH)
// Variante MEMORISEE PAR EFFET : revenir sur un effet retrouve sa variante.
uint8_t  variantOf[EFF_COUNT] = { 0 };

// ─── Capteurs ────────────────────────────────────────────────────────────────
float    filtA = 0, filtB = 0, filtP = 0;
uint16_t rawA = 0, rawB = 0, rawP = 0; // dernieres valeurs brutes (pour la calib)

uint32_t lastPong = 0;
uint32_t lastSend = 0, lastPoll = 0;
uint32_t sentCount = 0;

// Lit un capteur, lisse, et projette [MIN..MAX] sur 0..255 (avec inversion
// possible si MIN > MAX).
uint8_t readSensor(int pin, float &filt, uint16_t &raw, int mn, int mx) {
    raw = analogRead(pin);
    filt += (raw - filt) * SENSOR_SMOOTH;
    long v = map((long)filt, mn, mx, 0, 255);
    return (uint8_t)constrain(v, 0, 255);
}

// ─── OSC / TouchDesigner (UDP) ───────────────────────────────────────────────
// Encodage OSC fait a la main (aucune librairie) : une adresse (chaine 0-remplie
// a un multiple de 4), un type-tag (",i" ou ",f", meme regle), puis l'argument
// en big-endian. Un message = un paquet UDP ; TD s'en accommode tres bien.
#if WIFI_ENABLE
WiFiUDP  udp;
bool     wifiUp = false;

static void oscPad(uint8_t *b, int &n, const char *s) {
    int len = strlen(s);
    memcpy(b + n, s, len); n += len;
    b[n++] = 0;
    while (n & 3) b[n++] = 0;      // bourrage a un multiple de 4
}
static void oscBE32(uint8_t *b, int &n, uint32_t v) {
    b[n++] = (v >> 24) & 0xFF; b[n++] = (v >> 16) & 0xFF;
    b[n++] = (v >> 8) & 0xFF;  b[n++] = v & 0xFF;
}
static void oscSendInt(const char *addr, int32_t v) {
    if (!wifiUp) return;
    uint8_t b[64]; int n = 0;
    oscPad(b, n, addr); oscPad(b, n, ",i"); oscBE32(b, n, (uint32_t)v);
    udp.beginPacket(PC_IP, OSC_PORT); udp.write(b, n); udp.endPacket();
}
static void oscSendFloat(const char *addr, float f) {
    if (!wifiUp) return;
    uint8_t b[64]; int n = 0;
    uint32_t iv; memcpy(&iv, &f, 4);
    oscPad(b, n, addr); oscPad(b, n, ",f"); oscBE32(b, n, iv);
    udp.beginPacket(PC_IP, OSC_PORT); udp.write(b, n); udp.endPacket();
}
#endif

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

void sendState(uint8_t sa, uint8_t sb, uint8_t pv, uint8_t variant, uint8_t btnMask) {
    pkt.magic   = PROTO_MAGIC;
    pkt.ver     = PROTO_VER;
    pkt.variant = variant;
    pkt.seq     = ++seq;
    pkt.effect  = curEffect;
    pkt.buttons = btnMask;
    pkt.sensorA = sa;
    pkt.sensorB = sb;
    pkt.flags   = ((SENSOR_COUNT > 0) ? 0x01 : 0x00)
                | (POT_ENABLE ? 0x02 : 0x00)
                | (glitchOn   ? 0x04 : 0x00);
    pkt.pot     = pv;
    esp_now_send(BROADCAST, (uint8_t *)&pkt, sizeof(pkt));
    sentCount++;
}

// ─── Setup ───────────────────────────────────────────────────────────────────
void setup() {
    Serial.begin(115200);
    delay(200);
    Serial.println("\nMANETTE CAPTEURS -> ESP-NOW (pilote de MATRICE EFFETS)");

    for (int i = 0; i < NBTN; i++) pinMode(BTN_PIN[i], INPUT_PULLUP);
    if (STATUS_LED_PIN >= 0) pinMode(STATUS_LED_PIN, OUTPUT);

    analogReadResolution(12);
#if SENSOR_COUNT > 0
    analogSetPinAttenuation(PIN_SENSOR_A, ADC_11db);
    filtA = analogRead(PIN_SENSOR_A);
#endif
#if SENSOR_COUNT > 1
    analogSetPinAttenuation(PIN_SENSOR_B, ADC_11db);
    filtB = analogRead(PIN_SENSOR_B);
#endif
#if POT_ENABLE
    analogSetPinAttenuation(PIN_POT, ADC_11db);
    filtP = analogRead(PIN_POT);
#endif

    WiFi.mode(WIFI_STA);
    Serial.print("[WiFi] MAC emetteur : "); Serial.println(WiFi.macAddress());

#if WIFI_ENABLE
    // 0) Mode OSC seulement SUR DEMANDE : bouton maintenu au boot. Les boutons
    //    sont deja en INPUT_PULLUP (appui = LOW). WIFI_BOOT_BUTTON = -1 -> WiFi
    //    toujours demande. Sinon on exige un appui tenu WIFI_BOOT_HOLD_MS.
    bool wifiRequested = (WIFI_BOOT_BUTTON < 0);
    if (WIFI_BOOT_BUTTON >= 0 && digitalRead(WIFI_BOOT_BUTTON) == LOW) {
        uint32_t th = millis();
        while (digitalRead(WIFI_BOOT_BUTTON) == LOW && millis() - th < WIFI_BOOT_HOLD_MS) delay(10);
        wifiRequested = (millis() - th >= WIFI_BOOT_HOLD_MS);
    }
    if (!wifiRequested) {
        // Demarrage normal : ESP-NOW seul, canal force (comme avant).
        WiFi.disconnect();
        esp_wifi_set_ps(WIFI_PS_NONE);
        esp_wifi_set_channel(RADIO_CHANNEL, WIFI_SECOND_CHAN_NONE);
        Serial.printf("[MODE] ESP-NOW seul, canal %d  (maintiens le bouton GLITCH au reset pour le mode OSC)\n",
                      RADIO_CHANNEL);
    } else {
    Serial.println("[MODE] OSC/TouchDesigner demande -> connexion a la box");
    // 1) On se connecte a la box AVANT d'initialiser ESP-NOW. La connexion fixe
    //    le canal radio : ESP-NOW se calera dessus (peer.channel = 0 = canal
    //    courant). On NE force PAS le canal et on NE fait PAS WiFi.disconnect().
    WiFi.begin(WIFI_SSID, WIFI_PASS);
    Serial.printf("[WiFi] connexion a \"%s\" ", WIFI_SSID);
    uint32_t t0 = millis();
    while (WiFi.status() != WL_CONNECTED && millis() - t0 < WIFI_TIMEOUT_MS) {
        delay(250); Serial.print('.');
    }
    wifiUp = (WiFi.status() == WL_CONNECTED);
    esp_wifi_set_ps(WIFI_PS_NONE);          // pas de veille : ESP-NOW reste reactif
    if (wifiUp) {
        udp.begin(OSC_PORT + 1);            // port local d'emission (au choix)
        Serial.printf("\n[WiFi] OK  IP=%s  canal=%d\n",
                      WiFi.localIP().toString().c_str(), WiFi.channel());
        Serial.printf("[OSC] envoi vers %s:%d  (adresses /manette/...)\n", PC_IP, OSC_PORT);
        Serial.printf("[!!] Canal impose par la box = %d -> mets RADIO_CHANNEL=%d\n"
                      "     dans matrice_effets.ino et TOUS les ESP, sinon l'ESP-NOW ne passera plus.\n",
                      WiFi.channel(), WiFi.channel());
    } else {
        // Echec box : on retombe sur l'ancien regime (ESP-NOW seul, canal force).
        WiFi.disconnect();
        esp_wifi_set_channel(RADIO_CHANNEL, WIFI_SECOND_CHAN_NONE);
        Serial.printf("\n[WiFi] echec — ESP-NOW seul sur le canal %d\n", RADIO_CHANNEL);
    }
    }  // fin du mode OSC demande
#else
    // Station sans association : radio allumee, connectee a rien — le regime
    // dont ESP-NOW a besoin quand on ne parle pas a l'ordi.
    WiFi.disconnect();
    esp_wifi_set_ps(WIFI_PS_NONE);
    esp_wifi_set_channel(RADIO_CHANNEL, WIFI_SECOND_CHAN_NONE);
    Serial.printf("[WiFi] canal %d (ESP-NOW seul)\n", RADIO_CHANNEL);
#endif

    if (esp_now_init() != ESP_OK) {
        Serial.println("[ESP-NOW] init impossible - redemarrage dans 3 s");
        delay(3000); ESP.restart();
    }
    esp_now_register_recv_cb(onRecv);

    esp_now_peer_info_t peer = {};
    memcpy(peer.peer_addr, BROADCAST, 6);
    // channel 0 = « canal courant » : indispensable quand on est connecte a la
    // box (le canal est alors celui de la box, pas RADIO_CHANNEL).
#if WIFI_ENABLE
    peer.channel = wifiUp ? 0 : RADIO_CHANNEL;
#else
    peer.channel = RADIO_CHANNEL;
#endif
    peer.encrypt = false;
    if (esp_now_add_peer(&peer) != ESP_OK) Serial.println("[ESP-NOW] peer diffusion refuse");
    else                                   Serial.println("[ESP-NOW] diffusion prete");
}

// ─── Loop ────────────────────────────────────────────────────────────────────
void loop() {
    uint32_t now = millis();

    // 1) Boutons : anti-rebond par bouton. L'ACTION SE FAIT A L'APPUI (front
    //    descendant), jamais au relachement. Selon le role : choisir un effet,
    //    passer au suivant, ou incrementer la variante.
    uint8_t btnMask = 0;
    for (int i = 0; i < NBTN; i++) {
        bool pressed = (digitalRead(BTN_PIN[i]) == LOW);
        if (pressed) btnMask |= (1 << i);
        if (pressed != btnState[i] && (now - btnChange[i]) >= BTN_DEBOUNCE_MS) {
            btnState[i] = pressed;
            btnChange[i] = now;
            if (pressed) {                                  // <-- a l'appui
                int8_t role = BTN_ROLE[i];
                if      (role == -1) curEffect = (curEffect + 1) % EFF_ACTIVE;              // suivant
                else if (role == -4) curEffect = (curEffect + EFF_ACTIVE - 1) % EFF_ACTIVE; // precedent
                else if (role == -2) variantOf[curEffect]++;   // variante de l'effet courant
                else if (role == -3) glitchOn = !glitchOn;     // bascule le glitch
#if WIFI_ENABLE
                // Impulsion OSC (facon note-on MIDI) : 1 a l'appui.
                oscSendInt(role == -1 ? "/manette/next"
                         : role == -4 ? "/manette/prev"
                         : role == -2 ? "/manette/variante_trig"
                                      : "/manette/glitch_trig", 1);
#endif
                if (LOG_SERIAL) Serial.printf("[BOUTON] pin %u -> effet %u | variante %u | glitch %s\n",
                                              BTN_PIN[i], curEffect, variantOf[curEffect],
                                              glitchOn ? "ON" : "off");
            }
        }
    }

    // 2) Capteurs + potentiometre (a la cadence d'envoi).
    uint8_t sa = 128, sb = 128, pv = 128;
#if SENSOR_COUNT > 0
    sa = readSensor(PIN_SENSOR_A, filtA, rawA, SENSOR_A_MIN, SENSOR_A_MAX);
#endif
#if SENSOR_COUNT > 1
    sb = readSensor(PIN_SENSOR_B, filtB, rawB, SENSOR_B_MIN, SENSOR_B_MAX);
#endif
#if POT_ENABLE
    pv = readSensor(PIN_POT, filtP, rawP, POT_MIN, POT_MAX);
#endif

    // 3) Emission a cadence fixe.
    if (now - lastSend >= (1000 / SEND_HZ)) {
        lastSend = now;
        sendState(sa, sb, pv, variantOf[curEffect], btnMask);
    }

#if WIFI_ENABLE
    // 3b) Etat continu en OSC vers TouchDesigner (independant de l'ESP-NOW).
    static uint32_t lastOsc = 0;
    if (wifiUp && now - lastOsc >= (1000 / OSC_HZ)) {
        lastOsc = now;
        oscSendFloat("/manette/pot",     pv / 255.0f);
        oscSendFloat("/manette/sensorA", sa / 255.0f);
        oscSendFloat("/manette/sensorB", sb / 255.0f);
        oscSendInt  ("/manette/effet",    curEffect);
        oscSendInt  ("/manette/variante", variantOf[curEffect]);
        oscSendInt  ("/manette/glitch",   glitchOn ? 1 : 0);
        oscSendInt  ("/manette/boutons",  btnMask);
    }
    // Lien box tombe puis revenu : on tient wifiUp a jour.
    static uint32_t lastWchk = 0;
    if (now - lastWchk >= 1000) {
        lastWchk = now;
        wifiUp = (WiFi.status() == WL_CONNECTED);
    }
#endif

    // 4) LED de diagnostic : l'etat du lien se lit sans ordinateur.
    if (STATUS_LED_PIN >= 0) {
        bool linked = (now - lastPong) < 1500;
        bool on = linked ? true : ((now / 250) & 1);
        digitalWrite(STATUS_LED_PIN, on ? STATUS_LED_ON : !STATUS_LED_ON);
    }

    // 5) Trace periodique : les valeurs BRUTES servent a caler les MIN/MAX.
    static uint32_t lastLog = 0;
    if (LOG_SERIAL && now - lastLog >= 1000) {
        lastLog = now;
        Serial.printf("[ETAT] effet %u var %u | bruts A=%u B=%u P=%u -> A=%u B=%u P=%u | trames %lu | recepteur %s\n",
                      curEffect, variantOf[curEffect], rawA, rawB, rawP, sa, sb, pv,
                      (unsigned long)sentCount,
                      (now - lastPong) < 1500 ? "en ligne" : "silencieux");
    }

    delay(2);
}
