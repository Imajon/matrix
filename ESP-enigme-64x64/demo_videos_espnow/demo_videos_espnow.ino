/*
 * DEMO VIDEOS ESP-NOW — RECEPTEUR (matrice) : la video affichee est choisie a distance
 * par la telecommande (demo_videos_telecommande, ESP32 + 7 boutons), en ESP-NOW.
 * ESP32-S3 + Seengreat v2 + dalle 64x64. Pas de RFID ici : la lecture I2C bloquante
 * du PN532 etouffe la reception ESP-NOW (cf. matrice_rfid_circuit).
 * Videos : gen_demo_videos.py --frames 36 --step 2 -> videos.h (7 videos, 12 i/s).
 * Partition huge_app (compiler-demo_videos_espnow.bat). Serie 115200.
 * Radio : STA, canal 1, broadcast — meme canal que le reste du projet.
 *
 * AMBILIGHT : meme cadre que matrice_effets — 36 WS2812B (9 par cote) en serie autour de
 * la dalle, DATA sur GPIO 9 (via ~330 ohms), 5 V d'une alim dediee, GND commun. Chaque LED
 * reprend le pixel le plus lumineux de la bande de 6 px de video voisine (+ gain), lisse
 * dans le temps. Ordre : coin haut-gauche, sens HORAIRE (haut, droite, bas, gauche).
 * Pilote par RMT (FastLED), independant du DMA du HUB75. Au demarrage : balayage R/V/B
 * qui prouve que le ruban repond. Librairie : FastLED.
 */
#include <Arduino.h>
#include <WiFi.h>
#include <esp_now.h>
#include <esp_wifi.h>
#include <string.h>
#include <ESP32-HUB75-MatrixPanel-I2S-DMA.h>
#include <FastLED.h>
#include "videos.h"

#define GLOBAL_BRIGHTNESS 90
#define FLIP_SETTLE_MS    24          // > 1 cycle d'affichage apres chaque flip (cf. enigme_64x64)
#define RADIO_CHANNEL     1
#define VMAGIC            0x5456      // "TV"
#define VVER              1
#define PIPS_MS           1500        // repere (points en bas) affiche apres un changement

// ─── AMBILIGHT (memes reglages que matrice_effets) ───────────────────────────
#define USE_AMBILIGHT 1
#define AMB_PIN       9               // GPIO data du ruban
#define AMB_PER_SIDE  9               // LED par cote
#define AMB_N         (AMB_PER_SIDE * 4)
#define AMB_TYPE      WS2812B
#define AMB_ORDER     GRB
#define AMB_BRIGHT    60              // luminosite max (0..255)
#define AMB_DEPTH     6               // profondeur (px) de la bande echantillonnee depuis le bord
#define AMB_GAIN      140             // gain de reactivite (0..255 : 128 = doux, 200 = vif)
#define AMB_BLEND     160             // lissage temporel (0..255, 255 = aucun lissage)
#if USE_AMBILIGHT
CRGB ambLeds[AMB_N];

// Couleur de la bande de video voisine de la LED i : pixel le plus lumineux + gain.
// Cotes dans l'ordre du cablage : HAUT (g->d), DROITE (h->b), BAS (d->g), GAUCHE (b->h).
CRGB ambColor(const uint16_t *f, int i) {
  int side = i / AMB_PER_SIDE, k = i % AMB_PER_SIDE;
  int a0 = k * 64 / AMB_PER_SIDE, a1 = (k + 1) * 64 / AMB_PER_SIDE, x0, x1, y0, y1;
  switch (side) {
    case 0:  x0 = a0;            x1 = a1;       y0 = 0;              y1 = AMB_DEPTH; break;
    case 1:  x0 = 64 - AMB_DEPTH; x1 = 64;      y0 = a0;             y1 = a1;        break;
    case 2:  x0 = 64 - a1;       x1 = 64 - a0;  y0 = 64 - AMB_DEPTH; y1 = 64;        break;
    default: x0 = 0;             x1 = AMB_DEPTH; y0 = 64 - a1;       y1 = 64 - a0;   break;
  }
  uint8_t br = 0, bg = 0, bb = 0; int best = -1;
  for (int y = y0; y < y1; y++) for (int x = x0; x < x1; x++) {
    uint16_t c = pgm_read_word(&f[y * 64 + x]);
    uint8_t r5 = c >> 11, g6 = (c >> 5) & 63, b5 = c & 31;
    uint8_t r = (r5 << 3) | (r5 >> 2), g = (g6 << 2) | (g6 >> 4), b = (b5 << 3) | (b5 >> 2);
    int lum = r + g + b;
    if (lum > best) { best = lum; br = r; bg = g; bb = b; }
  }
  return CRGB(qadd8(br, scale8(br, AMB_GAIN)), qadd8(bg, scale8(bg, AMB_GAIN)), qadd8(bb, scale8(bb, AMB_GAIN)));
}
void ambUpdate(const uint16_t *f) {
  for (int i = 0; i < AMB_N; i++) nblend(ambLeds[i], ambColor(f, i), AMB_BLEND);
  FastLED.show();
  static uint32_t dbg = 0;                      // trace serie toutes les 2 s
  if (millis() - dbg > 2000) { dbg = millis();
    Serial.printf("[AMB] LED0=(%d,%d,%d) LED%d=(%d,%d,%d)\n", ambLeds[0].r, ambLeds[0].g, ambLeds[0].b,
                  AMB_PER_SIDE, ambLeds[AMB_PER_SIDE].r, ambLeds[AMB_PER_SIDE].g, ambLeds[AMB_PER_SIDE].b); }
}
// Test de cablage : un point rouge, puis vert, puis bleu parcourt le ruban (~1,6 s).
void ambSelfTest() {
  const CRGB col[3] = {CRGB::Red, CRGB::Green, CRGB::Blue};
  for (int c = 0; c < 3; c++)
    for (int i = 0; i < AMB_N; i++) {
      FastLED.clear(); ambLeds[i] = col[c]; if (i) ambLeds[i - 1] = col[c] / 4; FastLED.show(); delay(15);
    }
  FastLED.clear(true);
}
#endif

// Paquet envoye par la telecommande : numero de video 0..6, seq pour ecarter les doublons.
typedef struct __attribute__((packed)) { uint16_t magic; uint8_t ver; uint8_t video; uint32_t seq; } VideoPacket;

MatrixPanel_I2S_DMA *matrix = nullptr;
uint8_t  cur = 0;
uint16_t frameIdx = 0;
uint32_t lastFrameAt = 0, lastFlipAt = 0, pipsAt = 0;
volatile int16_t  want = -1;          // video demandee (-1 = rien)
volatile uint32_t lastSeq = 0xFFFFFFFF;

#if ESP_ARDUINO_VERSION_MAJOR >= 3
void onRecv(const esp_now_recv_info_t *, const uint8_t *d, int len) {
#else
void onRecv(const uint8_t *, const uint8_t *d, int len) {
#endif
  if (len < (int)sizeof(VideoPacket)) return;
  VideoPacket p; memcpy(&p, d, sizeof p);
  if (p.magic != VMAGIC || p.ver != VVER || p.video >= DEMO_COUNT) return;
  if (p.seq == lastSeq) return;                 // meme appui, envoye plusieurs fois
  lastSeq = p.seq; want = p.video;
}

void drawFrame(const uint16_t *f) {
  for (int i = 0; i < 4096; i++) matrix->drawPixel(i & 63, i >> 6, pgm_read_word(&f[i]));
}

void setup() {
  Serial.begin(115200); delay(200);
  HUB75_I2S_CFG cfg(64, 64, 1);
  cfg.gpio.r1 = 18; cfg.gpio.g1 = 8;  cfg.gpio.b1 = 17;
  cfg.gpio.r2 = 16; cfg.gpio.g2 = 1;  cfg.gpio.b2 = 15;
  cfg.gpio.a  = 7;  cfg.gpio.b  = 48; cfg.gpio.c  = 6;
  cfg.gpio.d  = 47; cfg.gpio.e  = 2;
  cfg.gpio.clk = 5; cfg.gpio.lat = 21; cfg.gpio.oe = 4;
  cfg.i2sspeed = HUB75_I2S_CFG::HZ_8M;
  cfg.double_buff = true;
  matrix = new MatrixPanel_I2S_DMA(cfg);
  matrix->begin(); matrix->setBrightness8(GLOBAL_BRIGHTNESS); matrix->clearScreen();

  WiFi.mode(WIFI_STA); WiFi.disconnect();
  esp_wifi_set_ps(WIFI_PS_NONE);
  esp_wifi_set_channel(RADIO_CHANNEL, WIFI_SECOND_CHAN_NONE);
  if (esp_now_init() != ESP_OK) Serial.println("[ESP-NOW] init KO");
  else { esp_now_register_recv_cb(onRecv); Serial.printf("[ESP-NOW] ecoute canal %d, %d videos\n", RADIO_CHANNEL, DEMO_COUNT); }

#if USE_AMBILIGHT
  FastLED.addLeds<AMB_TYPE, AMB_PIN, AMB_ORDER>(ambLeds, AMB_N);
  FastLED.setBrightness(AMB_BRIGHT);
  FastLED.clear(true);
  Serial.printf("[AMBILIGHT] %d LED WS2812B (%d/cote) sur GPIO %d\n", AMB_N, AMB_PER_SIDE, AMB_PIN);
  ambSelfTest();
#endif
  lastFrameAt = millis();
  matrix->flipDMABuffer(); lastFlipAt = millis();
}

void loop() {
  int16_t w = want;
  if (w >= 0) {                                  // une video est demandee (rappuyer = relancer)
    want = -1; cur = w; frameIdx = 0; lastFrameAt = millis(); pipsAt = millis();
    Serial.printf("[RX] video %d\n", cur);
  }
  if (millis() - lastFlipAt < FLIP_SETTLE_MS) { delay(1); return; }
  uint32_t now = millis();
  const uint32_t frameMs = 1000UL / DEMO_FPS;
  if (now - lastFrameAt > 4 * frameMs) lastFrameAt = now;                 // rattrapage apres un hoquet
  while (now - lastFrameAt >= frameMs) { frameIdx = (frameIdx + 1) % DEMO_FRAMES; lastFrameAt += frameMs; }
  const uint16_t *frame = &DEMO_PTR[cur][(size_t)frameIdx * 4096];
  drawFrame(frame);
#if USE_AMBILIGHT
  ambUpdate(frame);                                                       // ambilight = bords de la video affichee
#endif
  if (now - pipsAt < PIPS_MS)                                             // points : video courante en blanc
    for (int k = 0; k < DEMO_COUNT; k++) {
      uint16_t c = k == cur ? 0xFFFF : 0x4208;
      for (int dx = 0; dx < 2; dx++) for (int dy = 0; dy < 2; dy++) matrix->drawPixel(15 + k * 6 + dx, 61 + dy, c);
    }
  matrix->flipDMABuffer(); lastFlipAt = millis();
}
