/*
 * QRCODE TEST — 64x64 LED Matrix (HUB75, ESP32-S3)
 * Affiche un QR code statique plein ecran, pour verifier la lisibilite d'un
 * QR sur la matrice (gaps entre LED, contraste, distance de scan...).
 *
 * QR version 1 (21x21 modules) x 3 px/module = 63x63 px, quasi plein ecran
 * sur un panneau 64x64. ECC_HIGH (redondance max) car peu de donnees a coder
 * et la matrice LED tolere moins bien un module "abime" qu'une impression.
 *
 * Materiel : ESP32-S3-DevKitC-1 + Seengreat RGB Matrix Adapter Board (rev 2)
 * Librairies : ESP32-HUB75-MatrixPanel-I2S-DMA, QRCode (ricmoo)
 */

#include <Arduino.h>
#include <ESP32-HUB75-MatrixPanel-I2S-DMA.h>
// qr_gen.h/.c = copie locale (renommee) de la lib QRCode (ricmoo) : le coeur
// ESP32 embarque son propre composant ESP-IDF avec un header "qrcode.h"
// homonyme, qui l'emportait a la compilation (macros/fonctions differentes).
#include "qr_gen.h"

// ─── A changer pour tester un autre contenu ──────────────────────────────────
const char *QR_TEXT = "PEPITE";
#define QR_VERSION 1        // 1 = 21x21 modules (le plus gros affichable proprement en 64x64)
#define QR_ECC     ECC_HIGH // redondance max, capacite alphanumerique v1 ~10 car.
#define QR_SCALE   3        // px par module -> 21*3 = 63 px

// ─── Configuration panneau ───────────────────────────────────────────────────
#define SEENGREAT_VERSION 2
#define PANEL_W     64
#define PANEL_H     64
#define PANEL_CHAIN 1
MatrixPanel_I2S_DMA *matrix = nullptr;

void setupMatrix() {
    HUB75_I2S_CFG cfg(PANEL_W, PANEL_H, PANEL_CHAIN);
#if SEENGREAT_VERSION == 1
    cfg.gpio.r1 = 37; cfg.gpio.g1 = 6;  cfg.gpio.b1 = 36;
    cfg.gpio.r2 = 35; cfg.gpio.g2 = 5;  cfg.gpio.b2 = 0;
    cfg.gpio.a  = 45; cfg.gpio.b  = 1;  cfg.gpio.c  = 48;
    cfg.gpio.d  = 2;  cfg.gpio.e  = 4;
    cfg.gpio.clk = 47; cfg.gpio.lat = 38; cfg.gpio.oe = 21;
#else
    cfg.gpio.r1 = 18; cfg.gpio.g1 = 8;  cfg.gpio.b1 = 17;
    cfg.gpio.r2 = 16; cfg.gpio.g2 = 1;  cfg.gpio.b2 = 15;
    cfg.gpio.a  = 7;  cfg.gpio.b  = 48; cfg.gpio.c  = 6;
    cfg.gpio.d  = 47; cfg.gpio.e  = 2;
    cfg.gpio.clk = 5; cfg.gpio.lat = 21; cfg.gpio.oe = 4;
#endif
    cfg.i2sspeed    = HUB75_I2S_CFG::HZ_8M;
    cfg.double_buff = false;   // image statique : pas besoin de double buffer/flip

    matrix = new MatrixPanel_I2S_DMA(cfg);
    matrix->begin();
    matrix->setBrightness8(180);   // QR = noir/blanc franc, on peut monter la luminosite
    matrix->clearScreen();
}

void setup() {
    Serial.begin(115200);
    while (!Serial && millis() < 2000) {}

    setupMatrix();

    QRCode qrcode;
    uint8_t qrcodeData[qrcode_getBufferSize(QR_VERSION)];
    qrcode_initText(&qrcode, qrcodeData, QR_VERSION, QR_ECC, QR_TEXT);

    int16_t core   = qrcode.size * QR_SCALE;
    int16_t offset = (PANEL_W - core) / 2;   // centre (marge quasi nulle = "plein ecran")

    matrix->clearScreen();
    for (uint8_t y = 0; y < qrcode.size; y++) {
        for (uint8_t x = 0; x < qrcode.size; x++) {
            uint16_t col = qrcode_getModule(&qrcode, x, y) ? matrix->color565(255, 255, 255) : 0;
            matrix->fillRect(offset + x * QR_SCALE, offset + y * QR_SCALE, QR_SCALE, QR_SCALE, col);
        }
    }

    Serial.printf("QR v%d (%dx%d modules) : \"%s\"\n", qrcode.version, qrcode.size, qrcode.size, QR_TEXT);
}

void loop() {}
