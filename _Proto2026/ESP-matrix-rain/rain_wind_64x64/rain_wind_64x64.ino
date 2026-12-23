/*
 * PLUIE AU VENT — 64x64 LED Matrix
 * Champ de pluie dont l'inclinaison varie comme sous l'effet de rafales de
 * vent intermittentes : périodes calmes (pluie ~verticale) entrecoupées de
 * rafales (pluie fortement inclinée), avec transition douce entre les deux
 * et une légère turbulence propre à chaque goutte pour un rendu organique.
 *
 * Librairie : ESP32-HUB75-MatrixPanel-I2S-DMA
 */

#include <Arduino.h>
#include <ESP32-HUB75-MatrixPanel-I2S-DMA.h>
#include <math.h>

// ─── Configuration panneau ───────────────────────────────────────────────────
#define PANEL_W     64
#define PANEL_H     64
#define PANEL_CHAIN 1

MatrixPanel_I2S_DMA *matrix = nullptr;

// ─── Gouttes ──────────────────────────────────────────────────────────────────
#define NUM_DROPS 160

struct Drop {
    float x, y;       // position (peut déborder légèrement des bords)
    float depth;       // 0 (loin, lent, fin) .. 1 (proche, rapide, épais)
    float speed;        // vitesse de chute (px/frame)
    float len;           // longueur du trait
    float phase;          // déphasage turbulence individuelle
};

Drop drops[NUM_DROPS];

// ─── Vent : rafales intermittentes ───────────────────────────────────────────
enum WindState { CALM, GUSTING };
WindState windState   = CALM;
unsigned long windUntil = 0;

float windAngle  = 0.0f;   // angle courant (rad), 0 = vertical
float windTarget = 0.0f;   // angle visé par l'état courant

const float MAX_GUST_ANGLE = 0.85f; // ~49° d'inclinaison max en rafale

// ─── Utilitaires ──────────────────────────────────────────────────────────────
float frand(float lo, float hi) {
    return lo + (hi - lo) * (random(0, 10000) / 10000.0f);
}

void spawnDrop(Drop &d, bool randomHeight) {
    d.depth = frand(0.15f, 1.0f);
    d.speed = 0.6f + d.depth * 1.6f;
    d.len   = 2.0f + d.depth * 6.0f;
    d.phase = frand(0.0f, 1000.0f);
    d.x     = frand(-10, PANEL_W + 10);
    d.y     = randomHeight ? frand(-PANEL_H, 0) : -d.len - 1;
}

void updateWind() {
    unsigned long now = millis();

    if (now > windUntil) {
        if (windState == CALM) {
            windState  = GUSTING;
            windTarget = frand(0.35f, MAX_GUST_ANGLE) * (random(0, 2) ? 1.0f : -1.0f);
            windUntil  = now + (unsigned long)frand(1200, 3500); // durée de la rafale
        } else {
            windState  = CALM;
            windTarget = frand(-0.06f, 0.06f); // quasi vertical, léger flottement
            windUntil  = now + (unsigned long)frand(2000, 5000); // durée du calme
        }
    }

    // transition douce (ease) vers l'angle visé
    windAngle += (windTarget - windAngle) * 0.02f;
}

// ─── Setup ────────────────────────────────────────────────────────────────────
void setup() {
    Serial.begin(115200);
    randomSeed(analogRead(0));

    HUB75_I2S_CFG cfg(PANEL_W, PANEL_H, PANEL_CHAIN);
    // Ajustez les pins selon votre câblage si nécessaire :
    // cfg.gpio.r1 = 25; cfg.gpio.g1 = 26; ...

    matrix = new MatrixPanel_I2S_DMA(cfg);
    matrix->begin();
    matrix->setBrightness8(80);
    matrix->clearScreen();

    for (int i = 0; i < NUM_DROPS; i++) spawnDrop(drops[i], true);

    windUntil = millis() + 2000; // démarre en calme
}

// ─── Loop ─────────────────────────────────────────────────────────────────────
void loop() {
    updateWind();
    matrix->clearScreen();

    for (int i = 0; i < NUM_DROPS; i++) {
        Drop &d = drops[i];

        // turbulence individuelle : chaque goutte oscille légèrement autour
        // de l'angle de vent global, pour un mouvement moins mécanique
        float turbulence = sinf(millis() * 0.0015f + d.phase) * 0.06f * d.depth;
        float angle = windAngle + turbulence;

        float dx = sinf(angle) * d.speed;
        float dy = cosf(angle) * d.speed;

        d.x += dx;
        d.y += dy;

        // couleur bleutée, plus claire et plus saturée pour les gouttes proches
        uint8_t r = (uint8_t)(30  + d.depth * 40);
        uint8_t g = (uint8_t)(70  + d.depth * 90);
        uint8_t b = (uint8_t)(160 + d.depth * 95);
        uint16_t color = matrix->color565(r, g, b);

        float tx = d.x - dx * d.len;
        float ty = d.y - dy * d.len;
        matrix->drawLine((int)tx, (int)ty, (int)d.x, (int)d.y, color);

        if (d.y - d.len > PANEL_H + 4 || d.x < -20 || d.x > PANEL_W + 20) {
            spawnDrop(d, false);
        }
    }

    delay(16); // ~60 fps
}
