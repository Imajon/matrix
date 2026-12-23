/*
 * WIRING TEST — vérifie le câblage HUB75 sans dépendre du WiFi.
 * Flash ce sketch seul (pas hockey_matrix.ino) pour valider les branchements.
 *
 * Ce que tu dois voir, dans l'ordre, en boucle :
 *   1. Plein écran ROUGE (2s)      -> si une partie reste noire/autre couleur : R1/R2 mal câblé
 *   2. Plein écran VERT (2s)       -> idem pour G1/G2
 *   3. Plein écran BLEU (2s)       -> idem pour B1/B2
 *   4. 8 bandes horizontales de couleurs différentes empilées (3s)
 *      -> si des bandes sont dédoublées, inversées ou répétées : A/B/C/D/E mal câblé
 *      -> la bande la plus basse doit être la 8e couleur de la liste ; si l'image
 *         est coupée en deux moitiés se chevauchant, E est probablement faux/absent
 *   5. Texte blanc défilant "OK 0123456789" sur toute la largeur (en continu)
 *      -> si le texte est déformé, dédoublé ou scintille fort : CLK/LAT/OE à vérifier
 *   6. Dégradé de gris statique, horizontal puis vertical (4s chacun)
 *      -> teste les niveaux de gris (PWM) sans aucun calcul ni WiFi. Si une
 *         moitié du panneau garde une teinte différente (ex: plus bleue) ou
 *         des stries QUI PERSISTENT ICI, c'est un problème matériel (signal/
 *         alimentation/connexion), PAS un problème de charge logicielle.
 *
 * Si une COULEUR entière déborde sur une autre zone (ex: du rouge apparaît
 * pendant le test vert) -> R1/G1/B1/R2/G2/B2 inversés entre eux.
 * Si l'image est divisée en 2 ou 4 blocs répétés -> ligne(s) d'adresse A-E fausses.
 */

#include <Arduino.h>
#include <ESP32-HUB75-MatrixPanel-I2S-DMA.h>

#define PANEL_W   64
#define PANEL_H   64
#define PANEL_CHAIN 1

MatrixPanel_I2S_DMA *matrix = nullptr;

uint16_t C_RED, C_GREEN, C_BLUE, C_WHITE, C_BLACK;
uint16_t BAND_COLORS[8];

void setup() {
    Serial.begin(115200);

    HUB75_I2S_CFG cfg(PANEL_W, PANEL_H, PANEL_CHAIN);
    cfg.gpio.e = 32;   // panneau 64x64 -> ligne d'adresse E requise

    matrix = new MatrixPanel_I2S_DMA(cfg);
    matrix->begin();
    matrix->setBrightness8(80);
    matrix->clearScreen();

    C_RED   = matrix->color565(255, 0, 0);
    C_GREEN = matrix->color565(0, 255, 0);
    C_BLUE  = matrix->color565(0, 0, 255);
    C_WHITE = matrix->color565(255, 255, 255);
    C_BLACK = matrix->color565(0, 0, 0);

    BAND_COLORS[0] = C_RED;
    BAND_COLORS[1] = matrix->color565(255, 128, 0);
    BAND_COLORS[2] = matrix->color565(255, 255, 0);
    BAND_COLORS[3] = C_GREEN;
    BAND_COLORS[4] = matrix->color565(0, 255, 255);
    BAND_COLORS[5] = C_BLUE;
    BAND_COLORS[6] = matrix->color565(255, 0, 255);
    BAND_COLORS[7] = C_WHITE;
}

void showSolid(uint16_t color, int ms) {
    matrix->fillScreen(color);
    delay(ms);
}

void showBands(int ms) {
    matrix->clearScreen();
    int bandH = PANEL_H / 8;
    for (int i = 0; i < 8; i++) {
        matrix->fillRect(0, i * bandH, PANEL_W, bandH, BAND_COLORS[i]);
    }
    delay(ms);
}

void scrollText() {
    const char* msg = "OK 0123456789  ";
    int textW = strlen(msg) * 6;
    matrix->setTextColor(C_WHITE);
    matrix->setTextSize(1);

    for (int x = PANEL_W; x > -textW; x -= 1) {
        matrix->clearScreen();
        matrix->setCursor(x, PANEL_H / 2 - 4);
        matrix->print(msg);
        delay(25);
    }
}

void showGradientH(int ms) {
    for (int x = 0; x < PANEL_W; x++) {
        uint8_t v = (uint8_t)(x * 255 / (PANEL_W - 1));
        matrix->fillRect(x, 0, 1, PANEL_H, matrix->color565(v, v, v));
    }
    delay(ms);
}

void showGradientV(int ms) {
    for (int y = 0; y < PANEL_H; y++) {
        uint8_t v = (uint8_t)(y * 255 / (PANEL_H - 1));
        matrix->fillRect(0, y, PANEL_W, 1, matrix->color565(v, v, v));
    }
    delay(ms);
}

void loop() {
    showSolid(C_RED, 2000);
    showSolid(C_GREEN, 2000);
    showSolid(C_BLUE, 2000);
    showBands(3000);
    scrollText();
    showGradientH(4000);
    showGradientV(4000);
}
