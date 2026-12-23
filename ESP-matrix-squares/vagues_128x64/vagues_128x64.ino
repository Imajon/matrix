/*
 * VAGUES — 2 x matrice 64x64 chaînées (128x64) sur un seul ESP32-S3
 * Même moteur / même esprit que squares_64x64.ino, mais dédié au test de la
 * chaîne de deux panneaux : tout se déplace de GAUCHE à DROITE pour vérifier
 * d'un coup d'œil la continuité entre le panneau 1 et le panneau 2.
 *
 * Carte : ESP32-S3 + adaptateur Seengreat RGB Matrix Adapter Board (E).
 * Le brochage est celui de escape_esp32s3.ino — PAS les pins par défaut de
 * la librairie (celles de squares_64x64.ino, prévues pour un ESP32 classique,
 * ne donnent rien sur ce montage).
 *
 * Câblage : sortie (OUT) du panneau 1 -> entrée (IN) du panneau 2.
 *           Le panneau relié à l'ESP est celui de GAUCHE (x = 0..63),
 *           le second occupe x = 64..127. Si l'image est inversée,
 *           permutez simplement les deux nappes.
 *
 * Séquence au démarrage (DIAGNOSTIC = true) :
 *   1. panneau gauche  ROUGE plein
 *   2. panneau droit   VERT plein
 *   3. cadre blanc sur les 128x64 + trait bleu sur la jointure (x = 63/64)
 *   -> si une étape manque ou clignote, le problème est matériel (E, OE, alim).
 *
 * Effet affiché : MATRIX seul (AUTO_CYCLE false, START_EFFECT 3) — pluie à
 * l'échelle du pixel remontant du BAS vers le HAUT, une traînée dégradée par
 * colonne. Les effets de vagues restent dans le code et reviennent en passant
 * AUTO_CYCLE à true :
 *   0. ONDES     — sinusoïdes qui défilent vers la droite
 *   1. BARRES    — colonnes pleines pulsant de gauche à droite (test d'uniformité)
 *   2. BALAYAGE  — barre unique traversant les 128 px avec traînée
 *   3. MATRIX    — pluie pixel, sens réglable par RAIN_UP
 *
 * Librairie : ESP32-HUB75-MatrixPanel-I2S-DMA
 */

#include <Arduino.h>
#include <ESP32-HUB75-MatrixPanel-I2S-DMA.h>
#include <math.h>
#include <string.h>

// ═══════════════════════════════════════════════════════════════════════════
//  PARAMÈTRES MODIFIABLES
// ═══════════════════════════════════════════════════════════════════════════
int   WAVE_COUNT   = 3;      // nombre de sinusoïdes superposées (effet ONDES)
float AMPLITUDE    = 18.0f;  // amplitude verticale des ondes (px)
float WAVELENGTH   = 64.0f;  // longueur d'onde (px) — 64 = une onde par panneau
float WAVE_SPEED   = 2.2f;   // vitesse de défilement (rad/s)
float GLOW         = 1.8f;   // épaisseur du halo autour du trait (px)
float SWEEP_SPEED  = 40.0f;  // vitesse de la barre de balayage (px/s)
int   SWEEP_TAIL   = 22;     // longueur de la traînée du balayage (px)
bool  USE_COLOR    = true;   // true = arc-en-ciel réparti sur les 128 px
uint8_t SATURATION = 255;    // saturation des couleurs (0..255)
uint8_t GLOBAL_BRIGHTNESS = 150;  // 2 panneaux = 2x le courant : rester modeste

// Effet MATRIX — pluie à l'échelle du pixel (1 goutte = 1 px, 1 colonne = 1 px)
int   RAIN_TRAIL_MIN  = 8;    // longueur mini d'une traînée (px)
int   RAIN_TRAIL_MAX  = 26;   // longueur maxi d'une traînée (px)
float RAIN_SPEED_MIN  = 0.15f;// vitesse mini de chute (px/frame)
float RAIN_SPEED_MAX  = 0.75f;// vitesse maxi de chute (px/frame)
int   RAIN_DENSITY    = 70;   // % de colonnes actives simultanément (0..100)
int   RAIN_HUE_SPAN   = 60;   // amplitude du dégradé le long de la traînée (0..128)
int   RAIN_LEVEL_MIN  = 70;   // intensité mini d'une traînée (0..255)
int   RAIN_LEVEL_MAX  = 255;  // intensité maxi — tirée au sort par goutte
int   RAIN_HUE_MODE   = 0;    // 0 = une teinte par colonne (traînée)
                              // 1 = teinte donnée par la ligne horizontale (y)
bool  RAIN_WHITE_HEAD = true; // tête de goutte quasi blanche (look Matrix)
bool  RAIN_UP         = true; // true = les gouttes MONTENT (bas -> haut)
                              // false = pluie classique qui descend

#define EFFECT_DURATION_MS 12000  // durée de chaque effet avant permutation (ms)
#define AUTO_CYCLE         false  // false = reste sur START_EFFECT
#define START_EFFECT       3      // 0 ONDES | 1 BARRES | 2 BALAYAGE | 3 MATRIX
                                  // Pour revoir les vagues : AUTO_CYCLE true.
#define DIAGNOSTIC         true   // séquence de test des 2 panneaux au boot
#define DIAG_STEP_MS       1500   // durée de chaque étape du diagnostic

#define SEENGREAT_VERSION  2      // révision de l'adaptateur : mettre 1 ou 2
                                  // Écran noir / couleurs fausses / image décalée :
                                  // inverser cette valeur AVANT de chercher ailleurs.
// ═══════════════════════════════════════════════════════════════════════════

// ─── Configuration panneaux ──────────────────────────────────────────────────
#define PANEL_RES_X 64            // largeur d'UN panneau
#define PANEL_RES_Y 64            // hauteur d'UN panneau
#define PANEL_CHAIN 2             // nombre de panneaux en série

#define PANEL_W (PANEL_RES_X * PANEL_CHAIN)   // 128 px de large au total
#define PANEL_H PANEL_RES_Y                   // 64 px de haut

MatrixPanel_I2S_DMA *matrix = nullptr;

const float CY = (PANEL_H - 1) / 2.0f;

// ─── Framebuffer (fusion par maximum, puis envoi en une passe) ───────────────
uint8_t fb[PANEL_H * PANEL_W * 3];
inline void fbClear() { memset(fb, 0, sizeof(fb)); }

// ─── Effets ──────────────────────────────────────────────────────────────────
enum Effect { EFF_ONDES, EFF_BARRES, EFF_BALAYAGE, EFF_MATRIX, EFF_COUNT };
int  currentEffect = START_EFFECT;
unsigned long effectSince = 0;

// Goutte de l'effet MATRIX (voir renderMatrix plus bas).
// Les fonctions de l'effet prennent un INDICE de colonne, jamais un Drop& :
// l'IDE Arduino insère ses prototypes auto-générés juste après les #include,
// donc avant cette structure — un type maison dans une signature casse la
// compilation ("'Drop' was not declared in this scope").
struct Drop {
    float   head;    // position verticale de la tête (px, peut être négative)
    float   speed;   // vitesse de chute (px/frame)
    int     trail;   // longueur de la traînée (px)
    uint8_t hue;     // teinte de la tête
    int     span;    // dérive de teinte le long de la traînée (signée)
    uint8_t level;   // intensité propre à la traînée (RAIN_LEVEL_MIN..MAX)
    bool    active;  // false = colonne au repos (respiration de la densité)
};
Drop rain[PANEL_W];

// ─── Utilitaires ─────────────────────────────────────────────────────────────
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

// Dépose une couleur RGB dans le framebuffer (fusion par maximum).
inline void putRGB(int x, int y, uint8_t r, uint8_t g, uint8_t b) {
    if (x < 0 || x >= PANEL_W || y < 0 || y >= PANEL_H) return;
    int i = (y * PANEL_W + x) * 3;
    if (r > fb[i])     fb[i]     = r;
    if (g > fb[i + 1]) fb[i + 1] = g;
    if (b > fb[i + 2]) fb[i + 2] = b;
}

// Dépose un point teinté avec une saturation explicite, atténué par f (0..1).
inline void plotSat(int x, int y, uint8_t hue, uint8_t sat, float f) {
    if (f <= 0.0f) return;
    if (f > 1.0f) f = 1.0f;
    uint8_t v = (uint8_t)(255.0f * f);
    uint8_t r, g, b;
    if (USE_COLOR) hsv2rgb(hue, sat, v, r, g, b);
    else           r = g = b = v;
    putRGB(x, y, r, g, b);
}

// Dépose un point teinté, atténué par f (0..1).
inline void plot(int x, int y, uint8_t hue, float f) {
    plotSat(x, y, hue, SATURATION, f);
}

float frand(float lo, float hi) {
    return lo + (hi - lo) * (random(0, 10000) / 10000.0f);
}

// Teinte associée à une colonne : l'arc-en-ciel se déroule sur les 128 px,
// il traverse donc les deux panneaux — coupure visible = mauvais chaînage.
inline uint8_t hueAt(int x, float t, float offset) {
    return (uint8_t)(((int)(x * 255.0f / PANEL_W + t * 20.0f + offset)) & 0xFF);
}

// Envoie le framebuffer sur les panneaux.
void fbPush() {
    int i = 0;
    for (int y = 0; y < PANEL_H; y++)
        for (int x = 0; x < PANEL_W; x++, i += 3)
            matrix->drawPixelRGB888(x, y, fb[i], fb[i + 1], fb[i + 2]);
}

// ─── Effet 0 : ONDES ─────────────────────────────────────────────────────────
// Sinusoïdes traversant les 128 px, phase décroissante en x = défilement vers
// la droite.
void renderOndes(float t) {
    for (int w = 0; w < WAVE_COUNT; w++) {
        float phaseW = w * (2.0f * PI / (WAVE_COUNT * 2.0f));
        for (int x = 0; x < PANEL_W; x++) {
            float ph = (float)x / WAVELENGTH * 2.0f * PI - t * WAVE_SPEED + phaseW;
            float yf = CY + AMPLITUDE * sinf(ph);
            uint8_t hue = hueAt(x, t, w * 40.0f);
            int y0 = (int)floorf(yf - GLOW), y1 = (int)ceilf(yf + GLOW);
            for (int y = y0; y <= y1; y++) {
                float f = 1.0f - fabsf(y - yf) / (GLOW + 1.0f);
                plot(x, y, hue, f * f);      // fondu quadratique = halo doux
            }
        }
    }
}

// ─── Effet 1 : BARRES ────────────────────────────────────────────────────────
// Colonnes pleines dont l'intensité suit une onde qui glisse vers la droite.
// Utile pour repérer une ligne morte ou une différence de luminosité entre
// les deux panneaux.
void renderBarres(float t) {
    for (int x = 0; x < PANEL_W; x++) {
        float f = 0.5f + 0.5f * sinf((float)x / WAVELENGTH * 2.0f * PI - t * WAVE_SPEED);
        f = f * f * f;                        // crêtes marquées, creux noirs
        uint8_t hue = hueAt(x, t, 0.0f);
        for (int y = 0; y < PANEL_H; y++) plot(x, y, hue, f);
    }
}

// ─── Effet 2 : BALAYAGE ──────────────────────────────────────────────────────
// Une seule barre parcourt les 128 px en boucle, traînée derrière elle.
// C'est le test le plus lisible : le passage doit être continu d'un panneau
// à l'autre, sans saut ni pause.
void renderBalayage(float t) {
    float xh = fmodf(t * SWEEP_SPEED, (float)PANEL_W);
    for (int k = 0; k < SWEEP_TAIL; k++) {
        int xi = ((int)lroundf(xh) - k) % PANEL_W;
        if (xi < 0) xi += PANEL_W;
        float f = 1.0f - (float)k / SWEEP_TAIL;
        uint8_t hue = (uint8_t)(((int)(t * 30.0f)) & 0xFF);
        for (int y = 0; y < PANEL_H; y++) plot(xi, y, hue, f * f);
    }
}

// ─── Effet 3 : MATRIX ────────────────────────────────────────────────────────
// Pluie à l'échelle du pixel : une colonne du panneau = une colonne de pluie
// (128 gouttes possibles), une goutte = un pixel. Chaque traînée porte son
// propre dégradé de teinte, de la tête vers la queue.
// (struct Drop et le tableau rain[] sont déclarés en haut du fichier.)

// (Re)lance la goutte de la colonne i. spread = true pour étaler les départs
// au démarrage.
void newDrop(int i, bool spread) {
    Drop &d  = rain[i];
    d.head   = spread ? -frand(0, PANEL_H) : -frand(0, 12);
    d.speed  = frand(RAIN_SPEED_MIN, RAIN_SPEED_MAX);
    d.trail  = RAIN_TRAIL_MIN + (int)random(0, max(1, RAIN_TRAIL_MAX - RAIN_TRAIL_MIN + 1));
    d.hue    = (uint8_t)random(0, 256);
    d.span   = (random(0, 2) ? +1 : -1) * (int)random(0, RAIN_HUE_SPAN + 1);
    d.level  = (uint8_t)random(RAIN_LEVEL_MIN, RAIN_LEVEL_MAX + 1);
    d.active = (random(0, 100) < RAIN_DENSITY);
}

void rainInit() {
    for (int x = 0; x < PANEL_W; x++) newDrop(x, true);
}

// Teinte d'un pixel de la traînée de la colonne i.
// t = 0 à la tête, 1 en bout de queue.
uint8_t rainHue(int i, int y, float t) {
    if (RAIN_HUE_MODE == 1) {
        // Le dégradé est porté par la ligne horizontale : tous les pixels d'une
        // même ligne partagent la même teinte, quelle que soit leur colonne.
        return (uint8_t)((int)(y * 255.0f / PANEL_H) & 0xFF);
    }
    return (uint8_t)((rain[i].hue + (int)(rain[i].span * t)) & 0xFF);
}

void renderMatrix() {
    for (int x = 0; x < PANEL_W; x++) {
        Drop &d = rain[x];

        if (!d.active) {                       // colonne au repos : redémarre parfois
            if (random(0, 1000) < 6) newDrop(x, false);
            continue;
        }

        d.head += d.speed;

        for (int k = 0; k < d.trail; k++) {
            // d.head progresse toujours vers le bord opposé au départ ;
            // RAIN_UP ne fait que retourner la colonne (départ par le bas).
            int p = (int)d.head - k;
            if (p < 0) continue;               // tête pas encore entrée dans le panneau
            if (p >= PANEL_H) continue;
            int y = RAIN_UP ? (PANEL_H - 1 - p) : p;

            float t = (float)k / d.trail;      // 0 = tête, 1 = queue
            float f = 1.0f - t;
            f = f * f;                          // extinction progressive vers la queue
            float lvl = d.level / 255.0f;       // intensité propre à cette traînée

            if (k == 0 && RAIN_WHITE_HEAD)
                plotSat(x, y, rainHue(x, y, 0.0f), 70, lvl);   // tête presque blanche
            else
                plotSat(x, y, rainHue(x, y, t), SATURATION, f * lvl);
        }

        // Traînée entièrement sortie du panneau : nouvelle goutte.
        if (d.head - d.trail > PANEL_H) newDrop(x, false);
    }
}

// ─── Diagnostic des deux panneaux ────────────────────────────────────────────
void fillRect(int x0, int y0, int w, int h, uint8_t r, uint8_t g, uint8_t b) {
    for (int y = y0; y < y0 + h; y++)
        for (int x = x0; x < x0 + w; x++) putRGB(x, y, r, g, b);
}

void runDiagnostic() {
    // 1. Panneau gauche (celui câblé à l'ESP) en rouge.
    fbClear();
    fillRect(0, 0, PANEL_RES_X, PANEL_H, 160, 0, 0);
    fbPush(); matrix->flipDMABuffer();
    Serial.println("[DIAG] Panneau 1 (gauche, x 0-63) : ROUGE");
    delay(DIAG_STEP_MS);

    // 2. Panneau droit en vert.
    fbClear();
    fillRect(PANEL_RES_X, 0, PANEL_RES_X, PANEL_H, 0, 160, 0);
    fbPush(); matrix->flipDMABuffer();
    Serial.println("[DIAG] Panneau 2 (droite, x 64-127) : VERT");
    delay(DIAG_STEP_MS);

    // 3. Cadre sur l'ensemble + jointure marquée : vérifie la géométrie.
    fbClear();
    for (int x = 0; x < PANEL_W; x++) { putRGB(x, 0, 180, 180, 180); putRGB(x, PANEL_H - 1, 180, 180, 180); }
    for (int y = 0; y < PANEL_H; y++) { putRGB(0, y, 180, 180, 180); putRGB(PANEL_W - 1, y, 180, 180, 180); }
    for (int y = 0; y < PANEL_H; y++) { putRGB(PANEL_RES_X - 1, y, 0, 0, 200); putRGB(PANEL_RES_X, y, 0, 0, 200); }
    fbPush(); matrix->flipDMABuffer();
    Serial.println("[DIAG] Cadre 128x64 + jointure bleue au centre");
    delay(DIAG_STEP_MS);
}

// ─── Setup ───────────────────────────────────────────────────────────────────
void setup() {
    Serial.begin(115200);
    delay(200);
    // Sortie serie en ASCII pur : les accents passent mal selon le moniteur.
    Serial.printf("VAGUES - %d panneaux chaines, canvas %dx%d\n", PANEL_CHAIN, PANEL_W, PANEL_H);

    HUB75_I2S_CFG cfg(PANEL_RES_X, PANEL_RES_Y, PANEL_CHAIN);

    // ESP32-S3 + Seengreat RGB Matrix Adapter Board (E)
    // Brochage identique à escape_esp32s3.ino — voir ESP-nfc-pn532/README.md
#if SEENGREAT_VERSION == 2
    cfg.gpio.r1 = 18; cfg.gpio.g1 = 8;  cfg.gpio.b1 = 17;
    cfg.gpio.r2 = 16; cfg.gpio.g2 = 1;  cfg.gpio.b2 = 15;
    cfg.gpio.a  = 7;  cfg.gpio.b  = 48; cfg.gpio.c  = 6;
    cfg.gpio.d  = 47; cfg.gpio.e  = 2;
    cfg.gpio.clk = 5; cfg.gpio.lat = 21; cfg.gpio.oe = 4;
#else
    cfg.gpio.r1 = 37; cfg.gpio.g1 = 6;  cfg.gpio.b1 = 36;
    cfg.gpio.r2 = 35; cfg.gpio.g2 = 5;  cfg.gpio.b2 = 0;
    cfg.gpio.a  = 45; cfg.gpio.b  = 1;  cfg.gpio.c  = 48;
    cfg.gpio.d  = 2;  cfg.gpio.e  = 4;
    cfg.gpio.clk = 47; cfg.gpio.lat = 38; cfg.gpio.oe = 21;
#endif

    cfg.i2sspeed    = HUB75_I2S_CFG::HZ_8M;   // 2 panneaux = 2x les données : rester à 8 MHz
    cfg.double_buff = true;                    // pas de déchirement pendant le dessin
    // Si le second panneau affiche du bruit ou des colonnes décalées, essayez :
    // cfg.clkphase = false;

    matrix = new MatrixPanel_I2S_DMA(cfg);
    matrix->begin();
    matrix->setBrightness8(GLOBAL_BRIGHTNESS);
    matrix->clearScreen();

    if (DIAGNOSTIC) runDiagnostic();

    randomSeed(esp_random());
    rainInit();

    currentEffect = START_EFFECT;
    effectSince = millis();
}

// ─── Loop ────────────────────────────────────────────────────────────────────
void loop() {
    // Permutation automatique toutes les EFFECT_DURATION_MS.
    if (AUTO_CYCLE && millis() - effectSince >= EFFECT_DURATION_MS) {
        currentEffect = (currentEffect + 1) % EFF_COUNT;
        if (currentEffect == EFF_MATRIX) rainInit();   // départs étalés à chaque passage
        effectSince = millis();
    }

    float t = millis() / 1000.0f;   // temps en secondes (base de tous les effets)

    fbClear();
    switch (currentEffect) {
        case EFF_ONDES:    renderOndes(t);    break;
        case EFF_BARRES:   renderBarres(t);   break;
        case EFF_BALAYAGE: renderBalayage(t); break;
        default:           renderMatrix();    break;
    }
    fbPush();
    matrix->flipDMABuffer();   // requis avec double_buff
    delay(16);                  // ~60 fps
}
