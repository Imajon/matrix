// Bricode (ESP32-C3 + ST7789 320x240) : mix video 5x3 de cases 64x64.
// Cablage standard : ecran SCLK4 MOSI6 CS7 DC5 RST10. Images : mix_frames.h (gen_frames.py).
#include <Adafruit_GFX.h>
#include <Adafruit_ST7789.h>
#include <SPI.h>
#include "mix_frames.h"

#define BPM 120
#define COLS 5
#define T 64

Adafruit_ST7789 tft(&SPI, 7, 5, 10);
static uint16_t buf[T * T];

void setup() {
  Serial.begin(115200);
  SPI.begin(4, -1, 6, 7);
  tft.init(240, 320);
  tft.setRotation(1);
  tft.setSPISpeed(40000000);   // ponytail: 40 MHz sans DMA ; 80 MHz + DMA (cf. c3-tft-meatboy) si trop lent
  tft.fillScreen(0);
}

void loop() {
  static uint32_t f = 0, t0 = millis(), lastSolo = 99, n = 0;
  uint32_t tf = millis();
  int solo = (tf * BPM / 60000) % NT;
  for (int i = 0; i < NT; i++) {
    const uint16_t *src = FR[i][f % NF];
    if (i == solo) for (int k = 0; k < T * T; k++) buf[k] = src[k];
    else           for (int k = 0; k < T * T; k++) buf[k] = (src[k] >> 1) & 0x7BEF;   // moitie de luminosite
    tft.startWrite();
    tft.setAddrWindow((i % COLS) * T, (i / COLS) * T, T, T);
    tft.writePixels(buf, T * T);
    tft.endWrite();
  }
  if (solo != lastSolo) {                      // barre de rythme (bande du bas)
    lastSolo = solo;
    tft.fillRect(0, 200, 320, 32, 0);
    tft.fillRect(solo * (320 / NT), 200, 320 / NT - 2, 32, 0xFC00);
  }
  f++;
  if (++n % 50 == 0) { Serial.printf("%.1f img/s\n", 50000.0 / (millis() - t0)); t0 = millis(); }
  int wait = FRAME_MS - (int)(millis() - tf);   // cadence des images sources
  if (wait > 0) delay(wait);
}
