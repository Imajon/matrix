// Bricode (ESP32-C3 + ST7789 320x240) : mixeur video aux 3 boutons.
// Cablage standard : ecran SCLK4 MOSI6 CS7 DC5 RST10 ; boutons G=2 D=1 SAUT=3 (INPUT_PULLUP).
// Images : mix_frames.h (gen_frames.py).
//
//  GRILLE 5x3 : G/D = choisir la case · SAUT = plein ecran
//  PLEIN ECRAN : G/D = video precedente/suivante · SAUT court = effet suivant · SAUT long = retour grille
#include <Adafruit_GFX.h>
#include <Adafruit_ST7789.h>
#include <SPI.h>
#include "mix_frames.h"

#define BPM 120
#define COLS 5
#define T 64
#define FS 240            // plein ecran : 64 -> 240 (voisin le plus proche), centre
#define FX_N 7            // 0 normal 1 negatif 2 rouge 3 vert 4 bleu 5 miroir 6 flash au rythme
#define LONG_MS 600
#define BL 2
#define BR 1
#define BJ 3

Adafruit_ST7789 tft(&SPI, 7, 5, 10);
static uint16_t tbuf[T * T];
static uint16_t band[FS * 8];
static uint8_t xmap[FS];
static uint8_t mode = 0, sel = 0, fx = 0;
static bool ui = true;
static uint32_t f = 0;

enum { EV_L = 1, EV_R = 2, EV_JS = 4, EV_JL = 8 };

static uint8_t poll() {
  static bool pl, pr, pj, jl;
  static uint32_t tj, tev;
  uint32_t now = millis();
  bool l = !digitalRead(BL), r = !digitalRead(BR), j = !digitalRead(BJ);
  uint8_t ev = 0;
  if (now - tev >= 40) {                          // anti-rebond
    if (l && !pl) ev |= EV_L;
    if (r && !pr) ev |= EV_R;
    if (j && !pj) { tj = now; jl = false; }
    if (j && !jl && now - tj >= LONG_MS) { jl = true; ev |= EV_JL; }
    if (!j && pj && !jl) ev |= EV_JS;
    if (l != pl || r != pr || j != pj) tev = now;
  }
  pl = l; pr = r; pj = j;
  return ev;
}

static inline uint16_t fxp(uint16_t p, uint8_t e, bool beat) {
  switch (e) {
    case 1: return ~p;
    case 2: return p & 0xF800;
    case 3: return p & 0x07E0;
    case 4: return p & 0x001F;
    case 6: return beat ? ((p >> 1) & 0x7BEF) + 0x7BEF : p;   // blanchit sur le temps
    default: return p;
  }
}

static void drawSides() {
  tft.fillScreen(0);
  tft.setTextColor(0xFFFF, 0);
  tft.setTextSize(2); tft.setCursor(8, 96);  tft.print("FX");
  tft.setTextSize(3); tft.setCursor(11, 124); tft.print(fx);
  tft.setTextSize(2); tft.setCursor(288, 96); tft.print("N");
  tft.setCursor(284, 124); tft.print(sel + 1);
}

static void drawFull() {
  const uint16_t *src = FR[sel][f % NF];
  bool beat = (millis() * BPM / 60000.0f - (uint32_t)(millis() * BPM / 60000)) < 0.15f;
  tft.startWrite();
  for (int y0 = 0; y0 < FS; y0 += 8) {
    for (int r = 0; r < 8; r++) {
      const uint16_t *row = src + ((y0 + r) * 4 / 15) * T;     // 64/240
      uint16_t *o = band + r * FS;
      if (fx == 5) for (int x = 0; x < FS; x++) o[x] = row[xmap[FS - 1 - x]];
      else         for (int x = 0; x < FS; x++) o[x] = fxp(row[xmap[x]], fx, beat);
    }
    tft.setAddrWindow(40, y0, FS, 8);
    tft.writePixels(band, FS * 8);
  }
  tft.endWrite();
}

static void drawGrid() {
  for (int i = 0; i < NT; i++) {
    const uint16_t *src = FR[i][f % NF];
    if (i == sel) for (int k = 0; k < T * T; k++) tbuf[k] = src[k];
    else          for (int k = 0; k < T * T; k++) tbuf[k] = (src[k] >> 1) & 0x7BEF;
    int x = (i % COLS) * T, y = (i / COLS) * T;
    tft.startWrite();
    tft.setAddrWindow(x, y, T, T);
    tft.writePixels(tbuf, T * T);
    tft.endWrite();
    if (i == sel) { tft.drawRect(x, y, T, T, 0xFFFF); tft.drawRect(x + 1, y + 1, T - 2, T - 2, 0xFFFF); }
  }
}

static void apply(uint8_t ev) {
  if (mode == 0) {
    if (ev & EV_L) sel = (sel + NT - 1) % NT;
    if (ev & EV_R) sel = (sel + 1) % NT;
    if (ev & EV_JS) { mode = 1; ui = true; }
  } else {
    if (ev & EV_L) { sel = (sel + NT - 1) % NT; ui = true; }
    if (ev & EV_R) { sel = (sel + 1) % NT; ui = true; }
    if (ev & EV_JS) { fx = (fx + 1) % FX_N; ui = true; }
    if (ev & EV_JL) { mode = 0; ui = true; }
  }
}

void setup() {
  Serial.begin(115200);
  pinMode(BL, INPUT_PULLUP); pinMode(BR, INPUT_PULLUP); pinMode(BJ, INPUT_PULLUP);
  for (int x = 0; x < FS; x++) xmap[x] = x * 4 / 15;
  SPI.begin(4, -1, 6, 7);
  tft.init(240, 320);
  tft.setRotation(1);
  tft.setSPISpeed(80000000);
}

void loop() {
  static uint32_t t0 = millis(), n = 0;
  uint32_t tf = millis();
  if (ui) {
    if (mode) drawSides();
    else {
      tft.fillScreen(0);
      tft.setTextColor(0xFFFF, 0); tft.setTextSize(1);
      tft.setCursor(4, 212); tft.print("G/D: choisir   SAUT: plein ecran");
    }
    ui = false;
  }
  if (mode) drawFull(); else drawGrid();
  f++;
  if (++n % 50 == 0) { Serial.printf("%.1f img/s\n", 50000.0 / (millis() - t0)); t0 = millis(); }
  while (millis() - tf < FRAME_MS) {              // boutons surveilles pendant l'attente
    uint8_t ev = poll();
    if (ev) { apply(ev); break; }
    delay(1);
  }
}
