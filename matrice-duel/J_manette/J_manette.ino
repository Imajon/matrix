// ═══════════════════════════════════════════════════════════════════════════
//  J_manette — joystick 4 directions + 2 boutons -> ESP-NOW, jeu CARTES
// ═══════════════════════════════════════════════════════════════════════════
//  ESP32 CLASSIQUE (FQBN esp32:esp32:esp32). Meme trame que cartes_manette
//  (protocole "CJ", broadcast canal 1) : ESP-enigme-64x64/cartes l'ecoute tel quel.
//  Le jeu lit bit0=GAUCHE, bit1=TIR, bit2=DROITE. HAUT/BAS partent en bit3/bit4
//  (ignores par le jeu pour l'instant). Les 2 boutons = TIR.
//  Contacts au GND, INPUT_PULLUP. Export serie a chaque changement.
//  Directions inversees ? -> echanger les GPIO dans la table.
// ═══════════════════════════════════════════════════════════════════════════
#include <WiFi.h>
#include <esp_now.h>
#include <esp_wifi.h>

#define RADIO_CHANNEL 1
#define SEND_HZ       50
#define CMAGIC        0x434A      // "CJ" : IDENTIQUE a cartes.ino
#define CVER          1

struct BtnMap { uint8_t gpio; uint8_t bit; const char* nom; };
BtnMap BTN[] = {
    { 19, 0, "GAUCHE"   },
    { 21, 2, "DROITE"   },
    {  5, 3, "HAUT"     },   // 18 et 5 echanges : haut/bas etaient inverses
    { 18, 4, "BAS"      },
    { 12, 1, "BOUTON-A" },   // TIR. GPIO12 = broche de boot : ne pas appuyer a l'allumage
    { 13, 1, "BOUTON-B" },   // TIR aussi
};
static const int NBTN = sizeof(BTN)/sizeof(BTN[0]);

typedef struct __attribute__((packed)) { uint16_t magic; uint8_t ver; uint8_t buttons; uint32_t seq; } PadPacket;

static uint8_t BCAST[6] = { 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF };
static uint32_t seq = 0;

static uint16_t readPins() {          // 1 bit par entree de la table (pour l'export serie)
    uint16_t r = 0;
    for (int i = 0; i < NBTN; i++) if (!digitalRead(BTN[i].gpio)) r |= 1 << i;
    return r;
}

void setup() {
    Serial.begin(115200);
    delay(200);
    Serial.println("\nJ_manette — joystick + 2 boutons -> ESP-NOW CARTES (canal 1)");
    for (int i = 0; i < NBTN; i++) pinMode(BTN[i].gpio, INPUT_PULLUP);

    WiFi.mode(WIFI_STA);
    WiFi.disconnect();
    esp_wifi_set_ps(WIFI_PS_NONE);
    esp_wifi_set_channel(RADIO_CHANNEL, WIFI_SECOND_CHAN_NONE);
    if (esp_now_init() != ESP_OK) Serial.println("ERREUR init ESP-NOW");
    esp_now_peer_info_t peer = {};
    memcpy(peer.peer_addr, BCAST, 6);
    peer.channel = RADIO_CHANNEL;
    esp_now_add_peer(&peer);
    Serial.print("MAC : "); Serial.println(WiFi.macAddress());

    Serial.println("[MAPPING]");
    for (int i = 0; i < NBTN; i++)
        Serial.printf("   GPIO%-2d -> bit%d -> %s\n", BTN[i].gpio, BTN[i].bit, BTN[i].nom);
}

void loop() {
    static uint32_t last = 0;
    if (millis() - last < 1000 / SEND_HZ) { delay(1); return; }
    last = millis();

    uint16_t pins = readPins();
    uint8_t b = 0;
    for (int i = 0; i < NBTN; i++) if (pins & (1 << i)) b |= 1 << BTN[i].bit;

    PadPacket p = { CMAGIC, CVER, b, ++seq };
    esp_err_t err = esp_now_send(BCAST, (uint8_t*)&p, sizeof(p));

    // ─── EXPORT SERIE ────────────────────────────────────────────────────────
    static uint16_t prev = 0;
    if (pins != prev) {
        for (int i = 0; i < NBTN; i++)
            if ((pins ^ prev) & (1 << i))
                Serial.printf("[%-8s] GPIO%-2d : %s\n", BTN[i].nom, BTN[i].gpio,
                              (pins & (1 << i)) ? "ENFONCE" : "relache");
        Serial.printf("   octet=0x%02X  envoi=%s\n", b, err == ESP_OK ? "ok" : "ERREUR");
        prev = pins;
    }
}
