/*
 * LECTEUR VIDEO — 64x64 LED Matrix (HUB75, ESP32-S3)
 * Rejoue en boucle une video convertie par convert_video.py.
 *
 * 1) Convertis ta video :  python convert_video.py ma_video.mp4
 *    -> genere video_frames.h a cote de ce fichier.
 * 2) Televerse ce sketch.
 *
 * Librairie : ESP32-HUB75-MatrixPanel-I2S-DMA
 */

#include <Arduino.h>
#include <ESP32-HUB75-MatrixPanel-I2S-DMA.h>
#include "video_frames.h"   // VID_W, VID_H, VID_FPS, VID_FRAMES, videoData[]

// ─── Configuration panneau (identique aux autres sketches matrice) ───────────
#define PANEL_W     64
#define PANEL_H     64
#define PANEL_CHAIN 1

MatrixPanel_I2S_DMA *matrix = nullptr;

const uint32_t FRAME_MS = 1000UL / VID_FPS;
uint16_t frameIndex = 0;
unsigned long lastFrame = 0;

void drawFrame(uint16_t idx) {
    const uint16_t *frame = videoData[idx];
    for (int y = 0; y < VID_H; y++) {
        for (int x = 0; x < VID_W; x++) {
            uint16_t c = pgm_read_word(&frame[y * VID_W + x]);
            matrix->drawPixel(x, y, c);
        }
    }
}

void setup() {
    Serial.begin(115200);

    HUB75_I2S_CFG cfg(PANEL_W, PANEL_H, PANEL_CHAIN);
    // Brochage carte SEENGREAT v2 (identique a matrice_rfid_circuit qui marche) :
    cfg.gpio.r1 = 18; cfg.gpio.g1 = 8;  cfg.gpio.b1 = 17;
    cfg.gpio.r2 = 16; cfg.gpio.g2 = 1;  cfg.gpio.b2 = 15;
    cfg.gpio.a  = 7;  cfg.gpio.b  = 48; cfg.gpio.c  = 6;
    cfg.gpio.d  = 47; cfg.gpio.e  = 2;
    cfg.gpio.clk = 5; cfg.gpio.lat = 21; cfg.gpio.oe = 4;
    cfg.i2sspeed = HUB75_I2S_CFG::HZ_8M;  // plus stable face aux micro-coupures DMA
    cfg.double_buff = false;              // simple buffer : repaint complet chaque frame

    matrix = new MatrixPanel_I2S_DMA(cfg);
    matrix->begin();
    matrix->setBrightness8(200);
    matrix->clearScreen();

    Serial.printf("Video : %d frames, %dx%d @ %d fps\n",
                  VID_FRAMES, VID_W, VID_H, VID_FPS);
}

void loop() {
    if (millis() - lastFrame >= FRAME_MS) {
        lastFrame = millis();
        drawFrame(frameIndex);
        frameIndex = (frameIndex + 1) % VID_FRAMES;   // boucle
    }
}
