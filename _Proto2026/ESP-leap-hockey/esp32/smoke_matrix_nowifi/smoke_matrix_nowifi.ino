/*
 * FUMÉE VIVANTE — TEST SANS WIFI
 *
 * Strictement identique à smoke_matrix.ino (même simulation, même rendu),
 * mais sans WiFi ni UDP du tout. La main est toujours absente : on ne voit
 * que la fumée ambiante qui évolue seule.
 *
 * But : isoler si les stries/teinte bleue viennent du WiFi ou de la
 * simulation elle-même (niveaux de gris qui changent vite, vs le dégradé
 * statique de wiring_test.ino qui lui ne change jamais).
 *
 * Si ce sketch est PROPRE -> le WiFi est bien la cause, il faut continuer à
 * chercher une marge de timing côté I2S/CPU.
 * Si ce sketch a DÉJÀ les mêmes stries -> ce n'est pas le WiFi, c'est la
 * simulation dynamique elle-même (changement rapide de niveaux de gris) qui
 * révèle un souci matériel que les aplats/dégradés statiques ne révèlent pas.
 */

#include <Arduino.h>
#include <ESP32-HUB75-MatrixPanel-I2S-DMA.h>

#define PANEL_W   64
#define PANEL_H   64
#define PANEL_CHAIN 1

MatrixPanel_I2S_DMA *matrix = nullptr;

static uint8_t densityA[PANEL_W][PANEL_H];
static uint8_t densityB[PANEL_W][PANEL_H];
uint8_t (*densityCur)[PANEL_H] = densityA;
uint8_t (*densityNext)[PANEL_H] = densityB;

#define FLOW_SPEED 0.9f
#define DECAY      0.985f

float noise2(float x, float y) {
    return sinf(x * 0.13f + y * 0.07f) * 0.5f +
           sinf(x * 0.05f - y * 0.11f + 1.7f) * 0.5f;
}

void flowAt(float x, float y, float t, float &fx, float &fy) {
    float angle = noise2(x * 0.08f + t * 0.35f, y * 0.08f - t * 0.22f) * 3.14159f * 2.0f;
    fx = cosf(angle) * FLOW_SPEED;
    fy = sinf(angle) * FLOW_SPEED;
}

#define COARSE 8
#define COARSE_NX (PANEL_W / COARSE + 2)
#define COARSE_NY (PANEL_H / COARSE + 2)
static float coarseFx[COARSE_NX][COARSE_NY];
static float coarseFy[COARSE_NX][COARSE_NY];

void buildCoarseFlow(float t) {
    for (int cx = 0; cx < COARSE_NX; cx++) {
        for (int cy = 0; cy < COARSE_NY; cy++) {
            flowAt(cx * COARSE, cy * COARSE, t, coarseFx[cx][cy], coarseFy[cx][cy]);
        }
    }
}

void flowAtFast(int x, int y, float &fx, float &fy) {
    float gx = (float)x / COARSE, gy = (float)y / COARSE;
    int cx0 = (int)gx, cy0 = (int)gy;
    int cx1 = cx0 + 1, cy1 = cy0 + 1;
    float tx = gx - cx0, ty = gy - cy0;

    fx = coarseFx[cx0][cy0] * (1 - tx) * (1 - ty) + coarseFx[cx1][cy0] * tx * (1 - ty)
       + coarseFx[cx0][cy1] * (1 - tx) * ty       + coarseFx[cx1][cy1] * tx * ty;
    fy = coarseFy[cx0][cy0] * (1 - tx) * (1 - ty) + coarseFy[cx1][cy0] * tx * (1 - ty)
       + coarseFy[cx0][cy1] * (1 - tx) * ty       + coarseFy[cx1][cy1] * tx * ty;
}

float sampleDensity(float x, float y) {
    if (x < 0) x = 0;
    if (y < 0) y = 0;
    if (x > PANEL_W - 1.001f) x = PANEL_W - 1.001f;
    if (y > PANEL_H - 1.001f) y = PANEL_H - 1.001f;

    int x0 = (int)x, y0 = (int)y;
    int x1 = x0 + 1, y1 = y0 + 1;
    float tx = x - x0, ty = y - y0;

    float v00 = densityCur[x0][y0];
    float v10 = densityCur[x1][y0];
    float v01 = densityCur[x0][y1];
    float v11 = densityCur[x1][y1];

    float a = v00 * (1 - tx) + v10 * tx;
    float b = v01 * (1 - tx) + v11 * tx;
    return a * (1 - ty) + b * ty;
}

void stepSimulation(float t) {
    buildCoarseFlow(t);

    for (int x = 0; x < PANEL_W; x++) {
        for (int y = 0; y < PANEL_H; y++) {
            float fx, fy;
            flowAtFast(x, y, fx, fy);
            float val = sampleDensity(x - fx, y - fy) * DECAY;
            densityNext[x][y] = (uint8_t)(val > 255 ? 255 : val);
        }
    }

    for (int i = 0; i < 6; i++) {
        int x = random(PANEL_W), y = random(PANEL_H);
        int val = densityNext[x][y] + random(40, 120);
        densityNext[x][y] = (uint8_t)(val > 255 ? 255 : val);
    }

    uint8_t (*tmp)[PANEL_H] = densityCur;
    densityCur = densityNext;
    densityNext = tmp;
}

// ─── Correction couleur par moitié ────────────────────────────────────────────
// Le panneau a une teinte légèrement différente entre le haut (plus bleu) et
// le bas (plus rouge) — probablement une différence de calibration entre les
// deux puces driver / lots de LED. On compense en logiciel : ajuste ces gains
// (0.0–1.5) à l'œil jusqu'à ce que les deux moitiés paraissent neutres.
#define TOP_R_GAIN 1.15f
#define TOP_G_GAIN 1.00f
#define TOP_B_GAIN 0.85f
#define BOT_R_GAIN 0.85f
#define BOT_G_GAIN 1.00f
#define BOT_B_GAIN 1.15f

void renderSmoke() {
    for (int x = 0; x < PANEL_W; x++) {
        for (int y = 0; y < PANEL_H; y++) {
            uint8_t d = densityCur[x][y];
            float r = d;
            float g = d;
            float b = min(255, d + 35);

            if (y < PANEL_H / 2) {
                r *= TOP_R_GAIN; g *= TOP_G_GAIN; b *= TOP_B_GAIN;
            } else {
                r *= BOT_R_GAIN; g *= BOT_G_GAIN; b *= BOT_B_GAIN;
            }
            if (r > 255) r = 255;
            if (g > 255) g = 255;
            if (b > 255) b = 255;

            matrix->drawPixel(x, y, matrix->color565((uint8_t)r, (uint8_t)g, (uint8_t)b));
        }
    }
}

void setup() {
    Serial.begin(115200);
    delay(200);
    Serial.println("=== Boot smoke_matrix_nowifi ===");
    randomSeed(esp_random());

    HUB75_I2S_CFG cfg(PANEL_W, PANEL_H, PANEL_CHAIN);
    cfg.gpio.e = 32;
    cfg.i2sspeed = HUB75_I2S_CFG::HZ_8M;
    cfg.double_buff = true;
    matrix = new MatrixPanel_I2S_DMA(cfg);
    matrix->begin();
    matrix->setBrightness8(90);
    matrix->clearScreen();
    matrix->flipDMABuffer();

    memset(densityA, 0, sizeof(densityA));
    memset(densityB, 0, sizeof(densityB));

    Serial.println("Setup termine, entree dans loop() (pas de WiFi).");
}

void loop() {
    float t = millis() / 1000.0f;
    stepSimulation(t);
    renderSmoke();
    matrix->flipDMABuffer();
    delay(16);
}
