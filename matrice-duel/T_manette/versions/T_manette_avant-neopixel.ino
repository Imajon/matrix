// ═══════════════════════════════════════════════════════════════════════════
//  T_manette — pad 4 boutons, diffusion ESP-NOW (broadcast) pour MATRICE DUEL
// ═══════════════════════════════════════════════════════════════════════════
//  Lit 4 boutons et diffuse leur etat (4 bits) ~50 fois/s. Le duel et les 4
//  matrices de controle ecoutent la meme trame (famille "TG", canal 1).
//
//  ┌──────────────────────────────────────────────────────────────────────┐
//  │  >>> TABLE DE MAPPING : c'est ICI qu'on reorganise les boutons <<<     │
//  │  Chaque ligne = un bouton physique : sa BROCHE (gpio) et le BIT qu'il  │
//  │  envoie dans la trame. Pour changer quel bouton fait quoi cote duel,   │
//  │  il suffit de changer la colonne BIT puis de recompiler.               │
//  │                                                                        │
//  │  Roles cote DUEL selon le BIT :                                        │
//  │    bit0 = J1 bouton A (SAUT / haut Pong)                               │
//  │    bit1 = J1 bouton B (RECOMMENCER / bas Pong)                         │
//  │    bit2 = J2 bouton A (FREIN / haut Pong)                              │
//  │    bit3 = J2 bouton B (POUSSEE / bas Pong / "jouer")                   │
//  │    bit4 = SELECTEUR dedie : "changer de jeu" (bouton du MILIEU)        │
//  │  (Ecran d'attente : bit4 change de jeu, un bouton joueur lance.)       │
//  │                                                                        │
//  │  Disposition physique (rangee) : 25 - 27 - [14] - 13 - 26              │
//  │  le [14] du MILIEU est le SELECTEUR (bit4).                            │
//  └──────────────────────────────────────────────────────────────────────┘
//
//  Cible : ESP32 CLASSIQUE. FQBN : esp32:esp32:esp32
//  IMPORTANT : le bloc PROTOCOLE plus bas doit rester IDENTIQUE dans le duel
//  et les matrices de controle.
// ═══════════════════════════════════════════════════════════════════════════
#include <WiFi.h>
#include <esp_now.h>
#include <esp_wifi.h>

// ─── Reglages ────────────────────────────────────────────────────────────────
#define RADIO_CHANNEL 1          // DOIT etre identique partout (duel + matrices)
#define SEND_HZ       50         // trames par seconde
#define PIN_LED       -1         // LED de vie facultative (-1 = aucune)

// ─── TABLE DE MAPPING (a reorganiser librement) ──────────────────────────────
//  { gpio, bit, "nom" }. Ordre = disposition physique de la rangee de boutons.
//  Le "nom" n'est qu'une etiquette pour le moniteur serie.
struct BtnMap { uint8_t gpio; uint8_t bit; const char* nom; };
BtnMap BTN[] = {
    { 25, 0, "J1-A" },        // gauche exterieur  -> bit0
    { 27, 1, "J1-B" },        // gauche interieur  -> bit1
    { 14, 4, "SELECTEUR" },   // MILIEU            -> bit4 (changer de jeu)
    { 13, 2, "J2-A" },        // droite interieur  -> bit2
    { 26, 3, "J2-B" },        // droite exterieur  -> bit3
};
static const int NBTN = sizeof(BTN)/sizeof(BTN[0]);

// ─── Protocole (GARDER IDENTIQUE dans les 3 sketches) ────────────────────────
#define GAME_MAGIC 0x5447        // "TG" (T Game)
#define GAME_VER   3

// Manette -> ecouteurs. type = 1.
typedef struct __attribute__((packed)) {
    uint16_t magic;
    uint8_t  ver;
    uint8_t  type;      // 1 = entree manette
    uint32_t seq;
    uint8_t  buttons;   // bits selon la TABLE DE MAPPING ci-dessus
} InputPacket;

// Etat de jeu (type = 2, emis par le duel — reference seule, non emis ici).
typedef struct __attribute__((packed)) {
    uint16_t magic; uint8_t ver; uint8_t type;
    uint32_t frame; uint8_t game, phase, hue1, hue2, winner, event;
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

// Affiche la table de mapping active (pour verifier l'affectation d'un coup d'oeil).
void printMapping() {
    Serial.println("\n[MAPPING] bouton (GPIO) -> bit -> role :");
    for (int i = 0; i < NBTN; i++)
        Serial.printf("   GPIO%-2d  ->  bit%d  ->  %s\n", BTN[i].gpio, BTN[i].bit, BTN[i].nom);
    Serial.println("   (Reorganise la table BTN[] en tete de sketch puis recompile.)\n");
}

void setup() {
    Serial.begin(115200);
    delay(200);
    Serial.println("\nT_manette — pad 4 boutons -> ESP-NOW (canal 1)");
    for (int i = 0; i < NBTN; i++) pinMode(BTN[i].gpio, INPUT_PULLUP);
    if (PIN_LED >= 0) pinMode(PIN_LED, OUTPUT);
    radioInit();
    printMapping();
}

void loop() {
    static uint32_t last = 0;
    uint32_t now = millis();
    if (now - last < (1000 / SEND_HZ)) { delay(1); return; }
    last = now;

    // Lecture des boutons via la TABLE (appui = niveau bas -> bit a 1).
    uint8_t b = 0;
    for (int i = 0; i < NBTN; i++)
        if (!digitalRead(BTN[i].gpio)) b |= (1 << BTN[i].bit);

    InputPacket p = { GAME_MAGIC, GAME_VER, 1, ++seq, b };
    esp_now_send(BCAST, (uint8_t *)&p, sizeof(p));
    if (PIN_LED >= 0) digitalWrite(PIN_LED, b ? HIGH : LOW);

    // ─── EXPORT SERIE : a chaque changement, on imprime ce qui bouge ─────────
    //  Nom (GPIO, bit) : ENFONCE/relache, puis l'octet complet en binaire.
    static uint8_t prevB = 0;
    if (b != prevB) {
        for (int i = 0; i < NBTN; i++) {
            uint8_t m = (1 << BTN[i].bit);
            if ((b & m) != (prevB & m))
                Serial.printf("[BOUTON] %-18s (GPIO%-2d, bit%d) : %s\n",
                              BTN[i].nom, BTN[i].gpio, BTN[i].bit,
                              (b & m) ? "ENFONCE" : "relache");
        }
        Serial.printf("         octet=0x%02X  bits[3210]=%c%c%c%c\n", b,
                      (b & 0x08) ? '1' : '0', (b & 0x04) ? '1' : '0',
                      (b & 0x02) ? '1' : '0', (b & 0x01) ? '1' : '0');
        prevB = b;
    }
}
