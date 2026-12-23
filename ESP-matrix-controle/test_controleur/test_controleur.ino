/*
 * TEST CONTROLEUR — verifie les boutons, le potentiometre et les capteurs
 * de la manette (manette_capteurs), SANS radio ni matrice.
 *
 * A ouvrir dans le MONITEUR SERIE a 115200 bauds. Il affiche :
 *   - chaque APPUI / RELACHEMENT de bouton, avec le numero de broche ;
 *   - toutes les 250 ms, la valeur BRUTE (0..4095) du potentiometre et des
 *     capteurs, avec une barre, et l'ecart min..max vu depuis le demarrage.
 *
 * ── Comment lire le resultat pour le potentiometre (GPIO4) ──────────────────
 *   Tourne le pot a fond dans les deux sens en regardant la ligne [POT].
 *   - L'ecart (span) atteint ~3000-4095  -> le pot marche : le probleme etait
 *     ailleurs (calibration POT_MIN/MAX, ou pin ADC2 avec radio dans le vrai
 *     sketch). Reporte les min/max lus dans manette_capteurs (POT_MIN/POT_MAX).
 *   - La valeur NE BOUGE PAS (span < ~50)  -> probleme de CABLAGE :
 *       * curseur (broche du milieu) bien sur GPIO4 ?
 *       * les deux extremites sur 3V3 et GND (pas l'inverse d'un cote seul) ?
 *       * soudures / breadboard : contact du curseur ?
 *   - La valeur est collee a 0 ou a 4095 tout le temps  -> une extremite n'est
 *     pas alimentee (3V3 ou GND manquant), ou le curseur touche une butee.
 *
 *   NOTE IMPORTANTE : ce test n'allume PAS la radio, donc GPIO4 est lu meme si
 *   c'est une broche ADC2. Dans le vrai sketch (radio active), seul l'ADC1
 *   fonctionne. Sur ESP32-S3, GPIO4 = ADC1 (ok). Sur ESP32 CLASSIQUE, GPIO4 =
 *   ADC2 : il marchera ICI mais PAS dans manette_capteurs -> il faudrait alors
 *   deplacer le pot sur un pin ADC1 (32/33/34/35/36/39).
 *
 * Carte : la meme que la manette (esp32:esp32:esp32s3).
 */

#include <Arduino.h>

// Boutons de la manette (memes broches que manette_capteurs).
const int   NBTN = 7;
const uint8_t BTN_PIN[NBTN]  = { 12, 14, 27, 16, 17, 18, 5 };
const char*   BTN_NAME[NBTN] = {
    "12 (CARRE)", "14 (ONDE)", "27 (VERTICAL)", "16 (OSCILLO)",
    "17 (SPECTRE)", "18 (SUIVANT)", "5 (VARIANTE)"
};

// Entrees analogiques.
const int PIN_POT = 34;   // potentiometre a tester
const int PIN_A   = 1;   // capteur A (vitesse)
const int PIN_B   = 2;   // capteur B (couleur)

bool     btnLast[NBTN];
uint32_t btnChange[NBTN];
const uint32_t DEBOUNCE_MS = 25;

int potMin = 2048, potMax = 0;   // etendue vue sur le pot depuis le boot

// Petite barre ASCII proportionnelle a v/4095.
void bar(int v) {
    int n = v * 20 / 1024;
    Serial.print('[');
    for (int i = 0; i < 20; i++) Serial.print(i < n ? '#' : '.');
    Serial.print(']');
}

void setup() {
    Serial.begin(115200);
    delay(300);
    Serial.println("\n\n=== TEST CONTROLEUR (boutons + pot + capteurs) ===");
    Serial.println("Appuie sur les boutons et tourne le potentiometre.");
    Serial.println("Le pot est sur GPIO4. Objectif : voir [POT] varier de ~0 a ~4095.\n");

    for (int i = 0; i < NBTN; i++) {
        pinMode(BTN_PIN[i], INPUT_PULLUP);
        btnLast[i] = (digitalRead(BTN_PIN[i]) == LOW);
        btnChange[i] = 0;
        // Un bouton lu APPUYE alors que tu n'y touches pas = cablage suspect
        // (broche non reliee a GND, ou pin de strapping tiree au mauvais niveau).
        if (btnLast[i]) Serial.printf("  ATTENTION: %s deja LOW au demarrage (cablage ?)\n", BTN_NAME[i]);
    }

    analogReadResolution(12);
    analogSetPinAttenuation(PIN_POT, ADC_11db);   // pleine echelle ~0..3.3V
    analogSetPinAttenuation(PIN_A,   ADC_11db);
    analogSetPinAttenuation(PIN_B,   ADC_11db);
}

void loop() {
    uint32_t now = millis();

    // 1) Boutons : signale chaque changement (appui ET relachement).
    for (int i = 0; i < NBTN; i++) {
        bool pressed = (digitalRead(BTN_PIN[i]) == LOW);
        if (pressed != btnLast[i] && (now - btnChange[i]) >= DEBOUNCE_MS) {
            btnLast[i] = pressed;
            btnChange[i] = now;
            Serial.printf("[BOUTON] %-14s %s\n", BTN_NAME[i], pressed ? "APPUYE" : "relache");
        }
    }

    // 2) Analogique : etat periodique.
    static uint32_t lastPrint = 0;
    if (now - lastPrint >= 250) {
        lastPrint = now;

        int pot = analogRead(PIN_POT);
        int mv  = analogReadMilliVolts(PIN_POT);
        if (pot < potMin) potMin = pot;
        if (pot > potMax) potMax = pot;
        int span = potMax - potMin;

        Serial.print("[POT] GPIO4 raw="); Serial.print(pot);
        Serial.print(" ("); Serial.print(mv); Serial.print(" mV) ");
        bar(pot);
        Serial.print(" span="); Serial.print(span);
        Serial.println();

    }

    delay(2);
}
