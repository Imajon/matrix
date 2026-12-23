/*
 * RÉACTION-DIFFUSION (Gray-Scott) — 64x64 LED Matrix / ESP32 / HUB75
 * Motifs de Turing : chaque pixel est une cellule chimique, les motifs
 * (type "corail") émergent et ondulent tout seuls — morphogenèse.
 *
 * Version optimisée ESP32, fidèle au simulateur :
 *   - même modèle Gray-Scott et mêmes parametres (FEED/KILL/DU/DV),
 *   - meme nombre d'iterations/image (ITER) et meme colorisation,
 *   - optimisations de VITESSE uniquement (n'affectent pas le rendu) :
 *       * voisins toriques precalcules (pas de modulo dans la boucle chaude),
 *       * echange de pointeurs entre buffers (pas de recopie),
 *       * table de luminosite (pow sorti de la boucle des 4096 pixels).
 *
 * Pour comparer au simulateur : regler la "Vitesse de base" a 1 dans la page
 * web -> 2 iterations/image, identique a ITER=2 ci-dessous.
 *
 * Librairie : ESP32-HUB75-MatrixPanel-I2S-DMA
 */
#include <Arduino.h>
#include <ESP32-HUB75-MatrixPanel-I2S-DMA.h>
#include <math.h>
#include <string.h>

#define PANEL_W 64
#define PANEL_H 64
#define PANEL_CHAIN 1
#define N (PANEL_W * PANEL_H)

MatrixPanel_I2S_DMA *matrix = nullptr;

// ─── Parametres (identiques au simulateur) ───
const float FEED = 0.055f, KILL = 0.062f, DU = 1.0f, DV = 0.5f;  // motif "corail"
#define ITER 2                        // iterations de simulation par image (= vitesse)
uint8_t  HEAD_LEVEL = 255;            // luminosite du motif (0..255)
uint8_t  SATURATION = 255;           // saturation couleur (0..255)
bool     USE_COLOR  = true;          // true = couleur, false = blanc/gris
uint8_t  GLOBAL_BRIGHTNESS = 90;     // luminosite globale du panneau
#define RESEED_MS 45000UL            // re-ensemencement periodique (0 = jamais)

// ─── Buffers (double tampon, echange par pointeurs) ───
float bufU[N], bufU2[N], bufV[N], bufV2[N];
float *U = bufU, *U2 = bufU2, *V = bufV, *V2 = bufV2;

// Voisins toriques precalcules (evite le modulo dans la boucle chaude)
int upR[PANEL_H], dnR[PANEL_H], lfC[PANEL_W], rtC[PANEL_W];
uint8_t curve[256];                  // table luminosite : pow(v,0.7)
unsigned long lastSeed = 0;

void hsv2rgb(uint8_t h, uint8_t s, uint8_t v, uint8_t &r, uint8_t &g, uint8_t &b) {
  uint8_t region = h / 43, rem = (h - region * 43) * 6;
  uint8_t p = (v * (255 - s)) >> 8, q = (v * (255 - ((s * rem) >> 8))) >> 8, t = (v * (255 - ((s * (255 - rem)) >> 8))) >> 8;
  switch (region) { case 0: r=v;g=t;b=p;break; case 1: r=q;g=v;b=p;break; case 2: r=p;g=v;b=t;break; case 3: r=p;g=q;b=v;break; case 4: r=t;g=p;b=v;break; default: r=v;g=p;b=q;break; }
}

void seed() {
  for (int i = 0; i < N; i++) { U[i] = 1.0f; V[i] = 0.0f; }
  for (int s = 0; s < 12; s++) {                       // foyers initiaux de V
    int cx = random(0, PANEL_W), cy = random(0, PANEL_H);
    for (int dy = -2; dy <= 2; dy++)
      for (int dx = -2; dx <= 2; dx++) {
        int x = (cx + dx + PANEL_W) % PANEL_W, y = (cy + dy + PANEL_H) % PANEL_H, i = y * PANEL_W + x;
        U[i] = 0.5f; V[i] = 0.9f;
      }
  }
  lastSeed = millis();
}

void stepRD() {
  for (int y = 0; y < PANEL_H; y++) {
    int rowU = upR[y], rowD = dnR[y], row = y * PANEL_W;
    for (int x = 0; x < PANEL_W; x++) {
      int i = row + x, l = lfC[x], r = rtC[x];
      float u = U[i], v = V[i];
      float lu = (U[rowU + x] + U[rowD + x] + U[row + l] + U[row + r]) * 0.2f
               + (U[rowU + l] + U[rowU + r] + U[rowD + l] + U[rowD + r]) * 0.05f - u;
      float lv = (V[rowU + x] + V[rowD + x] + V[row + l] + V[row + r]) * 0.2f
               + (V[rowU + l] + V[rowU + r] + V[rowD + l] + V[rowD + r]) * 0.05f - v;
      float uvv = u * v * v;
      U2[i] = u + (DU * lu - uvv + FEED * (1.0f - u));
      V2[i] = v + (DV * lv + uvv - (FEED + KILL) * v);
    }
  }
  float *t;
  t = U; U = U2; U2 = t;
  t = V; V = V2; V2 = t;
}

void render() {
  float B = HEAD_LEVEL / 255.0f;
  for (int y = 0; y < PANEL_H; y++) {
    int row = y * PANEL_W;
    for (int x = 0; x < PANEL_W; x++) {
      float val = V[row + x] * 3.5f; if (val > 1.0f) val = 1.0f;
      if (val < 0.02f) { matrix->drawPixelRGB888(x, y, 0, 0, 0); continue; }
      int vi = (int)(val * 255.0f); if (vi > 255) vi = 255;
      uint8_t br = (uint8_t)(curve[vi] * B);
      uint8_t r, g, b;
      if (USE_COLOR) { int hue = (int)(200 - val * 130) & 255; hsv2rgb((uint8_t)hue, SATURATION, br, r, g, b); }
      else { r = g = b = br; }
      matrix->drawPixelRGB888(x, y, r, g, b);
    }
  }
}

void setup() {
  Serial.begin(115200);
  randomSeed(analogRead(0));

  for (int y = 0; y < PANEL_H; y++) { upR[y] = ((y - 1 + PANEL_H) % PANEL_H) * PANEL_W; dnR[y] = ((y + 1) % PANEL_H) * PANEL_W; }
  for (int x = 0; x < PANEL_W; x++) { lfC[x] = (x - 1 + PANEL_W) % PANEL_W; rtC[x] = (x + 1) % PANEL_W; }
  for (int j = 0; j < 256; j++) curve[j] = (uint8_t)(powf(j / 255.0f, 0.7f) * 255.0f);

  HUB75_I2S_CFG cfg(PANEL_W, PANEL_H, PANEL_CHAIN);
  cfg.gpio.e = 32;                       // requis pour un 64x64 (scan 1/32)
  cfg.i2sspeed = HUB75_I2S_CFG::HZ_8M;
  cfg.double_buff = true;
  matrix = new MatrixPanel_I2S_DMA(cfg);
  matrix->begin();
  matrix->setBrightness8(GLOBAL_BRIGHTNESS);
  matrix->clearScreen();

  seed();
}

void loop() {
  for (int it = 0; it < ITER; it++) stepRD();
  render();
  matrix->flipDMABuffer();
  if (RESEED_MS > 0 && millis() - lastSeed > RESEED_MS) seed();
  delay(16);
}
