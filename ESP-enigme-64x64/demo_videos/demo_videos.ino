/*
 * DEMO VIDEOS — chaque passage de badge affiche la video suivante (boucle).
 * ESP32-S3 + Seengreat v2 + dalle 64x64 + PN532 (I2C SDA=11 SCL=13).
 * Les videos viennent de la bibliotheque (gen_demo_videos.py -> videos.h).
 * Partition huge_app obligatoire (videos en flash) : compiler-demo_videos.bat.
 * Serie 115200 : nom de la video affichee a chaque badge.
 */
#include <Arduino.h>
#include <Wire.h>
#include <Adafruit_PN532.h>
#include <ESP32-HUB75-MatrixPanel-I2S-DMA.h>
#include "videos.h"

#define GLOBAL_BRIGHTNESS 90
#define FLIP_SETTLE_MS    24          // > 1 cycle d'affichage apres chaque flip (cf. enigme_64x64)
#define BADGE_DEBOUNCE_MS 700         // un badge tenu devant le lecteur = un seul passage
#define PIN_SDA 11
#define PIN_SCL 13

MatrixPanel_I2S_DMA *matrix = nullptr;
Adafruit_PN532 nfc(-1, -1, &Wire);

uint8_t  cur = 0;                     // video en cours
uint16_t frameIdx = 0;
uint32_t lastFrameAt = 0, lastFlipAt = 0, lastBadgeAt = 0;
volatile bool badgeEvent = false;

// Lecture PN532 dans une tache dediee (bloquante, jamais dans loop()).
void nfcTask(void *) {
  uint8_t uid[7]; uint8_t len;
  bool present = false;
  for (;;) {
    bool now = nfc.readPassiveTargetID(PN532_MIFARE_ISO14443A, uid, &len, 60);
    if (now && !present && millis() - lastBadgeAt > BADGE_DEBOUNCE_MS) badgeEvent = true;   // front montant
    present = now;
    vTaskDelay(1);
  }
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

  Wire.begin(PIN_SDA, PIN_SCL, 100000);
  nfc.begin();
  if (nfc.getFirmwareVersion()) { nfc.SAMConfig(); Serial.println("[NFC] PN532 OK"); }
  else Serial.println("[NFC] PN532 introuvable - verifier cablage I2C 11/13");

  Serial.printf("[DEMO] %d videos, badge = suivante. Video 0 : %s\n", DEMO_COUNT, DEMO_NAME[0]);
  lastFrameAt = millis();
  matrix->flipDMABuffer(); lastFlipAt = millis();
  xTaskCreatePinnedToCore(nfcTask, "nfc", 4096, nullptr, 1, nullptr, 0);
}

void loop() {
  if (badgeEvent) {
    badgeEvent = false; lastBadgeAt = millis();
    cur = (cur + 1) % DEMO_COUNT; frameIdx = 0; lastFrameAt = millis();
    Serial.printf("[BADGE] -> video %d : %s\n", cur, DEMO_NAME[cur]);
  }
  if (millis() - lastFlipAt < FLIP_SETTLE_MS) { delay(1); return; }
  uint32_t now = millis();
  const uint32_t frameMs = 1000UL / DEMO_FPS;
  if (now - lastFrameAt > 4 * frameMs) lastFrameAt = now;                 // rattrapage apres un hoquet
  while (now - lastFrameAt >= frameMs) { frameIdx = (frameIdx + 1) % DEMO_FRAMES; lastFrameAt += frameMs; }
  drawFrame(DEMO_PTR[cur] + (size_t)frameIdx * 4096);
  matrix->flipDMABuffer(); lastFlipAt = millis();
}
