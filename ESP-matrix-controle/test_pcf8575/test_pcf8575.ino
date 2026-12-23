/*
 * TEST PCF8575 — sketch AUTONOME pour verifier le module et les boutons
 * ---------------------------------------------------------------------------
 * Aucune radio, aucun effet : juste l'I2C et le PCF8575. Sert a isoler un
 * probleme de bus / cablage / adresse avant de brancher le module sur la manette.
 *
 * Cablage (ESP32 classique) :
 *   PCF8575 VCC -> 3V3   (PAS 5 V : l'I2C de l'ESP est en 3,3 V)
 *           GND -> GND
 *           SDA -> GPIO21
 *           SCL -> GPIO22
 *           A0/A1/A2 -> GND   (adresse 0x20)
 *   Chaque bouton : entre une broche Pxx et GND (pull-up interne du PCF -> appui = 0).
 *   Pull-ups I2C : 4,7 kOhm de SDA->3V3 et 4,7 kOhm de SCL->3V3 (si absents du module).
 *
 * Ce que tu dois voir sur le moniteur serie (115200 bauds) :
 *   - au boot : un SCAN I2C qui liste les adresses trouvees (0x20 attendu) ;
 *   - ensuite le mot 16 bits lu. AU REPOS -> 0xFFFF (rien enfonce).
 *     Un appui fait tomber le bit correspondant a 0 :
 *       P00 -> 0xFFFE   P01 -> 0xFFFD   ...   P16 -> 0xBFFF   P17 -> 0x7FFF
 *   - a chaque changement, la liste des boutons (bits) enfonces.
 *
 * Diagnostic rapide :
 *   - "aucune adresse trouvee"        -> SDA/SCL debranches/inverses, ou pas de pull-ups.
 *   - 0x20 absent mais d'autres presents-> A0/A1/A2 pas a GND (mauvaise adresse).
 *   - mot = 0x0000 / fige / qui saute  -> pull-ups I2C manquants, fils trop longs, GND non commun.
 */

#include <Arduino.h>
#include <Wire.h>

// ─── Reglages ────────────────────────────────────────────────────────────────
#define PCF_ADDR  0x20     // A0/A1/A2 a GND
#define PCF_SDA   21       // I2C data
#define PCF_SCL   22       // I2C clock
#define I2C_HZ    100000   // 100 kHz : robuste

uint16_t lastWord = 0xFFFF;

// ─── Scan I2C : liste les adresses qui repondent ─────────────────────────────
void i2cScan() {
    Serial.println("[SCAN] recherche des peripheriques I2C...");
    int found = 0;
    for (uint8_t addr = 1; addr < 127; addr++) {
        Wire.beginTransmission(addr);
        if (Wire.endTransmission() == 0) {
            Serial.printf("   trouve : 0x%02X%s\n", addr, addr == PCF_ADDR ? "  <- PCF8575 attendu" : "");
            found++;
        }
    }
    if (found == 0)
        Serial.println("   AUCUNE adresse : verifie SDA/SCL, l'alim 3V3, le GND commun et les pull-ups.");
}

// Lit les 16 entrees. true si le module a repondu ; out = etat (bit a 1 = relache).
bool pcfRead(uint16_t &out) {
    if (Wire.requestFrom((uint8_t)PCF_ADDR, (uint8_t)2) != 2) return false;
    uint8_t lo = Wire.read();      // P00..P07
    uint8_t hi = Wire.read();      // P10..P17
    out = (uint16_t)lo | ((uint16_t)hi << 8);
    return true;
}

// Imprime le mot en hex + binaire, et la liste des bits a 0 (boutons enfonces).
void printWord(uint16_t w) {
    Serial.printf("mot = 0x%04X  b'", w);
    for (int b = 15; b >= 0; b--) { Serial.print((w >> b) & 1); if (b == 8) Serial.print(' '); }
    Serial.print("'  enfonces:");
    bool any = false;
    for (int b = 0; b < 16; b++)
        if (!((w >> b) & 1)) {                 // bit 0..7 = P00..P07 ; 8..15 = P10..P17
            int port = b / 8, pin = b % 8;
            Serial.printf(" P%d%d(bit%d)", port, pin, b);
            any = true;
        }
    if (!any) Serial.print(" (aucun)");
    Serial.println();
}

void setup() {
    Serial.begin(115200);
    delay(300);
    Serial.println("\n=== TEST PCF8575 ===");

    Wire.begin(PCF_SDA, PCF_SCL);
    Wire.setClock(I2C_HZ);

    i2cScan();

    // Met toutes les broches en ENTREE (ecrit des 1 -> pull-up interne).
    Wire.beginTransmission(PCF_ADDR);
    Wire.write(0xFF); Wire.write(0xFF);
    uint8_t err = Wire.endTransmission();
    Serial.printf("[INIT] 0x%02X : %s\n", PCF_ADDR,
                  err == 0 ? "OK (le module repond)"
                           : "AUCUNE REPONSE a cette adresse");
    Serial.println("[PRET] appuie sur les boutons. Au repos : mot = 0xFFFF.\n");
}

void loop() {
    uint16_t w;
    if (!pcfRead(w)) {
        static uint32_t t = 0;
        if (millis() - t > 1000) { t = millis(); Serial.println("[ERR] pas de reponse du PCF8575 (bus ?)"); }
        delay(20);
        return;
    }

    if (w != lastWord) {                        // sur changement : etat immediat
        lastWord = w;
        printWord(w);
    }

    static uint32_t hb = 0;                      // battement toutes les 2 s (mot courant)
    if (millis() - hb > 2000) { hb = millis(); Serial.print("[repos] "); printWord(w); }

    delay(15);                                   // ~65 Hz, anti-rebond simple par la lecture
}
