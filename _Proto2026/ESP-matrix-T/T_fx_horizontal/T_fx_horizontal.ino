// ═══════════════════════════════════════════════════════════════════════════
//  T_fx_horizontal — BARRE (128x64) — MAITRE : effet + jeux (cerveau T_fx.h)
//  Lit la manette (ESP-NOW), fait tourner la logique, diffuse l'etat au pied.
//  Cible : ESP32-S3 + Seengreat V2.   FQBN : esp32:esp32:esp32s3   (COM14)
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
#define RADIO_CHANNEL 1

#define BAR_FLIP_V 0
#define BAR_FLIP_H 0

MatrixPanel_I2S_DMA *matrix = nullptr;
static uint8_t FBr[PHYS_W * PHYS_H], FBg[PHYS_W * PHYS_H], FBb[PHYS_W * PHYS_H];
static inline void fbAdd(int x, int y, int r, int g, int b) {
    if ((unsigned)x >= PHYS_W || (unsigned)y >= PHYS_H) return;
    int i = y * PHYS_W + x, v;
    v = FBr[i] + r; FBr[i] = v > 255 ? 255 : v;
    v = FBg[i] + g; FBg[i] = v > 255 ? 255 : v;
    v = FBb[i] + b; FBb[i] = v > 255 ? 255 : v;
}
// Repere PIECE (V,H) -> pixel de la BARRE (V 192..255).
void plotRoom(int V, int H, uint8_t r, uint8_t g, uint8_t b) {
    if (V < 192 || V > 255 || H < 0 || H >= 128) return;
    int y = BAR_FLIP_V ? (V - 192) : (255 - V);
    int x = BAR_FLIP_H ? (127 - H) : H;
    fbAdd(x, y, r, g, b);
}

#define ROLE_MASTER 1
#include "T_fx.h"

// ─── Radio ───────────────────────────────────────────────────────────────────
static portMUX_TYPE mux = portMUX_INITIALIZER_UNLOCKED;
static volatile uint8_t inBtn = 0; static volatile uint32_t inAt = 0, inSeq = 0;
static uint8_t BCAST[6] = { 0xFF,0xFF,0xFF,0xFF,0xFF,0xFF };

#if ESP_ARDUINO_VERSION_MAJOR >= 3
void onRecv(const esp_now_recv_info_t *info, const uint8_t *data, int len) {
#else
void onRecv(const uint8_t *mac, const uint8_t *data, int len) {
#endif
    if (len < (int)sizeof(InputPacket)) return;
    InputPacket p; memcpy(&p, data, sizeof(p));
    if (p.magic != IN_MAGIC || p.ver != IN_VER || p.type != 1) return;
    portENTER_CRITICAL_ISR(&mux);
    if (p.seq > inSeq || (inSeq - p.seq) > 1000) { inSeq = p.seq; inBtn = p.buttons; inAt = millis(); }
    portEXIT_CRITICAL_ISR(&mux);
}
void radioInit() {
    WiFi.mode(WIFI_STA); WiFi.disconnect(); esp_wifi_set_ps(WIFI_PS_NONE);
    esp_wifi_set_channel(RADIO_CHANNEL, WIFI_SECOND_CHAN_NONE);
    if (esp_now_init() != ESP_OK) { Serial.println("[FX-BARRE] ESP-NOW KO"); return; }
    esp_now_register_recv_cb(onRecv);
    esp_now_peer_info_t peer = {}; memcpy(peer.peer_addr, BCAST, 6); peer.channel = RADIO_CHANNEL; peer.encrypt = false;
    esp_now_add_peer(&peer);
    Serial.println("[FX-BARRE] maitre pret");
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
    static uint32_t last = 0; static uint8_t prevBtn = 0;
    uint32_t now = millis();
    if (now - last < 20) { delay(1); return; }
    last = now;
    uint8_t btn; uint32_t at;
    portENTER_CRITICAL(&mux); btn = inBtn; at = inAt; portEXIT_CRITICAL(&mux);
    if (at == 0 || now - at > 800) btn = 0;

    masterUpdate(btn, prevBtn, now);
    prevBtn = btn;

    FXState s; packState(s);
    esp_now_send(BCAST, (uint8_t *)&s, sizeof(s));

    for (int i = 0; i < PHYS_W * PHYS_H; i++) { FBr[i] = 0; FBg[i] = 0; FBb[i] = 0; }
    drawScene();
    for (int i = 0; i < PHYS_W * PHYS_H; i++) matrix->drawPixelRGB888(i % PHYS_W, i / PHYS_W, FBr[i], FBg[i], FBb[i]);
    matrix->flipDMABuffer();
}
