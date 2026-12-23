/*
 * PARCOURS — 64x64 LED Matrix
 * Moteur d'animations paramétrable, première brique d'une série d'effets
 * esthétiques destinés à servir de base à des jeux pilotés par capteurs.
 *
 * Effets (permutent automatiquement, 10 s chacun) :
 *   0. CARRÉS      — LED parcourant le périmètre de carrés concentriques (4..64)
 *   1. HORIZONTAL  — mouvement gauche <-> droite
 *   2. VERTICAL    — mouvement haut <-> bas
 *   3. DIAGONALE   — mouvement en biais
 * Chaque particule laisse une légère traînée qui s'estompe.
 *
 * Tous les paramètres réglables sont regroupés dans le bloc « PARAMÈTRES ».
 * Le même moteur est reproduit dans le simulateur HTML (simulator.html) pour
 * tester les réglages avant de flasher.
 *
 * Librairie : ESP32-HUB75-MatrixPanel-I2S-DMA
 */

#include <Arduino.h>
#include <ESP32-HUB75-MatrixPanel-I2S-DMA.h>
#include <math.h>

// ═══════════════════════════════════════════════════════════════════════════
//  PARAMÈTRES MODIFIABLES
// ═══════════════════════════════════════════════════════════════════════════
int   NUM_PARTICLES   = 10;      // nombre de particules / carrés (1..MAX_PARTICLES)
float BASE_SPEED      = 1.0f;    // vitesse de base (px/frame)
float SPEED_SPREAD    = 0.6f;    // écart de vitesse entre particules (0 = toutes identiques)
bool  USE_COLOR       = true;    // true = couleur (arc-en-ciel), false = blanc
int   ROTATION_MODE   = 0;       // 0 = sens alternés | +1 = un seul sens (horaire/aller)
                                 //                    | -1 = un seul sens (anti-horaire/retour)
uint8_t GLOBAL_BRIGHTNESS = 90;  // luminosité globale du panneau (0..255)

#define EFFECT_DURATION_MS 10000 // durée de chaque effet avant permutation (ms)
#define AUTO_CYCLE         true   // false = reste sur START_EFFECT en permanence
#define START_EFFECT       0      // effet affiché au démarrage

// Traînée
#define TRAIL_SAMPLES 12         // nombre de points échantillonnés derrière la tête
#define TRAIL_STEP    0.55f      // espacement entre deux points de traînée (px)
#define HEAD_LEVEL    255        // luminosité de la tête (0..255)

#define MAX_PARTICLES 64
// ═══════════════════════════════════════════════════════════════════════════

// ─── Configuration panneau ───────────────────────────────────────────────────
#define PANEL_W     64
#define PANEL_H     64
#define PANEL_CHAIN 1

MatrixPanel_I2S_DMA *matrix = nullptr;

const float CX = (PANEL_W - 1) / 2.0f;   // centre géométrique (31.5 sur 64 px)
const float CY = (PANEL_H - 1) / 2.0f;

// ─── Effets ────────────────────────────────────────────────────────────────
enum Effect { EFF_SQUARES, EFF_LINEAR_H, EFF_LINEAR_V, EFF_LINEAR_D, EFF_COUNT };
int  currentEffect = START_EFFECT;
unsigned long effectSince = 0;

// ─── Particules (état générique réutilisé par tous les effets) ───────────────
struct Particle {
    float side;     // taille du carré (effet CARRÉS)
    float pos;      // distance parcourue sur le périmètre (effet CARRÉS)
    float x, y;     // position courante (effets linéaires)
    float ux, uy;   // direction unitaire du déplacement (effets linéaires)
    float speed;    // vitesse (px/frame)
    int   dir;      // sens de rotation / d'avancement (+1 / -1)
    uint8_t hue;    // teinte de base (mode couleur)
};
Particle P[MAX_PARTICLES];

// ─── Utilitaires ─────────────────────────────────────────────────────────────
float frand(float lo, float hi) {
    return lo + (hi - lo) * (random(0, 10000) / 10000.0f);
}

// HSV -> RGB (h,s,v sur 0..255)
void hsv2rgb(uint8_t h, uint8_t s, uint8_t v, uint8_t &r, uint8_t &g, uint8_t &b) {
    uint8_t region = h / 43;
    uint8_t rem    = (h - region * 43) * 6;
    uint8_t p = (v * (255 - s)) >> 8;
    uint8_t q = (v * (255 - ((s * rem) >> 8))) >> 8;
    uint8_t t = (v * (255 - ((s * (255 - rem)) >> 8))) >> 8;
    switch (region) {
        case 0:  r = v; g = t; b = p; break;
        case 1:  r = q; g = v; b = p; break;
        case 2:  r = p; g = v; b = t; break;
        case 3:  r = p; g = q; b = v; break;
        case 4:  r = t; g = p; b = v; break;
        default: r = v; g = p; b = q; break;
    }
}

// Dépose un point (blanc ou coloré) atténué par f (0..1). Clippe hors panneau.
void plot(float x, float y, uint8_t hue, float f) {
    int px = (int)lroundf(x);
    int py = (int)lroundf(y);
    if (px < 0 || px >= PANEL_W || py < 0 || py >= PANEL_H) return;

    float ff = f * f;                        // atténuation quadratique = fondu doux
    uint8_t r, g, b;
    if (USE_COLOR) {
        hsv2rgb(hue, 255, (uint8_t)(HEAD_LEVEL * ff), r, g, b);
    } else {
        r = g = b = (uint8_t)(HEAD_LEVEL * ff);
    }
    matrix->drawPixelRGB888(px, py, r, g, b);
}

// Ramène une coordonnée dans [0, size) — enroulement torique (effets linéaires).
float wrap(float v, float size) {
    v = fmodf(v, size);
    if (v < 0) v += size;
    return v;
}

// Point sur le périmètre d'un carré centré, à la distance d (sens horaire).
void perimeterPoint(float side, float d, float &x, float &y) {
    float h    = side / 2.0f;
    float left = CX - h, right = CX + h;
    float top  = CY - h, bottom = CY + h;
    float perim = 4.0f * side;
    d = fmodf(d, perim);
    if (d < 0) d += perim;

    if (d < side)            { x = left + d;                 y = top; }
    else if (d < 2 * side)   { x = right;                    y = top + (d - side); }
    else if (d < 3 * side)   { x = right - (d - 2 * side);   y = bottom; }
    else                     { x = left;                     y = bottom - (d - 3 * side); }
}

// Sens d'une particule selon ROTATION_MODE (0 = alterné, ±1 = imposé).
int dirFor(int i) {
    if (ROTATION_MODE > 0) return +1;
    if (ROTATION_MODE < 0) return -1;
    return (i % 2 == 0) ? +1 : -1;
}

// Vitesse propre à la particule i (répartie autour de BASE_SPEED).
float speedFor(int i, int n) {
    if (n <= 1) return BASE_SPEED;
    float t = (float)i / (n - 1);            // 0..1
    return BASE_SPEED * (1.0f + SPEED_SPREAD * (t - 0.5f) * 2.0f);
}

// ─── Initialisation d'un effet ───────────────────────────────────────────────
void initEffect(int eff) {
    int n = constrain(NUM_PARTICLES, 1, MAX_PARTICLES);

    for (int i = 0; i < n; i++) {
        Particle &p = P[i];
        p.speed = fabsf(speedFor(i, n));
        p.dir   = dirFor(i);
        p.hue   = (uint8_t)(i * 255 / n);

        if (eff == EFF_SQUARES) {
            // Carrés concentriques de 4 px au côté complet du panneau.
            float minS = 4.0f, maxS = (float)PANEL_W;
            p.side = (n == 1) ? maxS : minS + (maxS - minS) * i / (n - 1);
            p.pos  = 4.0f * p.side * ((float)i / n);   // départs répartis
        } else {
            // Effets linéaires : direction selon l'axe de l'effet.
            float dx = 0, dy = 0;
            if (eff == EFF_LINEAR_H) { dx = 1; dy = 0; }
            else if (eff == EFF_LINEAR_V) { dx = 0; dy = 1; }
            else /* EFF_LINEAR_D */ { dx = 0.70710678f; dy = 0.70710678f; }
            p.ux = dx * p.dir;
            p.uy = dy * p.dir;
            p.x  = frand(0, PANEL_W);
            p.y  = frand(0, PANEL_H);
        }
    }
}

// ─── Rendu d'un effet ────────────────────────────────────────────────────────
void renderEffect(int eff) {
    int n = constrain(NUM_PARTICLES, 1, MAX_PARTICLES);
    float x, y;

    for (int i = 0; i < n; i++) {
        Particle &p = P[i];

        if (eff == EFF_SQUARES) {
            p.pos += p.speed * p.dir;
            for (int k = TRAIL_SAMPLES; k >= 0; k--) {
                float d = p.pos - p.dir * (k * TRAIL_STEP);
                perimeterPoint(p.side, d, x, y);
                plot(x, y, p.hue, 1.0f - (float)k / (TRAIL_SAMPLES + 1));
            }
        } else {
            // Avance + enroulement torique (traversée continue des bords).
            p.x = wrap(p.x + p.ux * p.speed, PANEL_W);
            p.y = wrap(p.y + p.uy * p.speed, PANEL_H);
            for (int k = TRAIL_SAMPLES; k >= 0; k--) {
                float tx = wrap(p.x - p.ux * (k * TRAIL_STEP), PANEL_W);
                float ty = wrap(p.y - p.uy * (k * TRAIL_STEP), PANEL_H);
                plot(tx, ty, p.hue, 1.0f - (float)k / (TRAIL_SAMPLES + 1));
            }
        }
    }
}

// ─── Setup ────────────────────────────────────────────────────────────────────
void setup() {
    Serial.begin(115200);
    randomSeed(analogRead(0));

    HUB75_I2S_CFG cfg(PANEL_W, PANEL_H, PANEL_CHAIN);
    // Ajustez les pins selon votre câblage si nécessaire :
    // cfg.gpio.r1 = 25; cfg.gpio.g1 = 26; ...
    cfg.gpio.e      = 32;                     // requis pour un panneau 64x64 (scan 1/32)
    cfg.i2sspeed    = HUB75_I2S_CFG::HZ_8M;   // plus stable face aux micro-coupures DMA
    cfg.double_buff = true;                    // pas de déchirement pendant le dessin

    matrix = new MatrixPanel_I2S_DMA(cfg);
    matrix->begin();
    matrix->setBrightness8(GLOBAL_BRIGHTNESS);
    matrix->clearScreen();

    currentEffect = START_EFFECT;
    initEffect(currentEffect);
    effectSince = millis();
}

// ─── Loop ─────────────────────────────────────────────────────────────────────
void loop() {
    // Permutation automatique toutes les EFFECT_DURATION_MS.
    if (AUTO_CYCLE && millis() - effectSince >= EFFECT_DURATION_MS) {
        currentEffect = (currentEffect + 1) % EFF_COUNT;
        initEffect(currentEffect);
        effectSince = millis();
    }

    matrix->clearScreen();
    renderEffect(currentEffect);
    matrix->flipDMABuffer();   // requis avec double_buff
    delay(16);                  // ~60 fps
}
