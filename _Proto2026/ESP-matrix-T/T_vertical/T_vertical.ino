// ═══════════════════════════════════════════════════════════════════════════
//  T_vertical — ESCLAVE : pied du T (3 panneaux, 192x64 tourne) — jeu "Maillon"
// ═══════════════════════════════════════════════════════════════════════════
//  Recoit l'etat diffuse par le maitre et rend SA region (le puits vertical)
//  avec le MEME code de rendu (T_game.h, recopie ici par compiler.bat).
//
//  Cible : ESP32-S3 + adaptateur Seengreat V2.   FQBN : esp32:esp32:esp32s3
//
//  Orientation du pied (validee sur le materiel) : DOWN 0, ACROSS 1. Basculer
//  ces flags si le pied apparait a l'envers / en miroir.
// ═══════════════════════════════════════════════════════════════════════════
#include <ESP32-HUB75-MatrixPanel-I2S-DMA.h>
#include <WiFi.h>
#include <esp_now.h>
#include <esp_wifi.h>

#define PANEL_RES_X 64
#define PANEL_RES_Y 64
#define PANEL_CHAIN 3
#define PHYS_W (PANEL_RES_X * PANEL_CHAIN)   // 192
#define PHYS_H (PANEL_RES_Y)                 // 64
#define COLOR_DEPTH_BITS 6
#define GLOBAL_BRIGHTNESS 110
#define MIN_REFRESH_HZ 100

#define STEM_FLIP_DOWN   0
#define STEM_FLIP_ACROSS 1

MatrixPanel_I2S_DMA *matrix = nullptr;
static uint8_t FBr[PHYS_W * PHYS_H], FBg[PHYS_W * PHYS_H], FBb[PHYS_W * PHYS_H];

static inline void fbAdd(int dx, int dy, int r, int g, int b) {
    if ((unsigned)dx >= PHYS_W || (unsigned)dy >= PHYS_H) return;
    int i = dy * PHYS_W + dx, v;
    v = FBr[i] + r; FBr[i] = v > 255 ? 255 : v;
    v = FBg[i] + g; FBg[i] = v > 255 ? 255 : v;
    v = FBb[i] + b; FBb[i] = v > 255 ? 255 : v;
}

// put() PROPRE AU PIED : region y 64..255, rotation 90° (additif).
void put(int x, int y, uint8_t r, uint8_t g, uint8_t b) {
    if (y < 64 || y >= 256 || x < 32 || x >= 96) return;   // hors pied : ignore
    int lx = x - 32;                                        // 0..63
    int ly = y - 64;                                        // 0..191
    int dx = ly, dy = lx;
#if STEM_FLIP_DOWN
    dx = PHYS_W - 1 - dx;
#endif
#if STEM_FLIP_ACROSS
    dy = PHYS_H - 1 - dy;
#endif
    fbAdd(dx, dy, r, g, b);
}

#define ROLE_MASTER 0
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
static volatile StatePacket rxState;
static volatile uint32_t rxAt = 0, rxSeqSeen = 0;
static volatile bool rxHave = false;

#if ESP_ARDUINO_VERSION_MAJOR >= 3
void onRecv(const esp_now_recv_info_t *info, const uint8_t *data, int len) {
#else
void onRecv(const uint8_t *mac, const uint8_t *data, int len) {
#endif
    if (len < (int)sizeof(StatePacket)) return;
    StatePacket p; memcpy(&p, data, sizeof(p));
    if (p.magic != GAME_MAGIC || p.ver != GAME_VER || p.type != 2) return;
    portENTER_CRITICAL_ISR(&mux);
    if (p.seq > rxSeqSeen || (rxSeqSeen - p.seq) > 1000) {
        rxSeqSeen = p.seq; memcpy((void *)&rxState, &p, sizeof(p)); rxAt = millis(); rxHave = true;
    }
    portEXIT_CRITICAL_ISR(&mux);
}

void radioInit() {
    WiFi.mode(WIFI_STA); WiFi.disconnect();
    esp_wifi_set_ps(WIFI_PS_NONE);
    esp_wifi_set_channel(RADIO_CHANNEL, WIFI_SECOND_CHAN_NONE);
    Serial.print("[VERT] MAC : "); Serial.println(WiFi.macAddress());
    if (esp_now_init() != ESP_OK) { Serial.println("[VERT] init ESP-NOW impossible"); return; }
    esp_now_register_recv_cb(onRecv);
    Serial.printf("[VERT] esclave a l'ecoute, canal %d\n", RADIO_CHANNEL);
}

void drawWaiting() {
    int x = (millis() / 8) % PHYS_W;
    for (int y = 0; y < PHYS_H; y++) fbAdd(x, y, 26, 15, 4);   // balayage ambre (lien maitre perdu)
}

void setup() {
    Serial.begin(115200); delay(200);
    Serial.printf("T_vertical (ESCLAVE) — jeu Maillon, pied %dx%d\n", PHYS_W, PHYS_H);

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
}

void loop() {
    static uint32_t last = 0;
    uint32_t now = millis();
    if (now - last < 16) { delay(1); return; }     // ~60 Hz
    last = now;

    StatePacket s; uint32_t at; bool have;
    portENTER_CRITICAL(&mux); memcpy(&s, (const void *)&rxState, sizeof(s)); at = rxAt; have = rxHave; portEXIT_CRITICAL(&mux);
    bool live = have && (now - at < 500);

    fbClear();
    if (live) { applyState(s); drawScene(); }
    else      drawWaiting();
    if (!live) { for (int x = 0; x < PHYS_W; x++) { fbAdd(x, 0, 40, 0, 0); fbAdd(x, PHYS_H - 1, 40, 0, 0); } }
    fbBlit();
    matrix->flipDMABuffer();

    static uint32_t lastLog = 0;
    if (now - lastLog > 1000) { lastLog = now; Serial.printf("[VERT] lien=%s seq=%lu\n", live ? "ok" : "perdu", (unsigned long)s.seq); }
}
