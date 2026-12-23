// ═══════════════════════════════════════════════════════════════════════════
//  T_horizontal — MAITRE : barre du T (2 panneaux, 128x64) — jeu "Maillon"
// ═══════════════════════════════════════════════════════════════════════════
//  Fait tourner la physique, ecoute la manette, rediffuse l'etat a l'esclave,
//  et rend SA region (le sommet + la jauge de score). La logique et le rendu
//  sont dans T_game.h (recopie ici par compiler.bat).
//
//  Cible : ESP32-S3 + adaptateur Seengreat V2.   FQBN : esp32:esp32:esp32s3
// ═══════════════════════════════════════════════════════════════════════════
#include <ESP32-HUB75-MatrixPanel-I2S-DMA.h>
#include <WiFi.h>
#include <esp_now.h>
#include <esp_wifi.h>

#define PANEL_RES_X 64
#define PANEL_RES_Y 64
#define PANEL_CHAIN 2
#define PHYS_W (PANEL_RES_X * PANEL_CHAIN)   // 128
#define PHYS_H (PANEL_RES_Y)                 // 64
#define COLOR_DEPTH_BITS 6
#define GLOBAL_BRIGHTNESS 110
#define MIN_REFRESH_HZ 100

// Retourne la barre si le sens physique est inverse.
#define BAR_FLIP_X 0
#define BAR_FLIP_Y 0

MatrixPanel_I2S_DMA *matrix = nullptr;
static uint8_t FBr[PHYS_W * PHYS_H], FBg[PHYS_W * PHYS_H], FBb[PHYS_W * PHYS_H];

static inline void fbAdd(int dx, int dy, int r, int g, int b) {
    if ((unsigned)dx >= PHYS_W || (unsigned)dy >= PHYS_H) return;
    int i = dy * PHYS_W + dx, v;
    v = FBr[i] + r; FBr[i] = v > 255 ? 255 : v;
    v = FBg[i] + g; FBg[i] = v > 255 ? 255 : v;
    v = FBb[i] + b; FBb[i] = v > 255 ? 255 : v;
}

// put() PROPRE A LA BARRE : region y 0..63, mapping direct (additif).
void put(int x, int y, uint8_t r, uint8_t g, uint8_t b) {
    if (y < 0 || y >= 64 || x < 0 || x >= 128) return;     // hors barre : ignore
    int dx = x, dy = y;
#if BAR_FLIP_X
    dx = 127 - dx;
#endif
#if BAR_FLIP_Y
    dy = 63 - dy;
#endif
    fbAdd(dx, dy, r, g, b);
}

#define ROLE_MASTER 1
#include "T_game.h"

static void fbClear() {
    for (int i = 0; i < PHYS_W * PHYS_H; i++) { FBr[i] = 0; FBg[i] = 0; FBb[i] = 0; }
}
static void fbBlit() {
    for (int i = 0; i < PHYS_W * PHYS_H; i++)
        matrix->drawPixelRGB888(i % PHYS_W, i / PHYS_W, FBr[i], FBg[i], FBb[i]);
}

// ─── Radio ───────────────────────────────────────────────────────────────────
static portMUX_TYPE mux = portMUX_INITIALIZER_UNLOCKED;
static volatile uint8_t  inBtn = 0;
static volatile uint32_t inAt = 0, inSeqSeen = 0;
static uint8_t BCAST[6] = { 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF };

#if ESP_ARDUINO_VERSION_MAJOR >= 3
void onRecv(const esp_now_recv_info_t *info, const uint8_t *data, int len) {
#else
void onRecv(const uint8_t *mac, const uint8_t *data, int len) {
#endif
    if (len < (int)sizeof(InputPacket)) return;
    InputPacket p; memcpy(&p, data, sizeof(p));
    if (p.magic != GAME_MAGIC || p.ver != GAME_VER || p.type != 1) return;
    portENTER_CRITICAL_ISR(&mux);
    if (p.seq > inSeqSeen || (inSeqSeen - p.seq) > 1000) { inSeqSeen = p.seq; inBtn = p.buttons; inAt = millis(); }
    portEXIT_CRITICAL_ISR(&mux);
}

void radioInit() {
    WiFi.mode(WIFI_STA); WiFi.disconnect();
    esp_wifi_set_ps(WIFI_PS_NONE);
    esp_wifi_set_channel(RADIO_CHANNEL, WIFI_SECOND_CHAN_NONE);
    Serial.print("[HORIZ] MAC : "); Serial.println(WiFi.macAddress());
    if (esp_now_init() != ESP_OK) { Serial.println("[HORIZ] init ESP-NOW impossible"); return; }
    esp_now_register_recv_cb(onRecv);
    esp_now_peer_info_t peer = {};
    memcpy(peer.peer_addr, BCAST, 6); peer.channel = RADIO_CHANNEL; peer.encrypt = false;
    esp_now_add_peer(&peer);
    Serial.printf("[HORIZ] maitre pret, canal %d\n", RADIO_CHANNEL);
}

void setup() {
    Serial.begin(115200); delay(200);
    Serial.printf("T_horizontal (MAITRE) — jeu Maillon, barre %dx%d\n", PHYS_W, PHYS_H);

    HUB75_I2S_CFG cfg(PANEL_RES_X, PANEL_RES_Y, PANEL_CHAIN);
    cfg.gpio.r1 = 18; cfg.gpio.g1 = 8;  cfg.gpio.b1 = 17;
    cfg.gpio.r2 = 16; cfg.gpio.g2 = 1;  cfg.gpio.b2 = 15;
    cfg.gpio.a  = 7;  cfg.gpio.b  = 48; cfg.gpio.c  = 6;
    cfg.gpio.d  = 47; cfg.gpio.e  = 2;
    cfg.gpio.clk = 5; cfg.gpio.lat = 21; cfg.gpio.oe = 4;
    cfg.i2sspeed = HUB75_I2S_CFG::HZ_8M;
    cfg.double_buff = true;
    cfg.min_refresh_rate = MIN_REFRESH_HZ;
    cfg.setPixelColorDepthBits(COLOR_DEPTH_BITS);
    matrix = new MatrixPanel_I2S_DMA(cfg);
    matrix->begin();
    matrix->setBrightness8(GLOBAL_BRIGHTNESS);
    matrix->clearScreen();

    radioInit();
    toIdle(millis());            // au boot : mode VEILLE (objet lumineux)
}

void loop() {
    static uint32_t last = 0, seq = 0;
    static uint8_t prevBtn = 0;
    uint32_t now = millis();
    if (now - last < 20) { delay(1); return; }     // ~50 Hz
    last = now;

    uint8_t btn; uint32_t at;
    portENTER_CRITICAL(&mux); btn = inBtn; at = inAt; portEXIT_CRITICAL(&mux);
    bool manetteLive = (at != 0) && (now - at < 800);
    if (!manetteLive) btn = 0;                       // manette perdue : aucune commande

    gamePhysics(btn, prevBtn, now);
    prevBtn = btn;

    seq++;
    StatePacket s; packState(s, seq);
    esp_now_send(BCAST, (uint8_t *)&s, sizeof(s));   // rediffusion a l'esclave

    fbClear();
    drawScene();
    // Bordure rouge = manette perdue, uniquement PENDANT le jeu (jamais en veille,
    // pour ne pas polluer le totem au repos).
    if (!manetteLive && phase != PHASE_IDLE)
        for (int x = 0; x < PHYS_W; x++) { fbAdd(x, 0, 40, 0, 0); fbAdd(x, PHYS_H - 1, 40, 0, 0); }
    fbBlit();
    matrix->flipDMABuffer();

    static uint32_t lastLog = 0;
    if (now - lastLog > 1000) {
        lastLog = now;
        const char *ph = phase == PHASE_IDLE ? "veille" : phase == PHASE_PLAY ? "jeu" : "gagne";
        Serial.printf("[HORIZ] %s joueur=(%.0f,%.0f) score=%u/%d vibe=%.2f manette=%s\n",
                      ph, pX, pY, score, maxScore, gVibe, manetteLive ? "ok" : "perdue");
    }
}
