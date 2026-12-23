/*
 * MANETTE CAPTEURS -> ESP-NOW — pilote sans fil de MATRICE EFFETS
 * Version : 1  (voir CHANGELOG.md ; sauvegardes dans versions/)
 *
 * Cet ESP ne fait QUE lire des entrees et diffuser leur etat par ESP-NOW. Il
 * n'a besoin d'aucun reseau ni MAC saisie a la main : il emet en diffusion, et
 * c'est le recepteur (matrice_effets.ino) qui s'accroche au premier emetteur
 * valide qu'il entend.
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
#define RADIO_CHANNEL 1
#define SEND_HZ       50        // trames d'etat par seconde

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
              EFF_VIE, EFF_CUBE, EFF_LIGNE, EFF_CADRE, EFF_FORME,
              EFF_CARRE, EFF_TUNNEL, EFF_STROBE, EFF_COUNT };

// Effets en service : le bouton SUIVANT et la demo ne cyclent que sur ceux-la.
// CARRE/TUNNEL/STROBE restent dans le code (recepteur) mais ne sont pas proposes.
// DOIT etre identique cote recepteur.
#define EFF_ACTIVE 22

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

    // Station sans association : radio allumee, connectee a rien — le regime
    // dont ESP-NOW a besoin.
    WiFi.mode(WIFI_STA);
    WiFi.disconnect();
    esp_wifi_set_ps(WIFI_PS_NONE);
    esp_wifi_set_channel(RADIO_CHANNEL, WIFI_SECOND_CHAN_NONE);
    Serial.print("[WiFi] MAC emetteur : "); Serial.println(WiFi.macAddress());
    Serial.printf("[WiFi] canal %d\n", RADIO_CHANNEL);

    if (esp_now_init() != ESP_OK) {
        Serial.println("[ESP-NOW] init impossible - redemarrage dans 3 s");
        delay(3000); ESP.restart();
    }
    esp_now_register_recv_cb(onRecv);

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
