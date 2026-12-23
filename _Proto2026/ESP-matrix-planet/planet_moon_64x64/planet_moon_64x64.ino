/*
 * PLANETE & LUNE — 64x64 LED Matrix
 * Une planète sphérique tourne sur elle-même, éclairée par un "soleil" fixe
 * (ombrage Lambert -> ligne jour/nuit visible qui se déplace avec la rotation).
 * Une lune orbite autour d'elle sur un plan incliné : elle passe derrière la
 * planète (éclipse, invisible) puis devant elle (transit) puis à côté (visible).
 *
 * Boutons (câblage identique à breakout_64x64) :
 *   BTN_LEFT  : ralentit / inverse la rotation de la planète
 *   BTN_RIGHT : accélère la rotation de la planète
 *   BTN_START : pause / reprise de l'animation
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

// ─── Pins boutons (actif LOW, pullup interne) ────────────────────────────────
#define BTN_LEFT  34
#define BTN_RIGHT 35
#define BTN_START 32

MatrixPanel_I2S_DMA *matrix = nullptr;

// ─── Planète ─────────────────────────────────────────────────────────────────
const float PLANET_CX = 32.0f;
const float PLANET_CY = 32.0f;
const float PLANET_R  = 15.0f;

// ─── Lune ────────────────────────────────────────────────────────────────────
const float MOON_R      = 4.0f;
const float ORBIT_R     = 22.0f;   // rayon de l'orbite (en 3D)
const float ORBIT_TILT  = 0.35f;   // inclinaison du plan orbital (rad)

// ─── Éclairage (soleil fixe, direction normalisée) ───────────────────────────
float lightX, lightY, lightZ;

// ─── Étoiles de fond ──────────────────────────────────────────────────────────
#define NUM_STARS 30
uint8_t starX[NUM_STARS], starY[NUM_STARS], starB[NUM_STARS];

// ─── État animation ───────────────────────────────────────────────────────────
float rotation   = 0.0f;   // rotation propre de la planète
float rotSpeed   = 0.025f; // rad/frame
float orbitAngle = 0.0f;   // position de la lune sur son orbite
float orbitSpeed = 0.012f; // rad/frame
bool  paused     = false;

uint16_t C_YELLOW;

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

// ─── Bruit simple (hash entier -> pseudo-aléatoire stable) ────────────────────
uint32_t hash3(int x, int y, int z) {
    uint32_t h = (uint32_t)(x * 928371 + y * 123457 + z * 999119);
    h ^= h >> 13; h *= 0x5bd1e995u; h ^= h >> 15;
    return h;
}

// ─── Étoiles ──────────────────────────────────────────────────────────────────
void initStars() {
    randomSeed(analogRead(0));
    for (int i = 0; i < NUM_STARS; i++) {
        int x, y;
        do {
            x = random(0, PANEL_W);
            y = random(0, PANEL_H);
        } while (hypot(x - PLANET_CX, y - PLANET_CY) < PLANET_R + 2);
        starX[i] = x;
        starY[i] = y;
        starB[i] = random(40, 180);
    }
}

void drawStars() {
    for (int i = 0; i < NUM_STARS; i++) {
        uint8_t b = starB[i];
        matrix->drawPixel(starX[i], starY[i], matrix->color565(b, b, b));
    }
}

// ─── Planète : sphère ombrée + rotation de texture (continents/océans) ───────
void drawPlanet() {
    int R = (int)PLANET_R;
    float c = cosf(-rotation), s = sinf(-rotation);

    for (int y = -R; y <= R; y++) {
        for (int x = -R; x <= R; x++) {
            float d2 = (float)(x * x + y * y);
            if (d2 > PLANET_R * PLANET_R) continue;

            float fz = sqrtf(PLANET_R * PLANET_R - d2); // hémisphère visible
            float nx = x / PLANET_R, ny = y / PLANET_R, nz = fz / PLANET_R;

            // Éclairage Lambert (soleil fixe)
            float ndotl = nx * lightX + ny * lightY + nz * lightZ;
            float lit = ndotl > 0 ? ndotl : 0;

            // Coordonnées "monde" (annule la rotation courante -> texture fixe qui tourne)
            float tx = nx * c - nz * s;
            float tz = nx * s + nz * c;

            // Texture : calottes polaires, continents (hash), océans
            uint8_t rC, gC, bC;
            if (fabsf(ny) > 0.78f) {
                rC = 210; gC = 220; bC = 230; // glace polaire
            } else {
                uint32_t h = hash3((int)floorf(tx * 6.0f), (int)floorf(ny * 6.0f), (int)floorf(tz * 6.0f));
                bool land = (h & 0xFF) < 95;
                if (land) { rC = 70;  gC = 175; bC = 80;  }  // terre
                else      { rC = 40;  gC = 130; bC = 220; }  // océan
            }

            // Ombrage jour/nuit (ambient assez haut pour rester visible en RGB565,
            // sinon le côté nuit s'effondre au noir et le disque paraît "coupé")
            float ambient = 0.4f;
            float shade = ambient + (1.0f - ambient) * lit;
            rC = (uint8_t)(rC * shade);
            gC = (uint8_t)(gC * shade);
            bC = (uint8_t)(bC * shade);

            matrix->drawPixel((int)PLANET_CX + x, (int)PLANET_CY + y, matrix->color565(rC, gC, bC));
        }
    }
}

// ─── Lune : petite sphère grise, ombrée par le même soleil ───────────────────
void drawMoon(float sx, float sy) {
    int R = (int)MOON_R;
    int icx = (int)roundf(sx), icy = (int)roundf(sy);

    for (int y = -R; y <= R; y++) {
        for (int x = -R; x <= R; x++) {
            float d2 = (float)(x * x + y * y);
            if (d2 > MOON_R * MOON_R) continue;

            float fz = sqrtf(MOON_R * MOON_R - d2);
            float nx = x / MOON_R, ny = y / MOON_R, nz = fz / MOON_R;

            float ndotl = nx * lightX + ny * lightY + nz * lightZ;
            float lit = ndotl > 0 ? ndotl : 0;

            float ambient = 0.18f;
            float shade = ambient + (1.0f - ambient) * lit;
            uint8_t g = (uint8_t)(210 * shade);

            int px = icx + x, py = icy + y;
            if (px >= 0 && px < PANEL_W && py >= 0 && py < PANEL_H)
                matrix->drawPixel(px, py, matrix->color565(g, g, g));
        }
    }
}

// ─── Setup ────────────────────────────────────────────────────────────────────
void setup() {
    Serial.begin(115200);

    pinMode(BTN_LEFT,  INPUT_PULLUP);
    pinMode(BTN_RIGHT, INPUT_PULLUP);
    pinMode(BTN_START, INPUT_PULLUP);

    HUB75_I2S_CFG cfg(PANEL_W, PANEL_H, PANEL_CHAIN);
    // Ajustez les pins selon votre câblage si nécessaire :
    // cfg.gpio.r1 = 25; cfg.gpio.g1 = 26; ...
    cfg.gpio.e = 1;                         // requis pour un panneau 64x64 (scan 1/32) — évite 26-32 (flash/PSRAM QSPI sur ce module S3)
    cfg.i2sspeed = HUB75_I2S_CFG::HZ_8M;    // plus stable face aux micro-coupures DMA
    cfg.double_buff = true;                  // pas de déchirement pendant le dessin

    matrix = new MatrixPanel_I2S_DMA(cfg);
    matrix->begin();
    matrix->setBrightness8(80);
    matrix->clearScreen();

    C_YELLOW = matrix->color565(255, 255, 0);

    // Direction du soleil, normalisée
    lightX = 0.55f; lightY = -0.35f; lightZ = 0.75f;
    float len = sqrtf(lightX * lightX + lightY * lightY + lightZ * lightZ);
    lightX /= len; lightY /= len; lightZ /= len;

    initStars();
}

// ─── Loop ─────────────────────────────────────────────────────────────────────
void loop() {
    bool btnL = (digitalRead(BTN_LEFT)  == LOW);
    bool btnR = (digitalRead(BTN_RIGHT) == LOW);

    if (startPressed()) paused = !paused;

    if (btnL) rotSpeed = max(rotSpeed - 0.0006f, -0.08f);
    if (btnR) rotSpeed = min(rotSpeed + 0.0006f,  0.08f);

    if (!paused) {
        rotation   += rotSpeed;
        orbitAngle += orbitSpeed;
        if (orbitAngle > TWO_PI) orbitAngle -= TWO_PI;
    }

    matrix->clearScreen();
    drawStars();
    drawPlanet();

    // Position 3D de la lune sur son orbite inclinée
    float X3 = ORBIT_R * cosf(orbitAngle);
    float Y3 = ORBIT_R * sinf(orbitAngle) * sinf(ORBIT_TILT);
    float Z3 = ORBIT_R * sinf(orbitAngle) * cosf(ORBIT_TILT); // profondeur (+ = devant)

    float sx = PLANET_CX + X3;
    float sy = PLANET_CY + Y3;
    float distFromCenter = sqrtf(X3 * X3 + Y3 * Y3);

    // Éclipse : la lune est derrière la planète -> invisible
    bool hiddenByPlanet = (Z3 < 0) && (distFromCenter < PLANET_R + MOON_R * 0.7f);

    if (!hiddenByPlanet) drawMoon(sx, sy);

    if (paused) {
        matrix->setTextColor(C_YELLOW);
        matrix->setCursor(20, 58);
        matrix->print("PAUSE");
    }

    matrix->flipDMABuffer();   // bascule le buffer caché vers l'écran (requis avec double_buff)
    delay(30); // ~33 fps
}
