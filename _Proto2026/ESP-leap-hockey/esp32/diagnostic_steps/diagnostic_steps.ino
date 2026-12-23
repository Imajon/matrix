/*
 * DIAGNOSTIC PROGRESSIF — isoler la cause exacte du défaut (teinte bleu/rouge,
 * ghosting) observé avec la fumée mais absent des aplats/dégradés statiques.
 *
 * Principe : changer UNE seule variable à la fois, du plus simple au plus
 * complexe, en annonçant chaque étape sur le port Série. Note à quelle étape
 * le défaut apparaît pour la première fois — ça nous dira précisément quelle
 * caractéristique du signal le déclenche.
 *
 * Pas de WiFi (variable déjà isolée et confirmée responsable des stries
 * intermittentes séparément — ici on cherche la cause du second défaut,
 * la teinte fixe par moitié).
 *
 * Étapes, dans l'ordre, en boucle :
 *   1. Damier 1px, contraste 32   (case sombre / case claire, écart faible)
 *   2. Damier 1px, contraste 64
 *   3. Damier 1px, contraste 128
 *   4. Damier 1px, contraste 255  (noir / blanc pur)
 *      -> isole : la MAGNITUDE du contraste entre pixels/lignes voisines.
 *         Note à partir de quel contraste le défaut apparaît (s'il apparaît).
 *   5. Ligne horizontale pleine luminosité qui descend, fond noir
 *      -> isole : l'interaction entre UNE ligne très brillante et ses
 *         voisines noires, sans aucun autre contenu autour.
 *   6. Bruit aléatoire, rafraîchi chaque frame, contraste faible (0-80)
 *   7. Bruit aléatoire, rafraîchi chaque frame, contraste fort (0-255)
 *      -> isole : le changement RAPIDE (chaque frame) de contenu à fort
 *         contenu spatial, sans notre formule de couleur "fumée".
 *   8. Fumée complète (simulation + teinte bleutée) pour comparaison finale
 *      -> doit reproduire le défaut déjà observé, confirmant qu'on a bien
 *         isolé le ou les bons ingrédients dans les étapes précédentes.
 */

#include <Arduino.h>
#include <ESP32-HUB75-MatrixPanel-I2S-DMA.h>

#define PANEL_W   64
#define PANEL_H   64
#define PANEL_CHAIN 1

MatrixPanel_I2S_DMA *matrix = nullptr;

void announce(const char* name) {
    Serial.println(name);
    matrix->clearScreen();
}

void holdFor(unsigned long ms, void (*frameFn)(unsigned long elapsedMs)) {
    unsigned long start = millis();
    while (millis() - start < ms) {
        frameFn(millis() - start);
        matrix->flipDMABuffer();
        delay(16);
    }
}

// ─── Étapes 1-4 : damier à contraste réglable ────────────────────────────────
uint8_t checkerContrast = 32;
void frameChecker(unsigned long elapsedMs) {
    for (int x = 0; x < PANEL_W; x++) {
        for (int y = 0; y < PANEL_H; y++) {
            uint8_t v = ((x + y) % 2 == 0) ? (128 - checkerContrast / 2) : (128 + checkerContrast / 2);
            matrix->drawPixel(x, y, matrix->color565(v, v, v));
        }
    }
}

// ─── Étape 5 : ligne brillante qui descend ───────────────────────────────────
void frameSweepLine(unsigned long elapsedMs) {
    matrix->clearScreen();
    int y = (elapsedMs / 60) % PANEL_H;
    matrix->fillRect(0, y, PANEL_W, 1, matrix->color565(255, 255, 255));
}

// ─── Étapes 6-7 : bruit aléatoire, contraste réglable ────────────────────────
uint8_t noiseContrast = 80;
void frameNoise(unsigned long elapsedMs) {
    for (int x = 0; x < PANEL_W; x++) {
        for (int y = 0; y < PANEL_H; y++) {
            uint8_t v = random(noiseContrast);
            matrix->drawPixel(x, y, matrix->color565(v, v, v));
        }
    }
}

// ─── Étape 8 : fumée complète (reprise de smoke_matrix_nowifi.ino) ───────────
static uint8_t densityA[PANEL_W][PANEL_H];
static uint8_t densityB[PANEL_W][PANEL_H];
uint8_t (*densityCur)[PANEL_H] = densityA;
uint8_t (*densityNext)[PANEL_H] = densityB;

#define FLOW_SPEED 0.9f
#define DECAY      0.985f

float noise2(float x, float y) {
    return sinf(x * 0.13f + y * 0.07f) * 0.5f + sinf(x * 0.05f - y * 0.11f + 1.7f) * 0.5f;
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
    for (int cx = 0; cx < COARSE_NX; cx++)
        for (int cy = 0; cy < COARSE_NY; cy++)
            flowAt(cx * COARSE, cy * COARSE, t, coarseFx[cx][cy], coarseFy[cx][cy]);
}
void flowAtFast(int x, int y, float &fx, float &fy) {
    float gx = (float)x / COARSE, gy = (float)y / COARSE;
    int cx0 = (int)gx, cy0 = (int)gy, cx1 = cx0 + 1, cy1 = cy0 + 1;
    float tx = gx - cx0, ty = gy - cy0;
    fx = coarseFx[cx0][cy0] * (1 - tx) * (1 - ty) + coarseFx[cx1][cy0] * tx * (1 - ty)
       + coarseFx[cx0][cy1] * (1 - tx) * ty       + coarseFx[cx1][cy1] * tx * ty;
    fy = coarseFy[cx0][cy0] * (1 - tx) * (1 - ty) + coarseFy[cx1][cy0] * tx * (1 - ty)
       + coarseFy[cx0][cy1] * (1 - tx) * ty       + coarseFy[cx1][cy1] * tx * ty;
}
float sampleDensity(float x, float y) {
    if (x < 0) x = 0; if (y < 0) y = 0;
    if (x > PANEL_W - 1.001f) x = PANEL_W - 1.001f;
    if (y > PANEL_H - 1.001f) y = PANEL_H - 1.001f;
    int x0 = (int)x, y0 = (int)y, x1 = x0 + 1, y1 = y0 + 1;
    float tx = x - x0, ty = y - y0;
    float v00 = densityCur[x0][y0], v10 = densityCur[x1][y0];
    float v01 = densityCur[x0][y1], v11 = densityCur[x1][y1];
    return (v00 * (1 - tx) + v10 * tx) * (1 - ty) + (v01 * (1 - tx) + v11 * tx) * ty;
}
void frameSmoke(unsigned long elapsedMs) {
    float t = millis() / 1000.0f;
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

    for (int x = 0; x < PANEL_W; x++) {
        for (int y = 0; y < PANEL_H; y++) {
            uint8_t d = densityCur[x][y];
            uint8_t b = (uint8_t)min(255, d + 35);
            matrix->drawPixel(x, y, matrix->color565(d, d, b));
        }
    }
}

void setup() {
    Serial.begin(115200);
    delay(200);
    Serial.println("=== Diagnostic progressif demarre ===");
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
}

void loop() {
    /*announce("ETAPE 1/8 : damier statique, contraste 32 (faible)");
    checkerContrast = 32;
    holdFor(4000, frameChecker);

    announce("ETAPE 2/8 : damier statique, contraste 64");
    checkerContrast = 64;
    holdFor(4000, frameChecker);

    announce("ETAPE 3/8 : damier statique, contraste 128");
    checkerContrast = 128;
    holdFor(4000, frameChecker);

    announce("ETAPE 4/8 : damier statique, contraste 255 (noir/blanc pur)");
    checkerContrast = 255;
    holdFor(4000, frameChecker);

    announce("ETAPE 5/8 : ligne brillante qui descend, fond noir");
    holdFor(5000, frameSweepLine);
    */
    announce("ETAPE 6/8 : bruit aleatoire anime, contraste faible (0-80)");
    noiseContrast = 80;
    holdFor(4000, frameNoise);
    /*
    announce("ETAPE 7/8 : bruit aleatoire anime, contraste fort (0-255)");
    noiseContrast = 255;
    holdFor(4000, frameNoise);

    announce("ETAPE 8/8 : fumee complete (simulation + teinte bleutee)");
    holdFor(6000, frameSmoke);
    */
}
