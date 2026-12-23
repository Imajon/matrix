/*
 * BAC À SABLE — 64x64 LED Matrix
 * Toute la surface de la matrice sert de bac. Un accéléromètre analogique
 * mesure l'inclinaison réelle du boîtier, et les particules s'écoulent vers
 * le "bas" ressenti — on peut incliner ou retourner l'objet pour les faire
 * couler dans n'importe quelle direction.
 *
 * Le sketch enchaîne plusieurs EFFETS automatiquement (voir le tableau
 * EFFECTS[] ci-dessous), chacun affiché EFFECT_DURATION_MS millisecondes
 * avant de passer au suivant. Chaque effet est un jeu de paramètres :
 *   - mode de direction : libre (accéléromètre complet), figé vers le bas
 *     (pas de rotation), ou restreint à un seul axe (gauche/droite,
 *     haut/bas, ou diagonales uniquement)
 *   - couleur : sable monochrome ou arc-en-ciel
 *   - nombre de particules
 *   - vitesse d'écoulement
 * -> Modifiez/ajoutez des lignes dans EFFECTS[] pour changer ces réglages.
 *
 * BTN_START permet aussi de passer manuellement à l'effet suivant.
 *
 * Câblage :
 *   - Matrice HUB75 64x64 : voir ESP32-HUB75-MatrixPanel-I2S-DMA
 *   - Accéléromètre analogique (ADXL335/GY-61 ou équivalent) :
 *     sortie X -> GPIO34, sortie Y -> GPIO35, VCC -> 3V3, GND -> GND
 *     (GPIO34/35 sont des entrées ADC1, utilisables même avec le Wi-Fi actif)
 *   - BTN_START (optionnel) : une patte sur GND, l'autre sur GPIO33
 *     (INPUT_PULLUP) -> passe à l'effet suivant
 *
 * Librairies requises (Arduino Library Manager) :
 *   - ESP32-HUB75-MatrixPanel-I2S-DMA
 */

#include <Arduino.h>
#include <ESP32-HUB75-MatrixPanel-I2S-DMA.h>
#include <math.h>
#include <algorithm>

// ─── Configuration panneau ───────────────────────────────────────────────────
#define PANEL_W     64
#define PANEL_H     64
#define PANEL_CHAIN 1

// ─── Bouton "effet suivant" (actif LOW, pullup interne) ──────────────────────
// NB : GPIO32 est déjà utilisé par cfg.gpio.e (requis pour un panneau 64x64,
// scan 1/32) -> le bouton est câblé sur GPIO33 pour éviter le conflit.
#define BTN_START 33

MatrixPanel_I2S_DMA *matrix = nullptr;

// ─── Bac (toute la matrice, moins un cadre de 1px) ───────────────────────────
const int X_MIN = 1, X_MAX = PANEL_W - 2;
const int Y_MIN = 1, Y_MAX = PANEL_H - 2;

// ─── Accéléromètre analogique (ADXL335/GY-61 ou équivalent, sortie 0-3.3V) ───
#define ACC_PIN_X 34
#define ACC_PIN_Y 35
#define ACC_OVERSAMPLE 8            // moyenne de N lectures par axe (bruit ADC ESP32)

// Calibration du module : tension de repos (0g) et sensibilité (V par g).
// Valeurs typiques ADXL335 sous 3.3V : ~1.65V au repos, ~0.33V/g. Si le sable
// bouge trop peu/trop violemment, ajustez ACC_SENSITIVITY_V_PER_G ; s'il ne
// s'immobilise jamais à plat, ajustez ACC_ZERO_G_VOLTAGE (mesurez la tension
// de sortie du capteur posé bien à plat, capteur vers le haut).
#define ACC_VREF 3.3f
#define ACC_ADC_MAX 4095.0f
#define ACC_ZERO_G_VOLTAGE 1.65f
#define ACC_SENSITIVITY_V_PER_G 0.33f

// Si le sable tombe dans le mauvais sens (à l'envers ou sur le côté),
// inversez ces signes, ou échangez X/Y dans readGravity() selon la façon
// dont l'accéléromètre est collé sur le boîtier par rapport à l'écran.
#define ACC_SIGN_X (-1.0f)
#define ACC_SIGN_Y (-1.0f)
#define ACC_FILTER 0.15f            // lissage passe-bas (0..1, plus haut = plus réactif)
#define ACC_FLAT_THRESHOLD 0.20f    // g ; sous ce seuil, boîtier ~à plat -> garde le dernier sens
#define ACC_AXIS_DEADZONE 0.15f     // g ; zone morte utilisée par les effets à axe restreint

float filtAX = 0.0f, filtAY = 1.0f;
float lastDirX = 0.0f, lastDirY = 1.0f; // par défaut : le sable tombe vers le bas de l'écran

// ─── Grains ───────────────────────────────────────────────────────────────────
#define MAX_GRAINS 1800
int16_t sandX[MAX_GRAINS];
int16_t sandY[MAX_GRAINS];
uint8_t sandShade[MAX_GRAINS];
int     numGrains = 0;
int     sandOrder[MAX_GRAINS];

bool occ[PANEL_H][PANEL_W];

uint32_t frameCount = 0;

// ─── 8 directions (boussole), utilisées pour faire avancer les particules ────
// idx: 0=E 1=SE 2=S 3=SW 4=W 5=NW 6=N 7=NE (angles de 0° à 315°, pas de 45°)
const int8_t DIRX[8] = { 1, 1, 0, -1, -1, -1,  0,  1 };
const int8_t DIRY[8] = { 0, 1, 1,  1,  0, -1, -1, -1 };

uint16_t C_FRAME;

// ─── Effets : chaque ligne = un jeu de paramètres modifiable ─────────────────
enum DirMode {
    DIR_FREE,        // suit l'accéléromètre dans toutes les directions
    DIR_FIXED_DOWN,  // pas de rotation : tombe toujours vers le bas de l'écran
    DIR_HORIZONTAL,  // un seul axe : gauche/droite uniquement
    DIR_VERTICAL,    // un seul axe : haut/bas uniquement
    DIR_DIAGONAL,    // un seul axe : diagonales uniquement (biais)
};

struct EffectConfig {
    const char *name;
    DirMode     mode;
    bool        colorful;       // false = sable ambré, true = arc-en-ciel
    int         particleCount;  // nombre de particules
    float       speed;          // pas de simulation par frame (1.0 = référence)
};

EffectConfig EFFECTS[] = {
    { "Sable libre",     DIR_FREE,       false, 700, 1.0f },
    { "Arc-en-ciel",     DIR_FREE,       true,  700, 1.0f },
    { "Chute classique", DIR_FIXED_DOWN, false, 900, 1.3f },
    { "Gauche / Droite", DIR_HORIZONTAL, true,  500, 1.5f },
    { "Haut / Bas",      DIR_VERTICAL,   true,  500, 1.5f },
    { "Diagonales",      DIR_DIAGONAL,   true,  500, 1.3f },
};
const int NUM_EFFECTS = sizeof(EFFECTS) / sizeof(EFFECTS[0]);
#define EFFECT_DURATION_MS 10000UL

int           currentEffect    = 0;
unsigned long effectStartTime  = 0;
float         stepAccumulator  = 0.0f;

// ─── Debounce bouton START ────────────────────────────────────────────────────
unsigned long lastStart = 0;
#define DEBOUNCE_MS 200

bool startPressed() {
    if (digitalRead(BTN_START) == LOW && millis() - lastStart > DEBOUNCE_MS) {
        lastStart = millis();
        return true;
    }
    return false;
}

bool insideContainer(int x, int y) {
    return x >= X_MIN && x <= X_MAX && y >= Y_MIN && y <= Y_MAX;
}

// ─── (Ré)initialisation : particules remises au fond, sur toute la largeur ───
void resetParticles(int count) {
    numGrains = 0;
    memset(occ, 0, sizeof(occ));

    long capacity = (long)(X_MAX - X_MIN + 1) * (long)(Y_MAX - Y_MIN + 1);
    long target = count;
    if (target > capacity)    target = capacity;
    if (target > MAX_GRAINS)  target = MAX_GRAINS;

    for (int y = Y_MAX; y >= Y_MIN && numGrains < target; y--) {
        for (int x = X_MIN; x <= X_MAX && numGrains < target; x++) {
            sandX[numGrains] = x;
            sandY[numGrains] = y;
            sandShade[numGrains] = 70 + random(0, 30);
            occ[y][x] = true;
            numGrains++;
        }
    }
}

void startEffect(int idx) {
    currentEffect   = ((idx % NUM_EFFECTS) + NUM_EFFECTS) % NUM_EFFECTS;
    effectStartTime = millis();
    stepAccumulator = 0.0f;
    resetParticles(EFFECTS[currentEffect].particleCount);
    Serial.print("Effet : ");
    Serial.println(EFFECTS[currentEffect].name);
}

void nextEffect() { startEffect(currentEffect + 1); }

// ─── Lecture accéléromètre analogique (en g) ─────────────────────────────────
float readAxisG(int pin) {
    long sum = 0;
    for (int i = 0; i < ACC_OVERSAMPLE; i++) sum += analogRead(pin);
    float voltage = (sum / (float)ACC_OVERSAMPLE) * (ACC_VREF / ACC_ADC_MAX);
    return (voltage - ACC_ZERO_G_VOLTAGE) / ACC_SENSITIVITY_V_PER_G;
}

// ─── Lecture accéléromètre -> direction de "bas" (normalisée) ────────────────
void readGravity(float &outGX, float &outGY) {
    float ax = ACC_SIGN_X * readAxisG(ACC_PIN_X);
    float ay = ACC_SIGN_Y * readAxisG(ACC_PIN_Y);

    filtAX = filtAX * (1.0f - ACC_FILTER) + ax * ACC_FILTER;
    filtAY = filtAY * (1.0f - ACC_FILTER) + ay * ACC_FILTER;

    float mag = sqrtf(filtAX * filtAX + filtAY * filtAY);
    if (mag < ACC_FLAT_THRESHOLD) {
        outGX = lastDirX;
        outGY = lastDirY;
        return;
    }
    outGX = filtAX / mag;
    outGY = filtAY / mag;
    lastDirX = outGX;
    lastDirY = outGY;
}

// ─── Applique le mode de direction de l'effet courant au vecteur mesuré ──────
void constrainDirection(DirMode mode, float gvx, float gvy, float &outx, float &outy) {
    static int signH = 1, signV = 1, signDX = 1, signDY = 1;

    switch (mode) {
        case DIR_FIXED_DOWN:
            outx = 0.0f; outy = 1.0f;
            break;

        case DIR_HORIZONTAL:
            if (fabsf(gvx) > ACC_AXIS_DEADZONE) signH = (gvx >= 0) ? 1 : -1;
            outx = (float)signH; outy = 0.0f;
            break;

        case DIR_VERTICAL:
            if (fabsf(gvy) > ACC_AXIS_DEADZONE) signV = (gvy >= 0) ? 1 : -1;
            outx = 0.0f; outy = (float)signV;
            break;

        case DIR_DIAGONAL:
            if (fabsf(gvx) > ACC_AXIS_DEADZONE) signDX = (gvx >= 0) ? 1 : -1;
            if (fabsf(gvy) > ACC_AXIS_DEADZONE) signDY = (gvy >= 0) ? 1 : -1;
            outx = (float)signDX; outy = (float)signDY;
            break;

        case DIR_FREE:
        default:
            outx = gvx; outy = gvy;
            break;
    }
}

// ─── Simulation : chaque particule avance d'une case vers la direction fixée ─
void updateParticles(float gvx, float gvy) {
    float angle = atan2f(gvy, gvx);
    int primaryIdx = ((int)lroundf(angle / (PI / 4.0f)) + 8) % 8;
    int altAIdx = (primaryIdx + 1) % 8;
    int altBIdx = (primaryIdx + 7) % 8;

    frameCount++;

    // Traite d'abord les particules les plus avancées dans le sens visé,
    // pour qu'elles libèrent la place avant celles qui les suivent.
    for (int i = 0; i < numGrains; i++) sandOrder[i] = i;
    std::sort(sandOrder, sandOrder + numGrains, [&](int a, int b) {
        float da = sandX[a] * gvx + sandY[a] * gvy;
        float db = sandX[b] * gvx + sandY[b] * gvy;
        return da > db;
    });

    for (int k = 0; k < numGrains; k++) {
        int i = sandOrder[k];
        int x = sandX[i], y = sandY[i];

        bool flip = ((x + y + (int)frameCount) & 1);
        int idxs[3] = { primaryIdx, flip ? altAIdx : altBIdx, flip ? altBIdx : altAIdx };

        for (int d = 0; d < 3; d++) {
            int nx = x + DIRX[idxs[d]];
            int ny = y + DIRY[idxs[d]];
            if (insideContainer(nx, ny) && !occ[ny][nx]) {
                occ[y][x]   = false;
                occ[ny][nx] = true;
                sandX[i] = nx;
                sandY[i] = ny;
                break;
            }
        }
    }
}

// ─── Rendu ────────────────────────────────────────────────────────────────────
void drawFrame() {
    matrix->drawFastHLine(0, 0, PANEL_W, C_FRAME);
    matrix->drawFastHLine(0, PANEL_H - 1, PANEL_W, C_FRAME);
    matrix->drawFastVLine(0, 0, PANEL_H, C_FRAME);
    matrix->drawFastVLine(PANEL_W - 1, 0, PANEL_H, C_FRAME);
}

uint16_t hsvColor(float h, float s, float v) {
    h = fmodf(h, 360.0f);
    if (h < 0) h += 360.0f;
    float c = v * s;
    float x = c * (1.0f - fabsf(fmodf(h / 60.0f, 2.0f) - 1.0f));
    float m = v - c;
    float r, g, b;
    if      (h < 60)  { r = c; g = x; b = 0; }
    else if (h < 120) { r = x; g = c; b = 0; }
    else if (h < 180) { r = 0; g = c; b = x; }
    else if (h < 240) { r = 0; g = x; b = c; }
    else if (h < 300) { r = x; g = 0; b = c; }
    else              { r = c; g = 0; b = x; }
    return matrix->color565((uint8_t)((r + m) * 255), (uint8_t)((g + m) * 255), (uint8_t)((b + m) * 255));
}

void drawParticles(bool colorful) {
    for (int i = 0; i < numGrains; i++) {
        uint8_t s = sandShade[i];
        uint16_t color;
        if (colorful) {
            float hue = fmodf(sandX[i] * 4.0f + sandY[i] * 2.0f + frameCount * 1.5f, 360.0f);
            color = hsvColor(hue, 0.85f, s / 100.0f);
        } else {
            uint8_t r = (230 * s) / 100;
            uint8_t g = (170 * s) / 100;
            uint8_t b = (70  * s) / 100;
            color = matrix->color565(r, g, b);
        }
        matrix->drawPixel(sandX[i], sandY[i], color);
    }
}

// ─── Setup ────────────────────────────────────────────────────────────────────
void setup() {
    Serial.begin(115200);

    pinMode(BTN_START, INPUT_PULLUP);

    analogReadResolution(12);          // 0..4095
    analogSetAttenuation(ADC_11db);    // plage de lecture ~0..3.3V

    HUB75_I2S_CFG cfg(PANEL_W, PANEL_H, PANEL_CHAIN);
    // Ajustez les pins selon votre câblage si nécessaire :
    // cfg.gpio.r1 = 25; cfg.gpio.g1 = 26; ...
    cfg.gpio.e = 32;                        // requis pour un panneau 64x64 (scan 1/32)
    cfg.i2sspeed = HUB75_I2S_CFG::HZ_10M;   // taux de rafraîchissement plus élevé (baissez si ghosting/instabilité)
    cfg.double_buff = true;                 // évite le scintillement : on dessine sur un buffer caché

    matrix = new MatrixPanel_I2S_DMA(cfg);
    matrix->begin();
    matrix->setBrightness8(80);
    matrix->clearScreen();

    C_FRAME = matrix->color565(120, 80, 40);

    randomSeed(esp_random());
    startEffect(0);
}

// ─── Loop ─────────────────────────────────────────────────────────────────────
void loop() {
    if (startPressed()) nextEffect();
    if (millis() - effectStartTime >= EFFECT_DURATION_MS) nextEffect();

    EffectConfig &cur = EFFECTS[currentEffect];

    float gvx, gvy;
    readGravity(gvx, gvy);

    float dirx, diry;
    constrainDirection(cur.mode, gvx, gvy, dirx, diry);

    // La vitesse peut valoir moins de 1 (ralenti) ou plus de 1 (plusieurs
    // pas de simulation par frame, pour un écoulement plus rapide).
    stepAccumulator += cur.speed;
    while (stepAccumulator >= 1.0f) {
        updateParticles(dirx, diry);
        stepAccumulator -= 1.0f;
    }

    matrix->clearScreen();
    drawFrame();
    drawParticles(cur.colorful);
    matrix->flipDMABuffer();   // bascule le buffer caché vers l'écran (requis avec double_buff)

    delay(30); // ~33 fps
}
