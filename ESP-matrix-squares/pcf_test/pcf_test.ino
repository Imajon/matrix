/*
 * PCF_TEST — test du PCF8575 SEUL, sans les panneaux LED
 *
 * Sketch de diagnostic : il n'initialise ni le HUB75 ni le DMA, il ne fait que
 * scruter le bus I2C et lire l'expandeur. Sert à trancher une question précise
 * quand les entrées deviennent instables une fois les matrices allumées :
 *
 *   - lecture STABLE ici  -> le bus est sain, la perturbation vient du panneau
 *                            (alimentation commune, masse, proximité des nappes)
 *   - lecture INSTABLE ici -> le problème est dans le câblage I2C ou le module
 *                            (pull-ups, longueur des fils, 3V3, adresse)
 *
 * Câblage : SDA -> GPIO 11, SCL -> GPIO 13, VCC -> 3V3, GND -> GND,
 *           A0/A1/A2 -> GND (adresse 0x20).
 *
 * Sortie série à 115200 : scan I2C au démarrage, puis toute variation du mot
 * d'entrée, et un bilan toutes les 2 secondes.
 */

#include <Arduino.h>
#include <Wire.h>
#include <PCF8575.h>

#define I2C_SDA   11
#define I2C_SCL   13
#define I2C_FREQ  100000
#define PCF_ADDR  0x20
#define POLL_MS   20      // période de lecture (ms)

PCF8575 pcf(PCF_ADDR);

uint16_t lastWord   = 0xFFFF;
uint32_t nChanges   = 0;   // variations du mot depuis le dernier bilan
uint32_t nReads     = 0;
uint32_t nErrors    = 0;
unsigned long lastReport = 0;
unsigned long lastPoll   = 0;

void i2cScan() {
    Serial.println("--- scan I2C ---");
    int found = 0;
    for (uint8_t a = 1; a < 127; a++) {
        Wire.beginTransmission(a);
        if (Wire.endTransmission() == 0) {
            Serial.printf("  peripherique a 0x%02X\n", a);
            found++;
        }
    }
    if (!found) Serial.println("  AUCUN peripherique - verifier SDA/SCL/3V3/GND");
    Serial.println("----------------");
}

void setup() {
    Serial.begin(115200);
    delay(300);
    Serial.println();
    Serial.println("PCF_TEST - PCF8575 seul, panneaux LED non initialises");
    Serial.printf("SDA=%d SCL=%d  %d Hz  adresse 0x%02X\n", I2C_SDA, I2C_SCL, I2C_FREQ, PCF_ADDR);

    Wire.begin(I2C_SDA, I2C_SCL, I2C_FREQ);
    i2cScan();

    if (pcf.begin(0xFFFF) && pcf.isConnected()) {
        lastWord = pcf.read16();
        Serial.printf("[PCF8575] OK, etat initial 0x%04X\n", lastWord);
    } else {
        Serial.println("[PCF8575] INTROUVABLE");
    }
    Serial.println("Appuyez sur vos boutons : chaque variation est tracee.");
    lastReport = millis();
}

void loop() {
    unsigned long now = millis();
    if (now - lastPoll < POLL_MS) return;
    lastPoll = now;

    uint16_t v = pcf.read16();
    nReads++;
    if (pcf.lastError() != PCF8575_OK) { nErrors++; return; }

    if (v != lastWord) {
        Serial.printf("[%lu] 0x%04X -> 0x%04X\n", now, lastWord, v);
        lastWord = v;
        nChanges++;
    }

    if (now - lastReport >= 2000) {
        Serial.printf("== bilan 2 s : %lu lectures, %lu erreurs I2C, %lu variations "
                      "(0 attendu si on ne touche rien) ==\n", nReads, nErrors, nChanges);
        nReads = nErrors = nChanges = 0;
        lastReport = now;
    }
}
