// ═══════════════════════════════════════════════════════════════════════════
//  T_manette — manette de test pour l'installation en T (5 matrices, 3 ESP)
// ═══════════════════════════════════════════════════════════════════════════
//  Role : lire 4 boutons directionnels et diffuser l'etat par ESP-NOW en
//  broadcast (aucun appairage). Le MAITRE (T_horizontal) ecoute et deplace le
//  joueur ; l'ESCLAVE (T_vertical) suit via l'etat rediffuse par le maitre.
//
//  Cible : la meme carte que ta manette actuelle (ESP32 classique).
//  FQBN   : esp32:esp32:esp32
//
//  IMPORTANT : le bloc PROTOCOLE ci-dessous doit rester IDENTIQUE dans les
//  trois sketches (T_manette / T_horizontal / T_vertical).
// ═══════════════════════════════════════════════════════════════════════════
#include <WiFi.h>
#include <esp_now.h>
#include <esp_wifi.h>

// ─── Reglages ────────────────────────────────────────────────────────────────
#define RADIO_CHANNEL 1          // DOIT etre identique dans les 3 sketches
#define SEND_HZ       50         // trames par seconde

// 4 boutons, cables entre la broche et GND, pull-up interne -> appui = BAS.
// Broches 14/25/26/27 : toutes sures sur ESP32 classique (pas de strapping).
// Roles dans le jeu "Maillon" (bits de InputPacket, ordre inchange) :
//   bit0 = SAUT     (mur -> mur d'en face, au rythme de la charge)
//   bit1 = RECOMMENCER (reinitialise la course pour optimiser son score)
//   bit2 = FREIN    (en l'air : arc plus haut / plus lent, pour viser un item)
//   bit3 = POUSSEE  (en l'air : traversee plus rapide / plus plate)
#define PIN_UP     14      // bit0 SAUT
#define PIN_DOWN   25      // bit1 RECOMMENCER
#define PIN_LEFT   27      // bit2 FREIN
#define PIN_RIGHT  26      // bit3 POUSSEE

// LED de vie facultative (clignote a chaque envoi). -1 = aucune.
#define PIN_LED    -1

// ─── Protocole (GARDER IDENTIQUE dans les 3 sketches) ────────────────────────
#define GAME_MAGIC 0x5447        // "TG" (T Game)
#define GAME_VER   3

// Manette -> maitre. type = 1.
typedef struct __attribute__((packed)) {
    uint16_t magic;
    uint8_t  ver;
    uint8_t  type;      // 1 = entree manette
    uint32_t seq;
    uint8_t  buttons;   // bit0 HAUT, bit1 BAS, bit2 GAUCHE, bit3 DROITE, bit4 action
} InputPacket;

// Maitre -> esclave(s). type = 2. (Presente ici pour reference ; non emis.)
typedef struct __attribute__((packed)) {
    uint16_t magic;
    uint8_t  ver;
    uint8_t  type;      // 2 = etat de jeu
    uint32_t seq;       // compteur de frame (synchro des animations)
    int16_t  playerX;   // position joueur, repere logique du T
    int16_t  playerY;
    uint8_t  hue;
    uint8_t  flags;
} StatePacket;

// ─── Radio ───────────────────────────────────────────────────────────────────
static uint8_t BCAST[6] = { 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF };
static uint32_t seq = 0;

void radioInit() {
    WiFi.mode(WIFI_STA);
    WiFi.disconnect();
    esp_wifi_set_ps(WIFI_PS_NONE);
    esp_wifi_set_channel(RADIO_CHANNEL, WIFI_SECOND_CHAN_NONE);
    Serial.print("[MANETTE] MAC : "); Serial.println(WiFi.macAddress());

    if (esp_now_init() != ESP_OK) { Serial.println("[MANETTE] init ESP-NOW impossible"); return; }
    esp_now_peer_info_t peer = {};
    memcpy(peer.peer_addr, BCAST, 6);
    peer.channel = RADIO_CHANNEL;
    peer.encrypt = false;
    esp_now_add_peer(&peer);
    Serial.printf("[MANETTE] diffusion sur le canal %d\n", RADIO_CHANNEL);
}

void setup() {
    Serial.begin(115200);
    delay(200);
    Serial.println("\nT_manette — 4 boutons -> ESP-NOW");
    pinMode(PIN_UP, INPUT_PULLUP);
    pinMode(PIN_DOWN, INPUT_PULLUP);
    pinMode(PIN_LEFT, INPUT_PULLUP);
    pinMode(PIN_RIGHT, INPUT_PULLUP);
    if (PIN_LED >= 0) pinMode(PIN_LED, OUTPUT);
    radioInit();
}

void loop() {
    static uint32_t last = 0;
    uint32_t now = millis();
    if (now - last < (1000 / SEND_HZ)) { delay(1); return; }
    last = now;

    uint8_t b = 0;
    if (!digitalRead(PIN_UP))    b |= 0x01;
    if (!digitalRead(PIN_DOWN))  b |= 0x02;
    if (!digitalRead(PIN_LEFT))  b |= 0x04;
    if (!digitalRead(PIN_RIGHT)) b |= 0x08;

    InputPacket p = { GAME_MAGIC, GAME_VER, 1, ++seq, b };
    esp_now_send(BCAST, (uint8_t *)&p, sizeof(p));

    if (PIN_LED >= 0) digitalWrite(PIN_LED, b ? HIGH : LOW);   // LED allumee = un bouton enfonce

    // Test des boutons : on imprime a CHAQUE changement d'etat, avec le nom, le
    // bit et la broche. Appuie un bouton -> une ligne ENFONCE ; relache -> RELACHE.
    static uint8_t prevB = 0;
    if (b != prevB) {
        struct { uint8_t bit; const char *nom; int pin; } BTN[4] = {
            { 0x01, "SAUT       ", PIN_UP },
            { 0x02, "RECOMMENCER", PIN_DOWN },
            { 0x04, "FREIN      ", PIN_LEFT },
            { 0x08, "POUSSEE    ", PIN_RIGHT },
        };
        for (int i = 0; i < 4; i++) {
            uint8_t was = prevB & BTN[i].bit, now2 = b & BTN[i].bit;
            if (was != now2)
                Serial.printf("[BOUTON] %s (bit0x%02X, GPIO%2d) : %s\n",
                              BTN[i].nom, BTN[i].bit, BTN[i].pin, now2 ? "ENFONCE" : "relache");
        }
        Serial.printf("         etat=0x%02X  [%c%c%c%c]\n", b,
                      (b & 0x01) ? 'S' : '.', (b & 0x02) ? 'R' : '.',
                      (b & 0x04) ? 'F' : '.', (b & 0x08) ? 'P' : '.');
        prevB = b;
    }
}
