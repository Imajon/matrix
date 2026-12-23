// ═══════════════════════════════════════════════════════════════════════════
//  T_fx_vertical — PIED (192x64) — ESCLAVE : effet + jeux (cerveau T_fx.h)
//  Recoit l'etat de la barre et rend sa portion. Cible ESP32-S3 (COM6).
//  Orientation validee : V normal, H = ACROSS 1 (95 - H).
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
#define RADIO_CHANNEL 1

#define STEM_FLIP_V 0
#define STEM_FLIP_H 0

MatrixPanel_I2S_DMA *matrix = nullptr;
static uint8_t FBr[PHYS_W * PHYS_H], FBg[PHYS_W * PHYS_H], FBb[PHYS_W * PHYS_H];
static inline void fbAdd(int x, int y, int r, int g, int b) {
    if ((unsigned)x >= PHYS_W || (unsigned)y >= PHYS_H) return;
    int i = y * PHYS_W + x, v;
    v = FBr[i] + r; FBr[i] = v > 255 ? 255 : v;
    v = FBg[i] + g; FBg[i] = v > 255 ? 255 : v;
    v = FBb[i] + b; FBb[i] = v > 255 ? 255 : v;
}
// Repere PIECE (V,H) -> pixel du PIED (V 0..191, H 32..95).
void plotRoom(int V, int H, uint8_t r, uint8_t g, uint8_t b) {
    if (V < 0 || V >= 192 || H < 32 || H >= 96) return;
    int nx = STEM_FLIP_V ? V : (191 - V);
    int ny = STEM_FLIP_H ? (H - 32) : (63 - (H - 32));
    fbAdd(nx, ny, r, g, b);
}

#define ROLE_MASTER 0
#include "T_fx.h"

static portMUX_TYPE mux = portMUX_INITIALIZER_UNLOCKED;
static volatile FXState rxS; static volatile uint32_t rxAt = 0; static volatile bool rxHave = false;

#if ESP_ARDUINO_VERSION_MAJOR >= 3
void onRecv(const esp_now_recv_info_t *info, const uint8_t *data, int len) {
#else
void onRecv(const uint8_t *mac, const uint8_t *data, int len) {
#endif
    if (len < (int)sizeof(FXState)) return;
    FXState p; memcpy(&p, data, sizeof(p));
    if (p.magic != FX_MAGIC || p.type != 3) return;
    portENTER_CRITICAL_ISR(&mux);
    memcpy((void *)&rxS, &p, sizeof(p)); rxAt = millis(); rxHave = true;
    portEXIT_CRITICAL_ISR(&mux);
}
void radioInit() {
    WiFi.mode(WIFI_STA); WiFi.disconnect(); esp_wifi_set_ps(WIFI_PS_NONE);
    esp_wifi_set_channel(RADIO_CHANNEL, WIFI_SECOND_CHAN_NONE);
    if (esp_now_init() != ESP_OK) { Serial.println("[FX-PIED] ESP-NOW KO"); return; }
    esp_now_register_recv_cb(onRecv);
    Serial.println("[FX-PIED] esclave a l'ecoute");
}

void setup() {
    Serial.begin(115200); delay(150);
    HUB75_I2S_CFG cfg(PANEL_RES_X, PANEL_RES_Y, PANEL_CHAIN);
    cfg.gpio.r1 = 18; cfg.gpio.g1 = 8;  cfg.gpio.b1 = 17;
    cfg.gpio.r2 = 16; cfg.gpio.g2 = 1;  cfg.gpio.b2 = 15;
    cfg.gpio.a  = 7;  cfg.gpio.b  = 48; cfg.gpio.c  = 6;
    cfg.gpio.d  = 47; cfg.gpio.e  = 2;
    cfg.gpio.clk = 5; cfg.gpio.lat = 21; cfg.gpio.oe = 4;
    cfg.i2sspeed = HUB75_I2S_CFG::HZ_8M; cfg.double_buff = true;
    cfg.min_refresh_rate = MIN_REFRESH_HZ; cfg.setPixelColorDepthBits(COLOR_DEPTH_BITS);
    matrix = new MatrixPanel_I2S_DMA(cfg);
    matrix->begin(); matrix->setBrightness8(GLOBAL_BRIGHTNESS); matrix->clearScreen();
    fxInitField();
    radioInit();
}

void loop() {
    static uint32_t last = 0, localFrame = 0;
    uint32_t now = millis();
    if (now - last < 16) { delay(1); return; }
    last = now;

    FXState s; uint32_t at; bool have;
    portENTER_CRITICAL(&mux); memcpy(&s, (const void *)&rxS, sizeof(s)); at = rxAt; have = rxHave; portEXIT_CRITICAL(&mux);
    if (have && now - at < 500) applyState(s);
    else { frame = ++localFrame; fieldHeads(frame); }    // repli : champ seul si maitre absent

    for (int i = 0; i < PHYS_W * PHYS_H; i++) { FBr[i] = 0; FBg[i] = 0; FBb[i] = 0; }
    drawScene();
    for (int i = 0; i < PHYS_W * PHYS_H; i++) matrix->drawPixelRGB888(i % PHYS_W, i / PHYS_W, FBr[i], FBg[i], FBb[i]);
    matrix->flipDMABuffer();
}
