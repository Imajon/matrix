/*
 * JEUX — 64x64 LED Matrix (ESP32 / HUB75)
 * Huit animations « bases de jeu » qui tournent en démonstration autonome :
 *   0. PONG 360      — arène circulaire, 1-4 raquettes en arc -> 1 potentiomètre/encodeur par raquette
 *   1. SERPENT       — serpent autonome (grille 16x16)        -> joystick
 *   2. LABYRINTHE    — génération + résolution animée         -> gyroscope (labyrinthe à incliner)
 *   3. FLAPPY        — oiseau à gravité, tuyaux à franchir    -> 1 bouton / capteur de distance
 *   4. NUÉE          — boids fuyant un prédateur errant       -> LiDAR (la main = prédateur)
 *   5. CIBLE         — anneau à stopper dans la zone verte    -> bouton réflexe
 *   6. ÉCHO          — capturer les proies à proximité ; l'écran s'efface à chaque
 *                      capture et le jeu devient SONORE       -> gâchette + buzzer (BUZZER_PIN)
 *   7. APPRENTISSAGE — agent en Q-learning qui apprend en direct (thème IA)
 *                      -> les capteurs placeront les pièges, l'agent se réadaptera
 *   8. EMPILEUR      — brique glissante à poser pile au-dessus de la précédente ;
 *                      le surplus est tranché et tombe                -> 1 bouton (précision)
 *
 * Chaque jeu expose une fonction d'entrée (bloc « ENTRÉES CAPTEURS ») à appeler
 * depuis loop() quand le contrôleur sera câblé ; le pilote automatique du jeu
 * se coupe dès le premier appel. En attendant, tout tourne en démonstration.
 *
 * Le même moteur est reproduit dans le simulateur HTML (simulator.html,
 * effets 18 à 25 + « Empileur ») pour tester les réglages avant de flasher.
 * Librairie : ESP32-HUB75-MatrixPanel-I2S-DMA
 */

#include <Arduino.h>
#include <ESP32-HUB75-MatrixPanel-I2S-DMA.h>
#include <math.h>
#include <string.h>

// ═══════════════════════════════════════════════════════════════════════════
//  PARAMÈTRES MODIFIABLES
// ═══════════════════════════════════════════════════════════════════════════
float   BASE_SPEED    = 1.0f;    // vitesse générale des jeux (1.0 = normal)
int     NUM_PARTICLES = 20;      // taille de la nuée (jeu NUÉE, 4..40)
bool    USE_COLOR     = true;    // nuée arc-en-ciel (false = blanche)
uint8_t SATURATION    = 255;
uint8_t HEAD_LEVEL    = 255;     // niveau lumineux des éléments (0..255)
uint8_t GLOBAL_BRIGHTNESS = 90;  // luminosité globale du panneau (0..255)
#define BUZZER_PIN -1            // pin du buzzer passif pour l'effet ÉCHO (-1 = silencieux)

#define EFFECT_DURATION_MS 20000 // durée de chaque jeu avant permutation (ms)
#define PAUSE_MS           800   // fondu au noir entre deux jeux (ms)
#define AUTO_CYCLE         true  // false = reste sur START_EFFECT
#define START_EFFECT       0
// ═══════════════════════════════════════════════════════════════════════════

#define PANEL_W     64
#define PANEL_H     64
#define PANEL_CHAIN 1
MatrixPanel_I2S_DMA *matrix = nullptr;

const float CXf = (PANEL_W - 1) / 2.0f, CYf = (PANEL_H - 1) / 2.0f;

enum { EFF_PONG, EFF_SNAKE, EFF_LABY, EFF_FLAPPY, EFF_BOIDS, EFF_CIBLE, EFF_ECHO, EFF_RL, EFF_STACK, EFF_COUNT };

// ─── Framebuffer + primitives (fusion par maximum, comme le simulateur) ─────
uint8_t fb[PANEL_H * PANEL_W * 3];
inline void fbClear() { memset(fb, 0, sizeof(fb)); }
inline void px(int x, int y, int r, int g, int b) {
    if (x < 0 || x >= PANEL_W || y < 0 || y >= PANEL_H) return;
    if (r < 0) r = 0; if (r > 255) r = 255;
    if (g < 0) g = 0; if (g > 255) g = 255;
    if (b < 0) b = 0; if (b > 255) b = 255;
    int i = (y * PANEL_W + x) * 3;
    if (r > fb[i]) fb[i] = r;
    if (g > fb[i + 1]) fb[i + 1] = g;
    if (b > fb[i + 2]) fb[i + 2] = b;
}
inline void pxf(float x, float y, int r, int g, int b) { px((int)lroundf(x), (int)lroundf(y), r, g, b); }
void disc(float cx, float cy, float rad, int r, int g, int b) {
    float r2 = rad * rad;
    for (int y = (int)floorf(cy - rad); y <= (int)ceilf(cy + rad); y++)
        for (int x = (int)floorf(cx - rad); x <= (int)ceilf(cx + rad); x++) {
            float dx = x - cx, dy = y - cy;
            if (dx * dx + dy * dy <= r2) px(x, y, r, g, b);
        }
}
void ringC(float cx, float cy, float rad, int r, int g, int b) {
    int steps = (int)fmaxf(8, roundf(2 * PI * rad));
    for (int i = 0; i < steps; i++) {
        float a = (float)i / steps * 2 * PI;
        pxf(cx + cosf(a) * rad, cy + sinf(a) * rad, r, g, b);
    }
}
void hsv2rgb(uint8_t h, uint8_t s, uint8_t v, uint8_t &r, uint8_t &g, uint8_t &b) {
    uint8_t region = h / 43, rem = (h - region * 43) * 6;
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
float frand(float lo, float hi) { return lo + (hi - lo) * (random(0, 10001) / 10000.0f); }
float wrapf(float v, float s) { v = fmodf(v, s); if (v < 0) v += s; return v; }
float clampf(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }
inline float briF() { return HEAD_LEVEL / 255.0f; }

// ═══════════════════════════════════════════════════════════════════════════
//  ENTRÉES CAPTEURS — à appeler depuis loop() quand le matériel sera câblé.
//  Le pilote automatique du jeu concerné se coupe dès le premier appel.
// ═══════════════════════════════════════════════════════════════════════════
bool pongManual = false, snakeManual = false, flappyManual = false,
     boidsManual = false, cibleManual = false, echoManual = false, stackManual = false;
#define PONG_MAX_PADS 4
float pongInAng[PONG_MAX_PADS] = {0, 0, 0, 0}; // consignes angulaires des raquettes (rad)
int   snakeInDX = 0, snakeInDY = 0;            // dernière direction demandée
float boidsInX = 31.5f, boidsInY = 31.5f;      // position du prédateur (main LiDAR)
float echoInX = 31.5f, echoInY = 31.5f;        // position du curseur chasseur
bool  flappyFlapReq = false, cibleStopReq = false, echoCaptureReq = false, stackDropReq = false;

void pongSetPaddle(int idx, float angleRad) { if (idx >= 0 && idx < PONG_MAX_PADS) { pongManual = true; pongInAng[idx] = angleRad; } }
void snakeSetDir(int dx, int dy)            { if (dx || dy) { snakeManual = true; snakeInDX = dx; snakeInDY = dy; } }
void flappyFlap()                           { flappyManual = true; flappyFlapReq = true; }
void boidsSetPredator(float x, float y)     { boidsManual = true; boidsInX = x; boidsInY = y; }
void cibleStop()                            { cibleManual = true; cibleStopReq = true; }
void echoSetCursor(float x, float y)        { echoManual = true; echoInX = x; echoInY = y; }
void echoCapture()                          { echoManual = true; echoCaptureReq = true; }
void stackDrop()                            { stackManual = true; stackDropReq = true; }

// Bip du buzzer passif (effet ÉCHO) — non bloquant, coupé depuis loop().
unsigned long buzzUntil = 0;
void buzz(int freq, int ms) {
#if BUZZER_PIN >= 0
    tone(BUZZER_PIN, freq);
    buzzUntil = millis() + ms;
#endif
}
void buzzUpdate() {
#if BUZZER_PIN >= 0
    if (buzzUntil && millis() > buzzUntil) { noTone(BUZZER_PIN); buzzUntil = 0; }
#endif
}

// ═══════════════════════════════════════════════════════════════════════════
//  0. PONG 360 — arène circulaire, raquettes en arc sur le périmètre
// ═══════════════════════════════════════════════════════════════════════════
#define PONG_R    29.0f
#define PONG_HALF 0.42f   // demi-largeur d'un arc (rad)
struct PongPad { float ang, home; int score; uint8_t hue; };
struct Pong360 { PongPad pads[PONG_MAX_PADS]; int nPads, last, serve; float bx, by, vx, vy, flash; };
Pong360 pong;
float angDiff(float a, float b) { float d = a - b; while (d > PI) d -= 2 * PI; while (d < -PI) d += 2 * PI; return d; }
void pongServe() {
    float a = frand(0, 2 * PI);
    pong.bx = CXf; pong.by = CYf;
    pong.vx = cosf(a) * 0.9f; pong.vy = sinf(a) * 0.9f;
    pong.serve = 30;
}
void initPong() {
    int n = NUM_PARTICLES; if (n < 1) n = 1; if (n > PONG_MAX_PADS) n = PONG_MAX_PADS;
    // NB : NUM_PARTICLES règle aussi la nuée ; ici il donne le nombre de raquettes (1..4).
    pong.nPads = n; pong.last = -1; pong.flash = 0;
    for (int i = 0; i < n; i++) {
        pong.pads[i].ang = pong.pads[i].home = i * 2 * PI / n;
        pong.pads[i].score = 0;
        pong.pads[i].hue = (uint8_t)(i * 255 / n);
    }
    pongServe();
}
void renderPong() {
    float B = briF(), sp = BASE_SPEED;
    Pong360 &P = pong;
    ringC(CXf, CYf, PONG_R + 1.6f, (int)(30 * B), (int)(34 * B), (int)(48 * B));   // muraille

    float ballAng = atan2f(P.by - CYf, P.bx - CXf);
    if (pongManual) {                                        // potentiomètres branchés
        for (int i = 0; i < P.nPads; i++) P.pads[i].ang = pongInAng[i];
    } else {                                                 // IA : le mieux placé vise la balle
        int nearest = 0; float nd = 1e9f;
        for (int i = 0; i < P.nPads; i++) {
            float d = fabsf(angDiff(ballAng, P.pads[i].ang));
            if (d < nd) { nd = d; nearest = i; }
        }
        for (int i = 0; i < P.nPads; i++) {
            // légère erreur de visée oscillante : l'IA rate parfois, le jeu vit
            float err = sinf(millis() * 0.0009f + i * 2.1f) * 0.55f;
            float targ = (i == nearest) ? ballAng + err : P.pads[i].home;
            float maxStep = 0.022f * sp;
            P.pads[i].ang += clampf(angDiff(targ, P.pads[i].ang), -maxStep, maxStep);
        }
    }

    if (P.serve > 0) P.serve--;
    else {
        P.bx += P.vx * sp; P.by += P.vy * sp;
        float dx = P.bx - CXf, dy = P.by - CYf, dist = sqrtf(dx * dx + dy * dy);
        if (dist >= PONG_R - 1) {
            float a = atan2f(dy, dx);
            int hit = -1;
            for (int i = 0; i < P.nPads; i++)
                if (fabsf(angDiff(a, P.pads[i].ang)) <= PONG_HALF + 0.06f) hit = i;
            float nx = dx / dist, ny = dy / dist, dot = P.vx * nx + P.vy * ny;
            if (hit >= 0 && dist < PONG_R + 1.5f && dot > 0) {
                // rebond sur l'arc : réflexion sur la normale + accélération
                P.vx = (P.vx - 2 * dot * nx) * 1.045f;
                P.vy = (P.vy - 2 * dot * ny) * 1.045f;
                float v = sqrtf(P.vx * P.vx + P.vy * P.vy), vmax = 2.1f;
                if (v > vmax) { P.vx *= vmax / v; P.vy *= vmax / v; }
                P.bx = CXf + nx * (PONG_R - 1.4f); P.by = CYf + ny * (PONG_R - 1.4f);
                P.last = hit;
            } else if (dist > PONG_R + 2) {                  // balle sortie : point au dernier tireur
                if (P.last >= 0) P.pads[P.last].score = (P.pads[P.last].score + 1) % 6;
                P.flash = 1;
                pongServe(); P.last = -1;
            }
        }
    }
    if (P.flash > 0.02f) {                                   // onde après un point
        P.flash *= 0.86f;
        ringC(CXf, CYf, PONG_R - 2, (int)(200 * B * P.flash), (int)(210 * B * P.flash), (int)(255 * B * P.flash));
    }
    for (int i = 0; i < P.nPads; i++) {                      // arcs + score en pips radiaux
        PongPad &pd = P.pads[i];
        uint8_t r, g, b;
        if (USE_COLOR) hsv2rgb(pd.hue, SATURATION, (uint8_t)(255 * B), r, g, b);
        else r = g = b = (uint8_t)(255 * B);
        int steps = (int)roundf(PONG_R * PONG_HALF * 2) + 1;
        for (int k = 0; k <= steps; k++) {
            float a = pd.ang - PONG_HALF + 2 * PONG_HALF * k / steps;
            for (int w = 0; w < 2; w++)
                pxf(CXf + cosf(a) * (PONG_R - w), CYf + sinf(a) * (PONG_R - w), r, g, b);
        }
        for (int s = 0; s < pd.score; s++)
            pxf(CXf + cosf(pd.ang) * (PONG_R - 5 - s * 3), CYf + sinf(pd.ang) * (PONG_R - 5 - s * 3),
                (int)(r * 0.8f), (int)(g * 0.8f), (int)(b * 0.8f));
    }
    float v = sqrtf(P.vx * P.vx + P.vy * P.vy); if (v < 0.01f) v = 1;
    for (int k = 4; k >= 1; k--) {                           // traînée de la balle
        float f = (1 - k / 5.0f) * 0.7f;
        pxf(P.bx - P.vx / v * k * 1.2f, P.by - P.vy / v * k * 1.2f,
            (int)(255 * B * f), (int)(255 * B * f), (int)(255 * B * f));
    }
    disc(P.bx, P.by, 1.2f, (int)(255 * B), (int)(255 * B), (int)(255 * B));
}

// ═══════════════════════════════════════════════════════════════════════════
//  1. SERPENT — grille 16x16 (cellules de 4 px)
// ═══════════════════════════════════════════════════════════════════════════
#define SN_CELL 4
#define SN_W (PANEL_W / SN_CELL)
#define SN_H (PANEL_H / SN_CELL)
struct Snake {
    uint8_t bx[SN_W * SN_H], by[SN_W * SN_H];
    int len, dirX, dirY, dead, grow;
    int fx, fy;
    float timer;
};
Snake sn;
bool snakeCellFree(int x, int y) {
    if (x < 0 || x >= SN_W || y < 0 || y >= SN_H) return false;
    for (int i = 0; i < sn.len; i++) if (sn.bx[i] == x && sn.by[i] == y) return false;
    return true;
}
void snakeFood() {
    do { sn.fx = random(0, SN_W); sn.fy = random(0, SN_H); }
    while (!snakeCellFree(sn.fx, sn.fy));
}
void initSnake() {
    sn.len = 3;
    sn.bx[0] = 8; sn.by[0] = 8; sn.bx[1] = 7; sn.by[1] = 8; sn.bx[2] = 6; sn.by[2] = 8;
    sn.dirX = 1; sn.dirY = 0; sn.dead = 0; sn.grow = 0; sn.timer = 0;
    snakeFood();
}
void renderSnake() {
    float B = briF();
    if (sn.dead > 0) {                                       // clignote rouge puis repart
        sn.dead--;
        if (sn.dead == 0) { initSnake(); return; }
    } else {
        sn.timer -= BASE_SPEED;
        if (sn.timer <= 0) {
            sn.timer += 6;                                   // cadence de déplacement
            int hx = sn.bx[0], hy = sn.by[0];
            int bestDX = 0, bestDY = 0; long bestScore = 1000000;
            const int DIRS[4][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};
            if (snakeManual && !(snakeInDX == -sn.dirX && snakeInDY == -sn.dirY)
                && snakeCellFree(hx + snakeInDX, hy + snakeInDY)) {
                bestDX = snakeInDX; bestDY = snakeInDY; bestScore = 0;   // joystick prioritaire
            } else {
                // pilotage glouton : la case sûre qui rapproche de la nourriture
                for (int d = 0; d < 4; d++) {
                    int dx = DIRS[d][0], dy = DIRS[d][1];
                    if (dx == -sn.dirX && dy == -sn.dirY) continue;      // pas de demi-tour
                    int nx = hx + dx, ny = hy + dy;
                    if (!snakeCellFree(nx, ny)) continue;
                    long score = abs(nx - sn.fx) + abs(ny - sn.fy);
                    if (score < bestScore) { bestScore = score; bestDX = dx; bestDY = dy; }
                }
            }
            if (bestScore == 1000000) sn.dead = 40;          // coincé : mort
            else {
                sn.dirX = bestDX; sn.dirY = bestDY;
                for (int i = sn.len; i > 0; i--) { sn.bx[i] = sn.bx[i - 1]; sn.by[i] = sn.by[i - 1]; }
                sn.bx[0] = hx + bestDX; sn.by[0] = hy + bestDY;
                if (sn.bx[0] == sn.fx && sn.by[0] == sn.fy) { sn.grow += 2; snakeFood(); }
                if (sn.grow > 0) { sn.grow--; if (sn.len < SN_W * SN_H - 1) sn.len++; }
            }
        }
    }
    bool blink = (millis() / 250) % 2;
    bool flash = sn.dead > 0 && ((sn.dead / 5) % 2 == 0);
    for (int i = 0; i < sn.len; i++) {
        float f = 1 - 0.6f * i / sn.len;                     // dégradé vers la queue
        int r = (int)(40 * f), g = (int)(230 * f), b = (int)(70 * f);
        if (flash) { r = 255; g = 60; b = 40; }
        else if (i == 0) { r = 180; g = 255; b = 180; }
        for (int yy = 0; yy < SN_CELL - 1; yy++)
            for (int xx = 0; xx < SN_CELL - 1; xx++)
                px(sn.bx[i] * SN_CELL + xx, sn.by[i] * SN_CELL + yy, (int)(r * B), (int)(g * B), (int)(b * B));
    }
    if (blink || sn.dead)
        for (int yy = 0; yy < SN_CELL - 1; yy++)
            for (int xx = 0; xx < SN_CELL - 1; xx++)
                px(sn.fx * SN_CELL + xx, sn.fy * SN_CELL + yy, (int)(255 * B), (int)(70 * B), (int)(60 * B));
}

// ═══════════════════════════════════════════════════════════════════════════
//  2. LABYRINTHE — génération (backtracker) + résolution animée
// ═══════════════════════════════════════════════════════════════════════════
#define LB_CW 31
#define LB_CH 31
#define LB_PW (2 * LB_CW + 1)   // 63 px
#define LB_PH (2 * LB_CH + 1)
struct Laby {
    uint8_t walls[LB_PW * LB_PH];    // 1 = mur
    uint8_t visited[LB_PW * LB_PH];  // 0 libre, 1 chemin courant, 2 impasse
    uint16_t stack[LB_CW * LB_CH];   // pile du solveur (positions y*64+x)
    int sp, x, y, done;
};
Laby lb;
void labyGen() {
    memset(lb.walls, 1, sizeof(lb.walls));
    static uint8_t seen[LB_CW * LB_CH];
    static uint16_t genStack[LB_CW * LB_CH];
    memset(seen, 0, sizeof(seen));
    int gsp = 0;
    genStack[gsp++] = 0; seen[0] = 1;
    lb.walls[1 * LB_PW + 1] = 0;
    while (gsp > 0) {
        int cell = genStack[gsp - 1], cx = cell % LB_CW, cy = cell / LB_CW;
        int opts[4][2], nOpts = 0;
        if (cx > 0 && !seen[cy * LB_CW + cx - 1])            { opts[nOpts][0] = -1; opts[nOpts][1] = 0;  nOpts++; }
        if (cx < LB_CW - 1 && !seen[cy * LB_CW + cx + 1])    { opts[nOpts][0] = 1;  opts[nOpts][1] = 0;  nOpts++; }
        if (cy > 0 && !seen[(cy - 1) * LB_CW + cx])          { opts[nOpts][0] = 0;  opts[nOpts][1] = -1; nOpts++; }
        if (cy < LB_CH - 1 && !seen[(cy + 1) * LB_CW + cx])  { opts[nOpts][0] = 0;  opts[nOpts][1] = 1;  nOpts++; }
        if (!nOpts) { gsp--; continue; }
        int k = random(0, nOpts), dx = opts[k][0], dy = opts[k][1];
        int nx = cx + dx, ny = cy + dy;
        seen[ny * LB_CW + nx] = 1;
        lb.walls[(1 + 2 * cy + dy) * LB_PW + (1 + 2 * cx + dx)] = 0;   // passage
        lb.walls[(1 + 2 * ny) * LB_PW + (1 + 2 * nx)] = 0;             // cellule
        genStack[gsp++] = ny * LB_CW + nx;
    }
}
void initLaby() {
    labyGen();
    memset(lb.visited, 0, sizeof(lb.visited));
    lb.sp = 0; lb.x = 1; lb.y = 1; lb.done = 0;
    lb.visited[1 * LB_PW + 1] = 1;
}
void labyStep() {
    const int DIRS[4][2] = {{2, 0}, {-2, 0}, {0, 2}, {0, -2}};
    int opts[4][2], nOpts = 0;
    for (int d = 0; d < 4; d++) {
        int dx = DIRS[d][0], dy = DIRS[d][1];
        int nx = lb.x + dx, ny = lb.y + dy;
        if (nx < 0 || nx >= LB_PW || ny < 0 || ny >= LB_PH) continue;
        if (lb.walls[(lb.y + dy / 2) * LB_PW + (lb.x + dx / 2)]) continue;
        if (lb.visited[ny * LB_PW + nx]) continue;
        opts[nOpts][0] = dx; opts[nOpts][1] = dy; nOpts++;
    }
    if (nOpts) {                                             // avance en exploration
        int k = random(0, nOpts), dx = opts[k][0], dy = opts[k][1];
        lb.stack[lb.sp++] = lb.y * 64 + lb.x;
        lb.visited[(lb.y + dy / 2) * LB_PW + (lb.x + dx / 2)] = 1;
        lb.x += dx; lb.y += dy;
        lb.visited[lb.y * LB_PW + lb.x] = 1;
    } else if (lb.sp > 0) {                                  // impasse : demi-tour assombri
        int prev = lb.stack[--lb.sp], bx = prev % 64, by = prev / 64;
        lb.visited[((lb.y + by) / 2) * LB_PW + ((lb.x + bx) / 2)] = 2;
        lb.visited[lb.y * LB_PW + lb.x] = 2;
        lb.x = bx; lb.y = by;
    }
    if (lb.x == LB_PW - 2 && lb.y == LB_PH - 2) lb.done = 90;   // sortie atteinte
}
void renderLaby() {
    float B = briF();
    if (lb.done) { lb.done--; if (lb.done == 0) initLaby(); }
    else {
        int steps = (int)fmaxf(1, roundf(BASE_SPEED * 2));
        for (int i = 0; i < steps && !lb.done; i++) labyStep();
    }
    for (int y = 0; y < LB_PH; y++)
        for (int x = 0; x < LB_PW; x++) {
            if (lb.walls[y * LB_PW + x]) { px(x, y, (int)(25 * B), (int)(35 * B), (int)(70 * B)); continue; }
            uint8_t v = lb.visited[y * LB_PW + x];
            if (v == 1)      px(x, y, (int)(255 * B), (int)(150 * B), (int)(40 * B));  // fil d'Ariane
            else if (v == 2) px(x, y, (int)(60 * B),  (int)(30 * B),  (int)(20 * B));  // impasses
        }
    if ((millis() / 200) % 2 || lb.done) px(LB_PW - 2, LB_PH - 2, (int)(60 * B), (int)(255 * B), (int)(80 * B));
    disc(lb.x, lb.y, lb.done ? 1.6f : 0.8f, (int)(255 * B), (int)(255 * B), (int)(255 * B));
}

// ═══════════════════════════════════════════════════════════════════════════
//  3. FLAPPY — oiseau à gravité, tuyaux à franchir
// ═══════════════════════════════════════════════════════════════════════════
#define FL_PIPES 3
struct Flappy { float by, vy, pipeX[FL_PIPES], pipeGap[FL_PIPES]; int score, dead; };
Flappy fl;
void initFlappy() {
    fl.by = CYf; fl.vy = 0; fl.score = 0; fl.dead = 0;
    for (int i = 0; i < FL_PIPES; i++) { fl.pipeX[i] = 70 + i * 26; fl.pipeGap[i] = frand(14, PANEL_H - 20); }
}
void renderFlappy() {
    float B = briF();
    const float bx = 14, GAP = 11;
    if (fl.dead > 0) {
        fl.dead--;
        if (fl.dead == 0) { initFlappy(); return; }
    } else {
        float sp = 0.45f * BASE_SPEED;
        fl.vy += 0.07f; fl.by += fl.vy;
        if (flappyManual) {                                  // bouton / capteur branché
            if (flappyFlapReq) { fl.vy = -1.05f; flappyFlapReq = false; }
        } else {
            // pilote automatique : bat des ailes sous le centre du prochain passage
            int next = -1;
            for (int i = 0; i < FL_PIPES; i++)
                if (fl.pipeX[i] + 3 > bx - 2 && (next < 0 || fl.pipeX[i] < fl.pipeX[next])) next = i;
            float targ = next >= 0 ? fl.pipeGap[next] : CYf;
            if (fl.by > targ + 2 && fl.vy > -0.3f) fl.vy = -1.05f;
        }
        for (int i = 0; i < FL_PIPES; i++) {
            fl.pipeX[i] -= sp;
            if (fl.pipeX[i] < -4) {
                fl.pipeX[i] += FL_PIPES * 26;
                fl.pipeGap[i] = frand(12, PANEL_H - 18);
                fl.score = (fl.score + 1) % 10;
            }
        }
        if (fl.by < 1 || fl.by > PANEL_H - 2) fl.dead = 45;
        for (int i = 0; i < FL_PIPES; i++)
            if (fabsf(fl.pipeX[i] - bx) < 3.5f && fabsf(fl.by - fl.pipeGap[i]) > GAP - 1.5f) fl.dead = 45;
    }
    for (int i = 0; i < FL_PIPES; i++) {                     // tuyaux, bords éclaircis
        int x0 = (int)lroundf(fl.pipeX[i]) - 2, x1 = x0 + 4;
        for (int x = x0; x <= x1; x++)
            for (int y = 0; y < PANEL_H; y++) {
                if (fabsf(y - fl.pipeGap[i]) < GAP) continue;
                bool edge = (x == x0 || x == x1 || fabsf(fabsf(y - fl.pipeGap[i]) - GAP) < 1);
                px(x, y, (int)(20 * B), (int)((edge ? 210 : 130) * B), (int)(40 * B));
            }
    }
    for (int i = 0; i < fl.score; i++) px(2 + i * 3, 2, (int)(240 * B), (int)(220 * B), (int)(60 * B));
    bool flash = fl.dead > 0 && ((fl.dead / 5) % 2 == 0);
    int wing = (sinf(millis() * 0.02f) > 0) ? 1 : -1;
    disc(bx, fl.by, 1.6f,
         (int)((flash ? 255 : 250) * B), (int)((flash ? 60 : 210) * B), (int)((flash ? 50 : 60) * B));
    pxf(bx + 2, fl.by, 255 * B, 140 * B, 40 * B);            // bec
    pxf(bx - 1, fl.by + wing, 255 * B, 245 * B, 200 * B);    // aile battante
}

// ═══════════════════════════════════════════════════════════════════════════
//  4. NUÉE — boids fuyant un prédateur errant
// ═══════════════════════════════════════════════════════════════════════════
#define MAX_BOIDS 40
struct Boid { float x, y, vx, vy; uint8_t hue; };
Boid boids[MAX_BOIDS]; int boidN = 0; float boidT = 0;
void initBoids() {
    int n = NUM_PARTICLES; if (n < 4) n = 4; if (n > MAX_BOIDS) n = MAX_BOIDS;
    boidN = n;
    for (int i = 0; i < n; i++) {
        boids[i].x = frand(0, PANEL_W); boids[i].y = frand(0, PANEL_H);
        boids[i].vx = frand(-1, 1); boids[i].vy = frand(-1, 1);
        boids[i].hue = (uint8_t)(i * 255 / n);
    }
    boidT = frand(0, 100);
}
void renderBoids() {
    float B = briF(), sp = BASE_SPEED;
    float prx, pry;
    if (boidsManual) { prx = boidsInX; pry = boidsInY; }     // main LiDAR
    else {                                                   // errance de Lissajous
        boidT += 0.008f * sp;
        prx = CXf + cosf(boidT * 1.7f) * 24;
        pry = CYf + sinf(boidT * 2.3f) * 24;
    }
    const float R2 = 100;                                    // rayon de voisinage²
    for (int i = 0; i < boidN; i++) {
        Boid &b = boids[i];
        float cx = 0, cy = 0, ax = 0, ay = 0, sx = 0, sy = 0; int cnt = 0;
        for (int j = 0; j < boidN; j++) {
            if (j == i) continue;
            float dx = boids[j].x - b.x, dy = boids[j].y - b.y;
            if (dx > PANEL_W / 2) dx -= PANEL_W; if (dx < -PANEL_W / 2) dx += PANEL_W;
            if (dy > PANEL_H / 2) dy -= PANEL_H; if (dy < -PANEL_H / 2) dy += PANEL_H;
            float d2 = dx * dx + dy * dy;
            if (d2 > R2) continue;
            cnt++;
            cx += dx; cy += dy; ax += boids[j].vx; ay += boids[j].vy;
            if (d2 < 9) { sx -= dx; sy -= dy; }              // séparation rapprochée
        }
        if (cnt) {                                           // cohésion + alignement + séparation
            b.vx += cx / cnt * 0.008f + (ax / cnt - b.vx) * 0.05f + sx * 0.08f;
            b.vy += cy / cnt * 0.008f + (ay / cnt - b.vy) * 0.05f + sy * 0.08f;
        }
        float fdx = b.x - prx, fdy = b.y - pry, pd2 = fdx * fdx + fdy * fdy;
        if (pd2 < 144 && pd2 > 0.01f) {
            float d = sqrtf(pd2);
            b.vx += fdx / d * 0.25f; b.vy += fdy / d * 0.25f;
        }
        float v = sqrtf(b.vx * b.vx + b.vy * b.vy); if (v < 0.01f) v = 0.01f;
        const float vmax = 0.9f, vmin = 0.35f;
        if (v > vmax) { b.vx *= vmax / v; b.vy *= vmax / v; }
        if (v < vmin) { b.vx *= vmin / v; b.vy *= vmin / v; }
        b.x = wrapf(b.x + b.vx * sp, PANEL_W);
        b.y = wrapf(b.y + b.vy * sp, PANEL_H);
    }
    for (int i = 0; i < boidN; i++) {
        Boid &b = boids[i];
        uint8_t r, g, bb;
        if (USE_COLOR) hsv2rgb(b.hue, SATURATION, (uint8_t)(255 * B), r, g, bb);
        else r = g = bb = (uint8_t)(255 * B);
        float v = sqrtf(b.vx * b.vx + b.vy * b.vy); if (v < 0.01f) v = 1;
        for (int k = 3; k >= 1; k--) {                       // courte traînée dans l'axe du vol
            float f = (1 - k / 4.0f) * 0.6f;
            pxf(wrapf(b.x - b.vx / v * k, PANEL_W), wrapf(b.y - b.vy / v * k, PANEL_H),
                (int)(r * f), (int)(g * f), (int)(bb * f));
        }
        pxf(b.x, b.y, r, g, bb);
    }
    disc(prx, pry, 1.4f, (int)(255 * B), (int)(60 * B), (int)(60 * B));   // prédateur
}

// ═══════════════════════════════════════════════════════════════════════════
//  5. CIBLE — anneau à stopper dans la zone verte (réflexe)
// ═══════════════════════════════════════════════════════════════════════════
struct Cible { float r, speed; int hit, miss, n; };
Cible ci;
void initCible() { ci.r = 30; ci.hit = 0; ci.miss = 0; ci.speed = frand(0.25f, 0.45f); ci.n = 0; }
void cibleNextRound(bool success) {
    if (success) ci.n = (ci.n + 1) % 8; else ci.n = 0;
    ci.r = 30;
    ci.speed = frand(0.25f, 0.5f) * (1 + ci.n * 0.06f);
}
void renderCible() {
    float B = briF();
    const float TARGET = 8;
    if (ci.hit > 0)       { ci.hit--;  if (ci.hit == 0)  cibleNextRound(true); }
    else if (ci.miss > 0) { ci.miss--; if (ci.miss == 0) cibleNextRound(false); }
    else {
        ci.r -= ci.speed * BASE_SPEED;
        if (cibleManual) {
            if (cibleStopReq) {                              // le joueur a appuyé
                cibleStopReq = false;
                if (fabsf(ci.r - TARGET) < 2) ci.hit = 30; else ci.miss = 30;
            }
            if (ci.r <= 3) ci.miss = 30;                     // trop tard
        } else if (ci.r <= TARGET) { ci.r = TARGET; ci.hit = 30; }   // démo : réussite auto
    }
    for (int k = -2; k <= 2; k++) {                          // croix centrale
        pxf(CXf + k, CYf, 70 * B, 80 * B, 100 * B);
        pxf(CXf, CYf + k, 70 * B, 80 * B, 100 * B);
    }
    float g = ci.hit ? 1.0f : 0.45f;
    ringC(CXf, CYf, TARGET, (int)(60 * B * g), (int)(255 * B * g), (int)(80 * B * g));
    if (ci.hit) {
        ringC(CXf, CYf, TARGET + 1, (int)(40 * B), (int)(220 * B), (int)(70 * B));
        float f = ci.hit / 30.0f;
        ringC(CXf, CYf, TARGET + (1 - f) * 4, (int)(120 * B * f), (int)(255 * B * f), (int)(120 * B * f));
    } else if (ci.miss) {
        float f = ci.miss / 30.0f;
        ringC(CXf, CYf, ci.r, (int)(255 * B * f), (int)(50 * B * f), (int)(40 * B * f));   // raté : rouge
    } else {
        float prox = 1 - fminf(1, (ci.r - TARGET) / 22.0f);  // l'anneau chauffe en approchant
        ringC(CXf, CYf, ci.r, (int)(255 * B), (int)((80 + 140 * (1 - prox)) * B), (int)(60 * B));
    }
    for (int i = 0; i < ci.n; i++) px(2 + i * 3, PANEL_H - 3, (int)(90 * B), (int)(220 * B), (int)(120 * B));
}

// ═══════════════════════════════════════════════════════════════════════════
//  6. ÉCHO — capture à proximité ; l'écran s'efface, le jeu devient sonore
//  Hommage aux jeux audio (Soundvoyager, GBA) : chaque capture assombrit
//  l'écran d'un cran ; les proies gardent leur ping au buzzer (un timbre
//  chacune). La fin de partie se joue à l'oreille.
// ═══════════════════════════════════════════════════════════════════════════
#define ECHO_N    3
#define ECHO_GOAL 6
const int ECHO_FREQ[ECHO_N] = {392, 523, 659};   // sol, do, mi
struct EchoT { float x, y, vx, vy, ping, ringR; };
struct Echo { EchoT t[ECHO_N]; float cx, cy, cvx, cvy; int lock, captures, win; };
Echo echo;
void echoSpawn(int i) {
    echo.t[i].x = frand(6, PANEL_W - 6); echo.t[i].y = frand(6, PANEL_H - 6);
    echo.t[i].vx = frand(-0.25f, 0.25f); echo.t[i].vy = frand(-0.25f, 0.25f);
    echo.t[i].ping = frand(0, 80); echo.t[i].ringR = -1;
}
void initEcho() {
    echo.cx = CXf; echo.cy = CYf; echo.cvx = 0; echo.cvy = 0;
    echo.lock = 0; echo.captures = 0; echo.win = 0;
    for (int i = 0; i < ECHO_N; i++) echoSpawn(i);
}
void renderEcho() {
    Echo &E = echo;
    float B = briF(), sp = BASE_SPEED;
    float fade = E.win ? 1 : fmaxf(0.06f, 1 - E.captures * 0.16f);   // effacement progressif

    if (E.win > 0) {                                     // partie gagnée : la lumière revient
        E.win--;
        float f = 1 - E.win / 70.0f;
        ringC(CXf, CYf, f * 44, (int)(255 * B * (1 - f)), (int)(240 * B * (1 - f)), (int)(160 * B * (1 - f)));
        if (E.win == 0) { E.captures = 0; for (int i = 0; i < ECHO_N; i++) echoSpawn(i); }
    }

    int nearI = -1; float nd = 1e9f;
    for (int i = 0; i < ECHO_N; i++) {
        EchoT &t = E.t[i];
        t.x += t.vx * sp; t.y += t.vy * sp;
        if (t.x < 4 || t.x > PANEL_W - 4) t.vx = -t.vx;
        if (t.y < 4 || t.y > PANEL_H - 4) t.vy = -t.vy;
        t.ping -= sp;
        if (t.ping <= 0) { t.ping = 85 + i * 12; t.ringR = 0; buzz(ECHO_FREQ[i], 70); }
        if (t.ringR >= 0) {                              // onde du ping
            t.ringR += 0.8f;
            float f = fmaxf(0, 1 - t.ringR / 13.0f) * fade;
            ringC(t.x, t.y, t.ringR, (int)(90 * B * f), (int)(160 * B * f), (int)(220 * B * f));
            if (t.ringR > 13) t.ringR = -1;
        }
        uint8_t r, g, b;
        hsv2rgb((uint8_t)(i * 85), SATURATION, (uint8_t)(255 * B * fade), r, g, b);
        disc(t.x, t.y, 1.4f, r, g, b);
        float d = sqrtf((t.x - E.cx) * (t.x - E.cx) + (t.y - E.cy) * (t.y - E.cy));
        if (d < nd) { nd = d; nearI = i; }
    }

    if (echoManual) { E.cx = echoInX; E.cy = echoInY; }  // joystick / LiDAR branché
    else if (nearI >= 0 && !E.win) {                     // démo : le curseur chasse tout seul
        E.cvx += (E.t[nearI].x - E.cx) * 0.0022f * sp;
        E.cvy += (E.t[nearI].y - E.cy) * 0.0022f * sp;
        float v = sqrtf(E.cvx * E.cvx + E.cvy * E.cvy), vmax = 0.34f * sp;
        if (v > vmax) { E.cvx *= vmax / v; E.cvy *= vmax / v; }
        E.cx += E.cvx; E.cy += E.cvy;
    }
    // verrouillage puis gâchette (auto en démo, echoCapture() en vrai)
    bool trigger = echoManual ? echoCaptureReq : (E.lock > 28);
    if (nearI >= 0 && nd < 5.5f && !E.win) {
        E.lock++;
        ringC(E.cx, E.cy, 4 - fminf(2.5f, E.lock * 0.1f),
              (int)(255 * B * fade), (int)(220 * B * fade), (int)(90 * B * fade));
        if (trigger) {
            E.captures++;
            buzz(880 + E.captures * 80, 150);            // gazouillis de capture
            echoSpawn(nearI);
            E.lock = 0; echoCaptureReq = false;
            if (E.captures >= ECHO_GOAL) E.win = 70;
        }
    } else { E.lock = max(0, E.lock - 2); echoCaptureReq = false; }

    float cf = fmaxf(fade, 0.12f);                       // curseur (croix) + rayon de capture
    for (int k = -2; k <= 2; k++) {
        pxf(E.cx + k, E.cy, 240 * B * cf, 240 * B * cf, 255 * B * cf);
        pxf(E.cx, E.cy + k, 240 * B * cf, 240 * B * cf, 255 * B * cf);
    }
    ringC(E.cx, E.cy, 5.5f, (int)(70 * B * cf), (int)(80 * B * cf), (int)(110 * B * cf));
    float pf = fmaxf(fade, 0.3f);                        // progression, repère quand tout est noir
    for (int i = 0; i < E.captures; i++) px(2 + i * 3, 2, (int)(240 * B * pf), (int)(210 * B * pf), (int)(90 * B * pf));
}

// ═══════════════════════════════════════════════════════════════════════════
//  7. APPRENTISSAGE — Q-learning en direct (thème IA / renforcement)
//  L'agent apprend par essais-erreurs à rejoindre l'objectif ; la carte de
//  chaleur montre la valeur qu'il attribue à chaque case. À terme les capteurs
//  placeront les pièges et l'agent devra se réadapter sous les yeux du public.
// ═══════════════════════════════════════════════════════════════════════════
#define RL_N    8
#define RL_CELL 8
const int RL_DIRS[4][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};
struct RL {
    float Q[RL_N * RL_N * 4];
    uint8_t traps[RL_N * RL_N], wins[10];
    int x, y, gx, gy, episode, step, flash, nWins;
    float eps;
};
RL rl;
bool rlReachable() {                                     // BFS départ -> objectif
    uint8_t seen[RL_N * RL_N]; memset(seen, 0, sizeof(seen));
    int queue[RL_N * RL_N], qh = 0, qt = 0;
    queue[qt++] = (RL_N - 1) * RL_N; seen[(RL_N - 1) * RL_N] = 1;
    while (qh < qt) {
        int s = queue[qh++], x = s % RL_N, y = s / RL_N;
        if (x == rl.gx && y == rl.gy) return true;
        for (int d = 0; d < 4; d++) {
            int nx = x + RL_DIRS[d][0], ny = y + RL_DIRS[d][1];
            if (nx < 0 || nx >= RL_N || ny < 0 || ny >= RL_N) continue;
            int ns = ny * RL_N + nx;
            if (seen[ns] || rl.traps[ns]) continue;
            seen[ns] = 1; queue[qt++] = ns;
        }
    }
    return false;
}
void initRL() {
    memset(rl.Q, 0, sizeof(rl.Q));
    rl.x = 0; rl.y = RL_N - 1; rl.gx = RL_N - 1; rl.gy = 0;
    rl.eps = 0.5f; rl.episode = 0; rl.step = 0; rl.flash = 0; rl.nWins = 0;
    do {                                                 // pièges avec chemin garanti
        memset(rl.traps, 0, sizeof(rl.traps));
        int placed = 0;
        while (placed < 7) {
            int t = random(0, RL_N * RL_N), tx = t % RL_N, ty = t / RL_N;
            if ((tx == 0 && ty == RL_N - 1) || (tx == rl.gx && ty == rl.gy) || rl.traps[t]) continue;
            rl.traps[t] = 1; placed++;
        }
    } while (!rlReachable());
}
void rlStep() {
    RL &R = rl;
    int s = R.y * RL_N + R.x, a;
    if (frand(0, 1) < R.eps) a = random(0, 4);           // epsilon-glouton
    else { a = 0; for (int k = 1; k < 4; k++) if (R.Q[s * 4 + k] > R.Q[s * 4 + a]) a = k; }
    int nx = R.x + RL_DIRS[a][0], ny = R.y + RL_DIRS[a][1];
    float reward = -0.05f; bool done = false, win = false;
    if (nx < 0 || nx >= RL_N || ny < 0 || ny >= RL_N) { nx = R.x; ny = R.y; reward = -0.5f; }
    int ns = ny * RL_N + nx;
    if (R.traps[ns]) { reward = -10; done = true; }
    else if (nx == R.gx && ny == R.gy) { reward = 10; done = true; win = true; }
    float maxN = -1e9f;
    for (int k = 0; k < 4; k++) maxN = fmaxf(maxN, R.Q[ns * 4 + k]);
    R.Q[s * 4 + a] += 0.3f * (reward + (done ? 0 : 0.9f * maxN) - R.Q[s * 4 + a]);
    R.x = nx; R.y = ny; R.step++;
    if (done || R.step > 120) {                          // fin d'épisode
        if (R.nWins < 10) R.wins[R.nWins++] = win;
        else { memmove(R.wins, R.wins + 1, 9); R.wins[9] = win; }
        R.episode++; R.eps = fmaxf(0.03f, R.eps * 0.985f);   // la curiosité décroît
        R.x = 0; R.y = RL_N - 1; R.step = 0;
        if (win) R.flash = 12;
    }
}
void renderRL() {
    float B = briF();
    int steps = (int)fmaxf(1, roundf(BASE_SPEED * 2));
    for (int i = 0; i < steps; i++) rlStep();
    // carte de chaleur : bleu nuit (inconnu) -> ambre (case jugée prometteuse)
    for (int y = 0; y < RL_N; y++)
        for (int x = 0; x < RL_N; x++) {
            int s = y * RL_N + x, r, g, b;
            if (rl.traps[s]) { r = 130; g = 25; b = 25; }
            else {
                float m = -1e9f;
                for (int k = 0; k < 4; k++) m = fmaxf(m, rl.Q[s * 4 + k]);
                float v = clampf((m + 2) / 12.0f, 0, 1);
                r = (int)(15 + 200 * v); g = (int)(20 + 110 * v); b = (int)(80 - 55 * v);
            }
            for (int yy = 1; yy < RL_CELL - 1; yy++)
                for (int xx = 1; xx < RL_CELL - 1; xx++)
                    px(x * RL_CELL + xx, y * RL_CELL + yy,
                       (int)(r * B * 0.55f), (int)(g * B * 0.55f), (int)(b * B * 0.55f));
        }
    // objectif (clignote), agent (flash à la victoire)
    float blink = 0.6f + 0.4f * sinf(millis() * 0.008f);
    disc(rl.gx * RL_CELL + RL_CELL / 2 - 0.5f, rl.gy * RL_CELL + RL_CELL / 2 - 0.5f, 2.2f,
         (int)(50 * B * blink), (int)(255 * B * blink), (int)(90 * B * blink));
    float af = rl.flash > 0 ? 1.4f : 1;
    if (rl.flash > 0) rl.flash--;
    disc(rl.x * RL_CELL + RL_CELL / 2 - 0.5f, rl.y * RL_CELL + RL_CELL / 2 - 0.5f, rl.flash > 0 ? 2.6f : 1.8f,
         (int)fminf(255, 235 * B * af), (int)fminf(255, 240 * B * af), (int)fminf(255, 255 * B * af));
    // baromètres : réussites des 10 derniers épisodes (haut), curiosité epsilon (bas)
    for (int i = 0; i < rl.nWins; i++)
        px(2 + i * 3, 1, (int)((rl.wins[i] ? 60 : 150) * B), (int)((rl.wins[i] ? 230 : 55) * B), (int)(60 * B));
    int ebar = (int)roundf(rl.eps * (PANEL_W - 4));
    for (int x = 0; x < ebar; x++) px(2 + x, PANEL_H - 1, (int)(150 * B), (int)(60 * B), (int)(210 * B));
}

// ═══════════════════════════════════════════════════════════════════════════
//  8. EMPILEUR — brique glissante à poser pile au-dessus de la précédente
//  La brique entre alternativement par la gauche et par la droite ; appuyer
//  (stackDrop) au bon moment pour l'aligner sur celle du dessous. Tout
//  dépassement est tranché et tombe ; la brique restante rétrécit, la tour
//  monte et accélère, la caméra suit. Pose parfaite = éclair blanc.
//  Type Stacker arcade — base de jeu de précision à 1 bouton.
// ═══════════════════════════════════════════════════════════════════════════
#define ST_BH    3      // hauteur d'une brique (px)
#define ST_MAXB  200    // étages mémorisés (la démo recommence bien avant)
#define ST_MAXD  6      // morceaux tranchés en chute simultanée
struct StBrick  { float x, w; uint8_t hue; };
struct StDebris { float x, w, y, vy; uint8_t hue; uint8_t on; };
struct Stacker {
    StBrick  bricks[ST_MAXB];
    StDebris debris[ST_MAXD];
    int n, dir, over, perfect;
    float x, w, speed, scroll, aimErr;
};
Stacker st;
float stackWorldY(int i) { return (float)(PANEL_H - (i + 1) * ST_BH); }   // rangée haute de l'étage i
void stackNewBrick() {
    StBrick &top = st.bricks[st.n - 1];
    st.w = top.w;
    st.dir = (st.n % 2 == 0) ? -1 : 1;           // entre par la gauche ou la droite
    st.x = st.dir > 0 ? -st.w : PANEL_W;
    st.speed = fminf(1.3f, 0.4f + st.n * 0.035f);            // la tour accélère en montant
    st.aimErr = frand(-1, 1) * fminf(2.4f, top.w * 0.45f);   // erreur de visée du pilote auto
}
void initStack() {
    st.n = 1;                                    // socle gris au sol
    st.bricks[0].x = (PANEL_W - 24) / 2.0f; st.bricks[0].w = 24; st.bricks[0].hue = 0;
    for (int i = 0; i < ST_MAXD; i++) st.debris[i].on = 0;
    st.scroll = 0; st.over = 0; st.perfect = 0;
    stackNewBrick();
}
void stackAddDebris(float x, float w, float y, uint8_t hue) {
    for (int i = 0; i < ST_MAXD; i++)
        if (!st.debris[i].on) { st.debris[i] = { x, w, y, 0, hue, 1 }; return; }
}
void stackPlace() {
    if (st.over) return;
    StBrick &top = st.bricks[st.n - 1];
    uint8_t hue = (uint8_t)(st.n * 14);
    float wy = stackWorldY(st.n);
    if (fabsf(st.x - top.x) < 0.75f) {           // pose parfaite : la brique s'aimante
        st.bricks[st.n].x = top.x; st.bricks[st.n].w = top.w; st.bricks[st.n].hue = hue;
        st.n++; st.perfect = 18;
    } else {
        float left = fmaxf(st.x, top.x), right = fminf(st.x + st.w, top.x + top.w);
        if (right - left < 0.8f) {               // raté complet : la brique tombe, perdu
            stackAddDebris(st.x, st.w, wy, hue);
            st.over = 90; return;
        }
        if (st.x < left)             stackAddDebris(st.x, left - st.x, wy, hue);
        if (st.x + st.w > right)     stackAddDebris(right, st.x + st.w - right, wy, hue);
        st.bricks[st.n].x = left; st.bricks[st.n].w = right - left; st.bricks[st.n].hue = hue;
        st.n++;
        if (right - left < 1.2f) { st.over = 90; return; }   // trop fin pour continuer
    }
    if (st.n >= ST_MAXB) { st.over = 90; return; }
    stackNewBrick();
}
void stackDrawBrick(float bx, float bw, int y0, int r, int g, int b, float coreF) {
    int x0 = (int)lroundf(bx), x1 = (int)lroundf(bx + bw) - 1;
    for (int y = y0; y < y0 + ST_BH; y++)
        for (int x = x0; x <= x1; x++) {
            float f = (y == y0 || x == x0 || x == x1) ? 1.0f : coreF;   // bord clair, cœur sombre
            px(x, y, (int)(r * f), (int)(g * f), (int)(b * f));
        }
}
void renderStack() {
    float B = briF(), sp = BASE_SPEED;
    Stacker &S = st;

    if (S.over > 0) {                            // fin de partie : clignote puis recommence
        S.over--;
        if (S.over == 0) { initStack(); return; }
    } else {
        S.x += S.dir * S.speed * sp;             // brique en vol, rebond aux bords
        if (S.x < 0 && S.dir < 0)                 { S.x = 0; S.dir = 1; }
        if (S.x + S.w > PANEL_W && S.dir > 0)     { S.x = PANEL_W - S.w; S.dir = -1; }
        if (stackManual) {                       // bouton branché
            if (stackDropReq) { stackDropReq = false; stackPlace(); }
        } else {                                 // démo : lâche près de la cible, avec erreur
            float targ = S.bricks[S.n - 1].x + S.aimErr;
            if (fabsf(S.x - targ) < S.speed * sp * 0.6f + 0.05f) stackPlace();
        }
    }

    // caméra : la tour glisse vers le bas pour garder l'action à l'écran
    S.scroll += (fmaxf(0, (S.n + 1) * ST_BH - (PANEL_H - 12)) - S.scroll) * 0.12f;

    bool flash = S.over > 0 && ((S.over / 5) % 2 == 0);
    for (int i = 0; i < S.n; i++) {              // la tour
        int y0 = (int)lroundf(stackWorldY(i) + S.scroll);
        if (y0 >= PANEL_H || y0 + ST_BH <= 0) continue;
        uint8_t r = 110, g = 110, b = 110;       // socle gris
        if (i > 0) {
            if (USE_COLOR) hsv2rgb(S.bricks[i].hue, SATURATION, (uint8_t)(235 * B), r, g, b);
            else r = g = b = (uint8_t)(235 * B);
        } else { r = (uint8_t)(110 * B); g = (uint8_t)(110 * B); b = (uint8_t)(110 * B); }
        if (i > 0 && flash) { r = (uint8_t)(255 * B); g = (uint8_t)(60 * B); b = (uint8_t)(40 * B); }
        stackDrawBrick(S.bricks[i].x, S.bricks[i].w, y0, r, g, b, 0.55f);
    }

    if (!S.over) {                               // brique en vol, pleine intensité
        int y0 = (int)lroundf(stackWorldY(S.n) + S.scroll);
        uint8_t r, g, b;
        if (USE_COLOR) hsv2rgb((uint8_t)(S.n * 14), SATURATION, (uint8_t)(255 * B), r, g, b);
        else r = g = b = (uint8_t)(255 * B);
        stackDrawBrick(S.x, S.w, y0, r, g, b, 0.7f);
    }

    for (int i = 0; i < ST_MAXD; i++) {          // débris tranchés : chute avec gravité
        StDebris &d = S.debris[i];
        if (!d.on) continue;
        d.vy += 0.16f * sp; d.y += d.vy * sp;
        if (d.y + S.scroll > PANEL_H + 4) { d.on = 0; continue; }
        float f = fmaxf(0.25f, 1 - d.vy * 0.12f);            // s'assombrit en tombant
        uint8_t r, g, b;
        if (USE_COLOR) hsv2rgb(d.hue, SATURATION, (uint8_t)(200 * B * f), r, g, b);
        else r = g = b = (uint8_t)(200 * B * f);
        int y0 = (int)lroundf(d.y + S.scroll);
        int x0 = (int)lroundf(d.x), x1 = (int)lroundf(d.x + d.w) - 1;
        for (int y = y0; y < y0 + ST_BH; y++)
            for (int x = x0; x <= x1; x++) px(x, y, r, g, b);
    }

    if (S.perfect > 0) {                         // éclair blanc sur la pose parfaite
        S.perfect--;
        float f = S.perfect / 18.0f;
        StBrick &top = S.bricks[S.n - 1];
        int y = (int)lroundf(stackWorldY(S.n - 1) + S.scroll) - 1;
        for (int x = (int)lroundf(top.x) - 1; x <= (int)lroundf(top.x + top.w); x++)
            px(x, y, (int)(255 * B * f), (int)(255 * B * f), (int)(255 * B * f));
    }

    for (int i = 0; i < (S.n - 1) % 16; i++)     // étages posés (pips, cycle de 16)
        px(2 + i * 2, 1, (int)(240 * B), (int)(220 * B), (int)(60 * B));
}

// ─── Cycle des jeux ──────────────────────────────────────────────────────────
void initEffect(int eff) {
    switch (eff) {
        case EFF_PONG:   initPong();   break;
        case EFF_SNAKE:  initSnake();  break;
        case EFF_LABY:   initLaby();   break;
        case EFF_FLAPPY: initFlappy(); break;
        case EFF_BOIDS:  initBoids();  break;
        case EFF_CIBLE:  initCible();  break;
        case EFF_ECHO:   initEcho();   break;
        case EFF_RL:     initRL();     break;
        case EFF_STACK:  initStack();  break;
    }
}
void renderEffect(int eff) {
    fbClear();
    switch (eff) {
        case EFF_PONG:   renderPong();   break;
        case EFF_SNAKE:  renderSnake();  break;
        case EFF_LABY:   renderLaby();   break;
        case EFF_FLAPPY: renderFlappy(); break;
        case EFF_BOIDS:  renderBoids();  break;
        case EFF_CIBLE:  renderCible();  break;
        case EFF_ECHO:   renderEcho();   break;
        case EFF_RL:     renderRL();     break;
        case EFF_STACK:  renderStack();  break;
    }
}

int curEff = START_EFFECT;
bool phaseRun = true;
unsigned long phaseSince = 0;

void setup() {
    Serial.begin(115200);
    randomSeed(analogRead(0));
#if BUZZER_PIN >= 0
    pinMode(BUZZER_PIN, OUTPUT);
#endif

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

    initEffect(curEff);
    phaseSince = millis();
}

void loop() {
    unsigned long now = millis();

    // ── Capteurs : brancher ici les vraies lectures, par exemple :
    // pongSetPaddle(0, analogRead(34) / 4095.0f * 2 * PI);   // un potentiomètre par raquette
    // if (digitalRead(27) == LOW) flappyFlap();
    // if (digitalRead(14) == LOW) cibleStop();
    // if (digitalRead(26) == LOW) echoCapture();             // gâchette du jeu ÉCHO
    // if (digitalRead(25) == LOW) stackDrop();               // pose de la brique (EMPILEUR)
    buzzUpdate();                                             // coupe le bip en cours (ÉCHO)

    if (AUTO_CYCLE) {
        if (phaseRun && now - phaseSince >= EFFECT_DURATION_MS) { phaseRun = false; phaseSince = now; }
        else if (!phaseRun && now - phaseSince >= PAUSE_MS) {
            curEff = (curEff + 1) % EFF_COUNT;
            initEffect(curEff);
            phaseRun = true; phaseSince = now;
        }
    }
    float gFade;
    if (!AUTO_CYCLE) gFade = 1;
    else if (!phaseRun) gFade = fmaxf(0, 1 - (float)(now - phaseSince) / fmaxf(1, PAUSE_MS) * 1.6f);
    else gFade = PAUSE_MS > 0 ? fminf(1, (float)(now - phaseSince) / 400.0f) : 1;

    renderEffect(curEff);
    for (int y = 0; y < PANEL_H; y++)
        for (int x = 0; x < PANEL_W; x++) {
            int i = (y * PANEL_W + x) * 3;
            matrix->drawPixelRGB888(x, y, (uint8_t)(fb[i] * gFade), (uint8_t)(fb[i + 1] * gFade), (uint8_t)(fb[i + 2] * gFade));
        }
    matrix->flipDMABuffer();   // requis avec double_buff
    delay(16);                  // ~60 fps
}
