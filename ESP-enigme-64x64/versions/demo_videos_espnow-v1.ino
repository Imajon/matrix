/*
 * DEMO VIDEOS ESP-NOW — RECEPTEUR (matrice) : la video affichee est choisie a distance
 * par la telecommande (demo_videos_telecommande, ESP32 + 7 boutons), en ESP-NOW.
 * ESP32-S3 + Seengreat v2 + dalle 64x64. Pas de RFID ici : la lecture I2C bloquante
 * du PN532 etouffe la reception ESP-NOW (cf. matrice_rfid_circuit).
 * Videos : gen_demo_videos.py --frames 36 --step 2 -> videos.h (7 videos, 12 i/s).
 * Partition huge_app (compiler-demo_videos_espnow.bat). Serie 115200.
 * Radio : STA, canal 1, broadcast — meme canal que le reste du projet.
 *
 * AMBILIGHT : ruban WS2812B autour de la dalle, chaque LED reprend la couleur MOYENNE
 * de la bande de 6 px de video la plus proche (lissee, gamma 2,2). Ordre du ruban :
 * coin haut-gauche, sens HORAIRE (haut -> droite -> bas -> gauche). Cablage :
 * DIN <- GPIO 14 via 330 ohms, 5 V d'une alim DEDIEE (64 LED = 1,2 A a 80/255, 3,8 A max),
 * GND commun avec l'ESP. Nombre de LED par cote et luminosite : AMB_* ci-dessous.
 * Librairie : Adafruit_NeoPixel.
 */
#include <Arduino.h>
#include <WiFi.h>
#include <esp_now.h>
#include <esp_wifi.h>
#include <string.h>
#include <ESP32-HUB75-MatrixPanel-I2S-DMA.h>
#include <Adafruit_NeoPixel.h>
#include "videos.h"

#define GLOBAL_BRIGHTNESS 90
#define FLIP_SETTLE_MS    24          // > 1 cycle d'affichage apres chaque flip (cf. enigme_64x64)
#define RADIO_CHANNEL     1
#define VMAGIC            0x5456      // "TV"
#define VVER              1
#define PIPS_MS           1500        // repere (points en bas) affiche apres un changement

// ─── AMBILIGHT ───────────────────────────────────────────────────────────────
#define USE_AMBILIGHT 1
#define AMB_PIN    14
#define AMB_TOP    16          // LED par cote (le pas = 64 / n pixels de video)
#define AMB_RIGHT  16
#define AMB_BOTTOM 16
#define AMB_LEFT   16
#define AMB_N      (AMB_TOP + AMB_RIGHT + AMB_BOTTOM + AMB_LEFT)
#define AMB_DEPTH  6           // profondeur (px) de la bande moyennee depuis le bord
#define AMB_BRIGHT 80          // 0..255 : plafond de luminosite (courant)
#define AMB_SMOOTH 0.35f       // 0..1 : part de l'ecart rattrapee a chaque image (1 = sans lissage)
#if USE_AMBILIGHT
Adafruit_NeoPixel amb(AMB_N, AMB_PIN, NEO_GRB + NEO_KHZ800);
float ambTgt[AMB_N][3], ambCur[AMB_N][3];
uint8_t ambGamma[256];
// Couleur moyenne de la bande de video voisine de chaque LED (frame RGB565 en PROGMEM).
void ambCompute(const uint16_t *f) {
  for (int i = 0; i < AMB_N; i++) {
    int side, k, n;
    if (i < AMB_TOP)                          { side = 0; k = i;                                n = AMB_TOP; }
    else if (i < AMB_TOP + AMB_RIGHT)         { side = 1; k = i - AMB_TOP;                      n = AMB_RIGHT; }
    else if (i < AMB_TOP + AMB_RIGHT + AMB_BOTTOM) { side = 2; k = i - AMB_TOP - AMB_RIGHT;     n = AMB_BOTTOM; }
    else                                      { side = 3; k = i - AMB_TOP - AMB_RIGHT - AMB_BOTTOM; n = AMB_LEFT; }
    int a0 = k * 64 / n, a1 = (k + 1) * 64 / n, x0, x1, y0, y1;
    switch (side) {
      case 0:  x0 = a0;       x1 = a1;       y0 = 0;             y1 = AMB_DEPTH; break;   // haut : gauche -> droite
      case 1:  x0 = 64 - AMB_DEPTH; x1 = 64; y0 = a0;            y1 = a1;        break;   // droite : haut -> bas
      case 2:  x0 = 64 - a1;  x1 = 64 - a0;  y0 = 64 - AMB_DEPTH; y1 = 64;      break;   // bas : droite -> gauche
      default: x0 = 0;        x1 = AMB_DEPTH; y0 = 64 - a1;      y1 = 64 - a0;   break;   // gauche : bas -> haut
    }
    uint32_t sr = 0, sg = 0, sb = 0, cnt = 0;
    for (int y = y0; y < y1; y++) for (int x = x0; x < x1; x++) {
      uint16_t c = pgm_read_word(&f[y * 64 + x]);
      uint8_t r5 = c >> 11, g6 = (c >> 5) & 63, b5 = c & 31;
      sr += (r5 << 3) | (r5 >> 2); sg += (g6 << 2) | (g6 >> 4); sb += (b5 << 3) | (b5 >> 2); cnt++;
    }
    ambTgt[i][0] = (float)sr / cnt; ambTgt[i][1] = (float)sg / cnt; ambTgt[i][2] = (float)sb / cnt;
  }
}
void ambPush() {                                  // lissage vers la cible, puis envoi au ruban
  for (int i = 0; i < AMB_N; i++) {
    for (int c = 0; c < 3; c++) ambCur[i][c] += (ambTgt[i][c] - ambCur[i][c]) * AMB_SMOOTH;
    amb.setPixelColor(i, ambGamma[(int)ambCur[i][0]], ambGamma[(int)ambCur[i][1]], ambGamma[(int)ambCur[i][2]]);
  }
  amb.show();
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
  for (int v = 0; v < 256; v++) ambGamma[v] = (uint8_t)(powf(v / 255.0f, 2.2f) * 255.0f + 0.5f);   // reponse ecran
  amb.begin(); amb.setBrightness(AMB_BRIGHT); amb.show();
  Serial.printf("[AMBILIGHT] %d LED sur GPIO %d\n", AMB_N, AMB_PIN);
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
  ambCompute(frame); ambPush();                                           // ambilight = bords de la video affichee
#endif
  if (now - pipsAt < PIPS_MS)                                             // points : video courante en blanc
    for (int k = 0; k < DEMO_COUNT; k++) {
      uint16_t c = k == cur ? 0xFFFF : 0x4208;
      for (int dx = 0; dx < 2; dx++) for (int dy = 0; dy < 2; dy++) matrix->drawPixel(15 + k * 6 + dx, 61 + dy, c);
    }
  matrix->flipDMABuffer(); lastFlipAt = millis();
}
