// Bricode (ESP32-C3 + ST7789 320x240) : mixeur video plein ecran aux 3 boutons.
// Cablage standard : ecran SCLK4 MOSI6 CS7 DC5 RST10 ; boutons G=2 D=1 SAUT=3 (INPUT_PULLUP).
// Videos : MJPEG 320x240 dans la partition "vid" (gen_video.py -> vid.bin, flashe en 0x100000),
// decodees par JPEGDEC et envoyees a l'ecran bloc par bloc.
//
//  G / D       : video precedente / suivante (coupe)
//  SAUT court  : effet suivant
//  SAUT long   : mode AUTO (coupes et effets au rythme, BPM) <-> manuel
#include <Adafruit_GFX.h>
#include <Adafruit_ST7789.h>
#include <JPEGDEC.h>
#include <SPI.h>
#include "esp_partition.h"

#define BPM 120
#define FPS 12
#define W 320
#define LONG_MS 600
#define BL 2
#define BR 1
#define BJ 3
#define FX_N 7

static const char *FXN[FX_N] = {"normal", "negatif", "rouge", "vert", "bleu", "miroir", "flash"};

Adafruit_ST7789 tft(&SPI, 7, 5, 10);
JPEGDEC jpg;
static const uint32_t *V;               // vid.bin mappe en memoire
static uint32_t nClips;
static uint8_t clip = 0, fx = 0;
static bool autoMix = false, beat = false;
static uint32_t f = 0, ovUntil = 0;
static char ov[32];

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

static inline uint16_t fxp(uint16_t p) {
  switch (fx) {
    case 1: return ~p;
    case 2: return p & 0xF800;
    case 3: return p & 0x07E0;
    case 4: return p & 0x001F;
    case 6: return beat ? ((p >> 1) & 0x7BEF) + 0x7BEF : p;   // blanchit sur le temps
    default: return p;
  }
}

static int drawCb(JPEGDRAW *d) {
  int n = d->iWidth * d->iHeight, x = d->x;
  uint16_t *p = d->pPixels;
  if (fx == 5) {                                  // miroir : chaque ligne du bloc retournee, bloc symetrique
    for (int r = 0; r < d->iHeight; r++) {
      uint16_t *a = p + r * d->iWidth, *b = a + d->iWidth - 1;
      while (a < b) { uint16_t t = *a; *a++ = *b; *b-- = t; }
    }
    x = W - d->x - d->iWidth;
  } else if (fx) for (int i = 0; i < n; i++) p[i] = fxp(p[i]);
  tft.setAddrWindow(x, d->y, d->iWidth, d->iHeight);
  tft.writePixels(p, n);
  return 1;
}

static void announce() {
  snprintf(ov, sizeof ov, " %d/%d %s%s ", clip + 1, (int)nClips, FXN[fx], autoMix ? " AUTO" : "");
  ovUntil = millis() + 1200;
}

static void cut(int d) { clip = (clip + nClips + d) % nClips; f = 0; announce(); }

static void apply(uint8_t ev) {
  if (ev & EV_L) cut(-1);
  if (ev & EV_R) cut(1);
  if (ev & EV_JS) { fx = (fx + 1) % FX_N; announce(); }
  if (ev & EV_JL) { autoMix = !autoMix; announce(); }
}

static void drawFrame() {
  uint32_t first = V[3 + 2 * clip], count = V[4 + 2 * clip];
  const uint32_t *offs = V + 3 + 2 * nClips;
  uint32_t k = first + f % count;
  tft.startWrite();
  jpg.openFLASH((const uint8_t *)V + offs[k], offs[k + 1] - offs[k], drawCb);
  jpg.setPixelType(RGB565_LITTLE_ENDIAN);
  jpg.decode(0, 0, 0);
  jpg.close();
  tft.endWrite();
  if (millis() < ovUntil) {                       // bandeau d'info quelques instants
    tft.setTextSize(2); tft.setTextColor(0xFFFF, 0); tft.setCursor(4, 4); tft.print(ov);
  }
}

void setup() {
  Serial.begin(115200);
  pinMode(BL, INPUT_PULLUP); pinMode(BR, INPUT_PULLUP); pinMode(BJ, INPUT_PULLUP);
  SPI.begin(4, -1, 6, 7);
  tft.init(240, 320);
  tft.setRotation(1);
  tft.setSPISpeed(80000000);
  tft.fillScreen(0);
  const esp_partition_t *part = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, (esp_partition_subtype_t)0x40, "vid");
  esp_partition_mmap_handle_t h;
  if (!part || esp_partition_mmap(part, 0, part->size, ESP_PARTITION_MMAP_DATA, (const void **)&V, &h) != ESP_OK || V[0] != 0x31444956) {
    tft.setTextColor(0xF800); tft.setTextSize(2); tft.println("vid.bin absent : flasher 0x100000");
    while (1) delay(1000);
  }
  nClips = V[1];
  jpg.setMaxOutputSize(32);
  announce();
}

void loop() {
  static uint32_t t0 = millis(), n = 0, lastBeat = 0;
  uint32_t tf = millis(), b = tf * BPM / 60000;
  beat = (tf * BPM % 60000) < 9000;               // premiers 15 % du temps
  if (autoMix && b != lastBeat && b % 4 == 0) { cut(1); fx = random(FX_N); announce(); }
  lastBeat = b;
  drawFrame();
  f++;
  if (++n % 50 == 0) { Serial.printf("%.1f img/s\n", 50000.0 / (millis() - t0)); t0 = millis(); }
  while (millis() - tf < 1000 / FPS) {            // boutons surveilles pendant l'attente
    uint8_t ev = poll();
    if (ev) { apply(ev); break; }
    delay(1);
  }
}
