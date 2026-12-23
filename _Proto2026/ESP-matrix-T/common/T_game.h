// ═══════════════════════════════════════════════════════════════════════════
//  T_game.h — totem "Maillon" : objet lumineux qui vibre, jouable sur TOUT le T
// ═══════════════════════════════════════════════════════════════════════════
//  Le T entier est un objet-lumiere ambre qui ONDULE : les parois du PIED
//  (verticales) ET celles de la BARRE (horizontales) ondulent en permanence.
//  Personne ne joue -> tout le T vibre seul (VEILLE). On touche la manette ->
//  l'avatar (rond + queue de maillons) apparait en bas et grimpe le pied en
//  sautant de paroi en paroi ; arrive au sommet il DEBOUCHE dans la barre et la
//  TRAVERSE (meme mecanique tournee a 90°) jusqu'a l'arrivee. Rien ne change de
//  nature : jouer ne fait qu'ajouter l'avatar et intensifier la vibration.
//
//  Palette monochrome CHAUDE (ambre/or) ; le score se lit dans l'AMPLITUDE de
//  l'onde (mieux tu joues, plus le totem vibre fort), pas en barres.
//
//  SOURCE UNIQUE : compiler.bat la recopie dans chaque dossier afficheur. Le
//  .ino definit AVANT l'include :  #define ROLE_MASTER 0/1  et  void put(...).
// ═══════════════════════════════════════════════════════════════════════════
#ifndef T_GAME_H
#define T_GAME_H
#include <Arduino.h>
#include <math.h>

// ─── Protocole radio (IDENTIQUE cote manette) ────────────────────────────────
#define GAME_MAGIC 0x5447
#define GAME_VER   3
#define RADIO_CHANNEL 1

#define B_JUMP    0x01           // SAUT
#define B_RESTART 0x02           // RECOMMENCER
#define B_BRAKE   0x04           // FREIN (pied) / aller a GAUCHE (barre)
#define B_BOOST   0x08           // POUSSEE (pied) / aller a DROITE (barre)
#define B_ANY     0x0F

typedef struct __attribute__((packed)) {
    uint16_t magic; uint8_t ver; uint8_t type; uint32_t seq; uint8_t buttons;
} InputPacket;

#define MAXLINK 16
typedef struct __attribute__((packed)) {
    uint16_t magic; uint8_t ver; uint8_t type;   // type 2 : etat
    uint32_t seq;
    uint8_t  phase;               // 0 veille, 1 pied, 2 gagne, 3 barre
    uint8_t  wallSide;            // pied: 0 gauche/1 droite ; barre: 0 haut/1 bas
    uint8_t  charge;
    uint8_t  linkCount;
    uint8_t  vibe;                // 0..255 amplitude (= score ressenti)
    int16_t  px, py;
    uint16_t score;
    uint32_t holdMask;            // prises : bits 0..4 pied, 8..12 barre
    uint8_t  lx[MAXLINK];
    uint8_t  ly[MAXLINK];
} StatePacket;

// ─── Geometrie du T ──────────────────────────────────────────────────────────
#define LOGW    128
#define LOGH    256
#define BAR_H   64
#define STEM_X0 32
#define STEM_X1 96
static inline bool inT(int x, int y) {
    if (x < 0 || x >= LOGW || y < 0 || y >= LOGH) return false;
    if (y < BAR_H) return true;
    return (x >= STEM_X0 && x < STEM_X1);
}

// ─── Reglages ────────────────────────────────────────────────────────────────
#define FACE_L    40.0f           // pied : paroi gauche (moyenne)
#define FACE_R    87.0f           // pied : paroi droite
#define BAR_TOP    8.0f           // barre : paroi haute (moyenne)
#define BAR_BOT   55.0f           // barre : paroi basse
#define BAR_FINISH_X 120.0f       // barre : arrivee (extremite droite)
#define BAR_START_X   8.0f        // barre : entree (extremite gauche)
#define PR        3.0f
#define FLOOR_Y   250.0f
#define TOP_Y     70.0f           // pied franchi -> on debouche dans la barre

#define SNAKE_A   4.0f
#define SNAKE_K   0.060f
#define SNAKE_S   0.055f
#define BREA_A    2.4f
#define BREA_K    0.090f
#define BREA_S    0.037f
#define IDLE_VIBE 0.50f
#define PLAY_VIBE 0.50f

// Bandes de lumiere qui traversent TOUT le T (fonction de y -> continu pied<->barre).
#define BAND_K   0.20f            // 1/espacement des bandes (~31 px)
#define BAND_S   0.09f            // vitesse de montee
#define BAND_AMP 0.60f            // eclat des cretes (x gVibe)
#define BAND_MIN 0.015f           // fond entre les bandes (quasi noir)

#define SLIDE        0.35f
#define CHARGE_RATE  0.040f
#define GRAVITY      0.17f
#define JUMP_VY_MIN  2.0f
#define JUMP_VY_MAX  3.9f
#define JUMP_VX      2.0f
#define CROSS_V      2.0f         // barre : vitesse de traversee verticale
#define VX_MIN       1.1f
#define VX_MAX       3.0f
#define PICKUP       5.0f

#define CHAIN_MIN    3
#define LINK_LEN     3.2f
#define CHAIN_GRAV   0.16f
#define CHAIN_DAMP   0.86f

#define BEAT_FRAMES  30.0f
#define TIME_BONUS_MAX 30
#define TIME_PEN_PER_S 1.0f
#define IDLE_TIMEOUT 12000UL
#define WIN_HOLD     4500UL

#define PHASE_IDLE 0
#define PHASE_PLAY 1              // montee du pied
#define PHASE_WIN  2
#define PHASE_BAR  3              // traversee de la barre

// ─── Prises ──────────────────────────────────────────────────────────────────
struct Hold { uint8_t sideOrY; uint8_t pos; uint8_t val; };
// Pied : sideOrY = mur (0/1), pos = y.
static const Hold HOLDS[] = { {0,214,2},{1,178,2},{0,142,3},{1,108,3},{0,82,4} };
#define NHOLDS ((int)(sizeof(HOLDS) / sizeof(HOLDS[0])))
// Barre : sideOrY = paroi (0 haut/1 bas), pos = x.  x=64 (haut) = au-dessus de
// l'ouverture du pied : tentant mais risque.
static const Hold BHOLDS[] = { {0,24,2},{1,52,3},{0,64,5},{1,92,3},{0,108,2} };
#define NBHOLDS ((int)(sizeof(BHOLDS) / sizeof(BHOLDS[0])))
#define BAR_BIT(i) (1u << (8 + (i)))

// ─── Etat ────────────────────────────────────────────────────────────────────
static float    pX, pY, vX, vY;
static uint8_t  wallSide;
static bool     onWall;
static float    charge;
static uint8_t  phase = PHASE_IDLE;
static uint32_t holdMask;
static uint16_t score;
static int      maxScore = 1;
static uint32_t startMs, endMs, phaseSince, lastInputMs;
static float    chX[MAXLINK], chY[MAXLINK], chPX[MAXLINK], chPY[MAXLINK];
static int      linkCount = CHAIN_MIN;
static uint32_t frame;
static float    vibe = IDLE_VIBE, vibeKick = 0, gVibe = IDLE_VIBE;
static int      progDir = 1;      // barre : sens de progression (maitre)

void put(int x, int y, uint8_t r, uint8_t g, uint8_t b);

// ─── Palette MONOCHROME (une seule teinte, seule la luminosite varie) ────────
//  Ton par defaut : ambre. Pour une autre teinte unique, ne changer QUE ces
//  trois ratios (blanc = 1,1,1 ; cyan = 0.10,0.80,1 ; vert = 0.15,1,0.25).
#define MONO_R 1.00f
#define MONO_G 0.60f
#define MONO_B 0.18f
static inline float clampf(float v, float a, float b) { return v < a ? a : (v > b ? b : v); }
static inline void warm(float I, float hot, uint8_t &r, uint8_t &g, uint8_t &b) {
    I = clampf(I, 0, 1);
    hot = clampf(hot, 0, 1) * 0.22f;              // leger blanchiment de l'avatar, discret
    r = (uint8_t)(I * (MONO_R + (1 - MONO_R) * hot) * 255);
    g = (uint8_t)(I * (MONO_G + (1 - MONO_G) * hot) * 255);
    b = (uint8_t)(I * (MONO_B + (1 - MONO_B) * hot) * 255);
}

// ─── L'onde : parois du pied (verticales) et de la barre (horizontales) ──────
static inline float wallFace(int side, float y) {     // pied : renvoie x
    float shift = SNAKE_A * gVibe * sinf(y * SNAKE_K + frame * SNAKE_S);
    float br    = BREA_A  * gVibe * sinf(y * BREA_K  + frame * BREA_S + 1.3f);
    return side ? (FACE_R + shift + br) : (FACE_L + shift - br);
}
static inline float barFace(int side, float x) {       // barre : renvoie y
    float shift = SNAKE_A * gVibe * sinf(x * SNAKE_K + frame * SNAKE_S);
    float br    = BREA_A  * gVibe * sinf(x * BREA_K  + frame * BREA_S + 1.3f);
    return side ? (BAR_BOT + shift + br) : (BAR_TOP + shift - br);
}

// ─── Rendu lumineux ──────────────────────────────────────────────────────────
static void disc(float cx, float cy, float rad, float I, float hot) {
    uint8_t br, bg, bb; warm(I, hot, br, bg, bb);
    int x0 = (int)floorf(cx - rad), x1 = (int)ceilf(cx + rad);
    int y0 = (int)floorf(cy - rad), y1 = (int)ceilf(cy + rad);
    for (int y = y0; y <= y1; y++)
        for (int x = x0; x <= x1; x++) {
            float dx = x - cx, dy = y - cy, d = sqrtf(dx * dx + dy * dy);
            float k = 1.0f - d / rad; if (k <= 0) continue; k *= k;
            put(x, y, (uint8_t)(br * k), (uint8_t)(bg * k), (uint8_t)(bb * k));
        }
}
static void glow(float cx, float cy, float rad, float I, float hot) {
    disc(cx, cy, rad, I * 0.30f, hot); disc(cx, cy, rad * 0.45f, I, hot);
}

// Bandes lumineuses montant tout le T : UN seul motif continu (fonction de y).
static void drawBands() {
    for (int y = 0; y < LOGH; y++) {
        float ph = (LOGH - y) * BAND_K - frame * BAND_S;
        float c = 0.5f + 0.5f * sinf(ph);
        float I = BAND_MIN + BAND_AMP * gVibe * c * c * c;   // c^3 : cretes fines sur fond noir
        if (I <= 0.012f) continue;
        uint8_t r, g, b; warm(I, 0.0f, r, g, b);
        if (y >= BAR_H) {                                     // pied : sur la largeur du couloir
            int xa = (int)ceilf(wallFace(0, y)) + 1, xb = (int)floorf(wallFace(1, y)) - 1;
            for (int x = xa; x <= xb; x++) put(x, y, r, g, b);
        } else if (y > BAR_TOP + 1 && y < BAR_BOT - 1) {      // barre : pleine largeur
            for (int x = 1; x < LOGW - 1; x++) put(x, y, r, g, b);
        }
    }
}

static void drawWalls() {
    // Pied : deux parois verticales (clippees a la region du pied par put()).
    for (int y = BAR_H; y < LOGH; y++) {
        float shimmer = 0.5f + 0.5f * sinf(y * 0.30f - frame * 0.20f);
        float I = 0.18f + 0.55f * gVibe * (0.6f + 0.4f * shimmer);
        float lf = wallFace(0, y), rf = wallFace(1, y);
        for (int s = 0; s < 2; s++) {
            float fx = s ? rf : lf;
            for (int x = (int)floorf(fx - 2.5f); x <= (int)ceilf(fx + 2.5f); x++) {
                float k = 1.0f - fabsf(x - fx) / 2.8f; if (k <= 0) continue; k *= k;
                uint8_t r, g, b; warm(I * k, 0.0f, r, g, b); put(x, y, r, g, b);
            }
        }
    }
    // Barre : paroi haute (pleine) + paroi basse (ouverture centrale = le pied).
    for (int x = 0; x < LOGW; x++) {
        float shimmer = 0.5f + 0.5f * sinf(x * 0.30f - frame * 0.20f);
        float I = 0.18f + 0.55f * gVibe * (0.6f + 0.4f * shimmer);
        float tf = barFace(0, x), bf = barFace(1, x);
        // Ouverture de la paroi basse alignee sur le couloir du pied (continuite).
        float lf64 = wallFace(0, 64), rf64 = wallFace(1, 64);
        bool botOpen = (x > lf64 && x < rf64);
        for (int side = 0; side < 2; side++) {
            if (side == 1 && botOpen) continue;
            float fy = side ? bf : tf;
            for (int y = (int)floorf(fy - 2.5f); y <= (int)ceilf(fy + 2.5f); y++) {
                float k = 1.0f - fabsf(y - fy) / 2.8f; if (k <= 0) continue; k *= k;
                uint8_t r, g, b; warm(I * k, 0.0f, r, g, b); put(x, y, r, g, b);
            }
        }
    }
}

static void drawMotes() {
    float span = LOGH - BAR_H;
    for (int i = 0; i < 6; i++) {
        float y = BAR_H + fmodf(i * 41.0f + frame * 0.25f, span);
        float x = 0.5f * (wallFace(0, y) + wallFace(1, y)) + 9.0f * sinf(y * 0.05f + i);
        disc(x, y, 1.6f, 0.10f + 0.06f * sinf(frame * 0.05f + i), 0.2f);
    }
}

static float holdX(const Hold &h) { return wallFace(h.sideOrY, h.pos) + (h.sideOrY ? -(PR + 1) : (PR + 1)); }
static float bholdY(const Hold &h) { return barFace(h.sideOrY, h.pos) + (h.sideOrY ? -(PR + 1) : (PR + 1)); }

static void drawHolds() {
    for (int i = 0; i < NHOLDS; i++) {
        if (holdMask & (1u << i)) continue;
        float p = 0.55f + 0.45f * sinf(frame / 8.0f + i);
        glow(holdX(HOLDS[i]), HOLDS[i].pos, 2.2f + 0.10f * HOLDS[i].val, 0.7f * p, 0.35f);
    }
}
static void drawBHolds() {
    for (int i = 0; i < NBHOLDS; i++) {
        if (holdMask & BAR_BIT(i)) continue;
        float p = 0.55f + 0.45f * sinf(frame / 8.0f + i);
        glow(BHOLDS[i].pos, bholdY(BHOLDS[i]), 2.2f + 0.10f * BHOLDS[i].val, 0.7f * p, 0.35f);
    }
}

static void drawChain() {
    for (int i = linkCount - 1; i >= 1; i--) {
        float f = (float)i / linkCount;
        disc(chX[i], chY[i], 2.4f - 1.6f * f, (0.85f - 0.5f * f), 0.15f);
    }
}
static void drawPlayer() {
    float sf = clampf((float)score / maxScore, 0, 1);
    glow(pX, pY, 5.0f + 1.5f * charge, 1.0f, 0.55f + 0.4f * sf);
    int seg = (int)(charge * 16);
    for (int s = 0; s < seg; s++) {
        float a = -1.5708f + s / 16.0f * 6.2831853f;
        put((int)roundf(pX + cosf(a) * 6.5f), (int)roundf(pY + sinf(a) * 6.5f), 180, 130, 40);
    }
}
static void drawBeacon() {   // arrivees de la barre : les DEUX extremites
    float beat = 0.5f + 0.5f * sinf(frame / BEAT_FRAMES * 6.2831853f);
    float I = (0.4f + 0.4f * beat) * (0.5f + 0.5f * gVibe);
    glow(2, 32, 6.0f + 3.0f * beat, I, 0.4f);
    glow(LOGW - 2, 32, 6.0f + 3.0f * beat, I, 0.4f);
}

static void drawScene() {
    drawBands();      // fond : bandes qui traversent tout le T (motif continu)
    drawWalls();      // par-dessus : contour du couloir (plus vif, pour le jeu)
    drawMotes();
    if (phase != PHASE_IDLE) {
        if (phase == PHASE_BAR || phase == PHASE_WIN) drawBHolds();
        else drawHolds();
        drawChain(); drawPlayer();
    }
    drawBeacon();
    if (phase == PHASE_WIN) glow(pX, pY, 8.0f, 1.0f, 0.9f);
}

// ─── Physique + machine a etats (MAITRE) ─────────────────────────────────────
#if ROLE_MASTER
static void chainReset() { for (int i = 0; i < MAXLINK; i++) { chX[i] = chPX[i] = pX; chY[i] = chPY[i] = pY; } }
static void chainStep() {
    chX[0] = pX; chY[0] = pY; chPX[0] = pX; chPY[0] = pY;
    for (int i = 1; i < linkCount; i++) {
        float ox = chX[i], oy = chY[i];
        chX[i] += (chX[i] - chPX[i]) * CHAIN_DAMP;
        chY[i] += (chY[i] - chPY[i]) * CHAIN_DAMP + CHAIN_GRAV;
        chPX[i] = ox; chPY[i] = oy;
    }
    for (int pass = 0; pass < 2; pass++)
        for (int i = 1; i < linkCount; i++) {
            float dx = chX[i] - chX[i - 1], dy = chY[i] - chY[i - 1];
            float d = sqrtf(dx * dx + dy * dy) + 1e-3f, diff = (d - LINK_LEN) / d;
            chX[i] -= dx * diff; chY[i] -= dy * diff;
        }
}
static void computeMax() { maxScore = TIME_BONUS_MAX; for (int i = 0; i < NHOLDS; i++) maxScore += HOLDS[i].val; for (int i = 0; i < NBHOLDS; i++) maxScore += BHOLDS[i].val; }

static void startPlay(uint32_t nowMs) {
    pX = wallFace(0, FLOOR_Y) + PR; pY = FLOOR_Y; vX = vY = 0;
    onWall = true; wallSide = 0; charge = 0;
    holdMask = 0; score = 0; linkCount = CHAIN_MIN;
    phase = PHASE_PLAY; phaseSince = startMs = lastInputMs = nowMs;
    computeMax(); chainReset();
}
static void toIdle(uint32_t nowMs) { phase = PHASE_IDLE; phaseSince = nowMs; }
static void enterBar(uint32_t nowMs) {   // le pied est franchi : on debouche EN CONTINU
    phase = PHASE_BAR; phaseSince = nowMs;
    pX = clampf(pX, FACE_L + PR, FACE_R - PR);   // on sort la ou on est (centre du pied)
    wallSide = 1; onWall = true; charge = 0;     // sur la paroi BASSE de la barre (bouche du puits)
    pY = barFace(1, pX) - PR;
    progDir = (vX >= 0) ? 1 : -1;                // continuite du mouvement (elan conserve)
    vX = vY = 0; vibeKick += 0.25f;
}
static void doWin(uint32_t nowMs) {
    phase = PHASE_WIN; phaseSince = endMs = nowMs;
    float sec = (endMs - startMs) / 1000.0f;
    int bonus = (int)(TIME_BONUS_MAX - sec * TIME_PEN_PER_S); if (bonus < 0) bonus = 0;
    int tot = score + bonus; score = (uint16_t)(tot > 65535 ? 65535 : tot);
}

static void addLink() { if (linkCount < MAXLINK) linkCount++; }
static void doJump() {                        // pied
    onWall = false; vY = -(JUMP_VY_MIN + (JUMP_VY_MAX - JUMP_VY_MIN) * charge);
    vX = (wallSide == 0) ? JUMP_VX : -JUMP_VX; charge = 0; vibeKick += 0.12f;
}
static void land(uint8_t side) { onWall = true; wallSide = side; vX = vY = 0; charge = 0; pX = wallFace(side, pY) + (side ? -PR : PR); }
static void doBarJump() {                     // barre : saut vers la paroi opposee
    onWall = false; vY = (wallSide == 0) ? CROSS_V : -CROSS_V;   // haut->bas / bas->haut
    vX = progDir * (VX_MIN + (VX_MAX - VX_MIN) * charge);        // progression ∝ rythme
    charge = 0; vibeKick += 0.12f;
}
static void barLand(uint8_t side) { onWall = true; wallSide = side; vX = vY = 0; charge = 0; pY = barFace(side, pX) + (side ? -PR : PR); }

static void checkHolds() {
    for (int i = 0; i < NHOLDS; i++) {
        if (holdMask & (1u << i)) continue;
        float dx = pX - holdX(HOLDS[i]), dy = pY - HOLDS[i].pos;
        if (dx * dx + dy * dy <= PICKUP * PICKUP) { holdMask |= (1u << i); score += HOLDS[i].val; addLink(); vibeKick += 0.20f; }
    }
}
static void checkBHolds() {
    for (int i = 0; i < NBHOLDS; i++) {
        if (holdMask & BAR_BIT(i)) continue;
        float dx = pX - BHOLDS[i].pos, dy = pY - bholdY(BHOLDS[i]);
        if (dx * dx + dy * dy <= PICKUP * PICKUP) { holdMask |= BAR_BIT(i); score += BHOLDS[i].val; addLink(); vibeKick += 0.20f; }
    }
}

static void updateVibe() {
    float target = IDLE_VIBE, sf = clampf((float)score / maxScore, 0, 1);
    if (phase == PHASE_PLAY) { float c = clampf((FLOOR_Y - pY) / (FLOOR_Y - TOP_Y), 0, 1); target = IDLE_VIBE + PLAY_VIBE * (0.5f * sf + 0.5f * c); }
    else if (phase == PHASE_BAR) { float p = clampf(pX / BAR_FINISH_X, 0, 1); target = IDLE_VIBE + PLAY_VIBE * (0.5f * sf + 0.5f * (0.7f + 0.3f * p)); }
    else if (phase == PHASE_WIN) target = 1.0f;
    vibeKick *= 0.90f;
    vibe += (target - vibe) * 0.06f;
    gVibe = clampf(vibe + vibeKick, 0, 1);
}

static void gamePhysics(uint8_t btn, uint8_t prev, uint32_t nowMs) {
    bool jumpEdge = (btn & B_JUMP) && !(prev & B_JUMP);
    if (btn & B_ANY) lastInputMs = nowMs;

    if (phase == PHASE_IDLE) {
        if (btn & B_ANY) startPlay(nowMs);
    } else if (phase == PHASE_WIN) {
        if (btn & B_RESTART) startPlay(nowMs);
        else if (nowMs - phaseSince > WIN_HOLD) toIdle(nowMs);
    } else if (phase == PHASE_PLAY) {                 // ── montee du pied ──
        if (btn & B_RESTART) startPlay(nowMs);
        else if (nowMs - lastInputMs > IDLE_TIMEOUT) toIdle(nowMs);
        else if (onWall) {
            charge += CHARGE_RATE; if (charge > 1) charge = 1;
            pY += SLIDE; if (pY > FLOOR_Y) pY = FLOOR_Y;
            pX = wallFace(wallSide, pY) + (wallSide ? -PR : PR);
            if (jumpEdge) doJump();
        } else {
            vY += GRAVITY;
            if (btn & B_BRAKE) vX *= 0.93f;
            if (btn & B_BOOST) vX *= 1.07f;
            float s = (vX < 0) ? -1 : 1; vX = s * clampf(fabsf(vX), VX_MIN, VX_MAX);
            pX += vX; pY += vY;
            checkHolds();
            float lf = wallFace(0, pY) + PR, rf = wallFace(1, pY) - PR;
            if (vX < 0 && pX <= lf) land(0);
            else if (vX > 0 && pX >= rf) land(1);
            if (pY > FLOOR_Y) { pY = FLOOR_Y; land(pX < 64 ? 0 : 1); }
            if (pY <= TOP_Y) enterBar(nowMs);          // sommet franchi -> barre
        }
    } else {                                           // ── traversee de la barre ──
        if (btn & B_RESTART) startPlay(nowMs);
        else if (nowMs - lastInputMs > IDLE_TIMEOUT) toIdle(nowMs);
        else {
            if (btn & B_BRAKE) progDir = -1;           // choisir le sens
            if (btn & B_BOOST) progDir = 1;
            if (onWall) {
                charge += CHARGE_RATE; if (charge > 1) charge = 1;
                pX += -progDir * SLIDE;                // glisse a rebours (leger)
                pX = clampf(pX, 2, LOGW - 2);
                pY = barFace(wallSide, pX) + (wallSide ? -PR : PR);
                if (jumpEdge) doBarJump();
            } else {
                vX *= 0.985f;
                pX += vX; pY += vY;
                pX = clampf(pX, 2, LOGW - 2);
                checkBHolds();
                float tf = barFace(0, pX) + PR, bf = barFace(1, pX) - PR;
                if (vY < 0 && pY <= tf) barLand(0);
                else if (vY > 0 && pY >= bf) barLand(1);
                if (pX <= 4 || pX >= LOGW - 4) doWin(nowMs);   // arrivee = l'une OU l'autre extremite
            }
        }
    }
    updateVibe();
    chainStep();
    frame++;
}

static void packState(StatePacket &s, uint32_t seq) {
    s.magic = GAME_MAGIC; s.ver = GAME_VER; s.type = 2; s.seq = seq;
    s.phase = phase; s.wallSide = wallSide; s.charge = (uint8_t)clampf(charge * 255, 0, 255);
    s.linkCount = (uint8_t)linkCount; s.vibe = (uint8_t)clampf(gVibe * 255, 0, 255);
    s.px = (int16_t)lroundf(pX); s.py = (int16_t)lroundf(pY);
    s.score = score; s.holdMask = holdMask;
    for (int i = 0; i < MAXLINK; i++) { s.lx[i] = (uint8_t)clampf(chX[i], 0, 127); s.ly[i] = (uint8_t)clampf(chY[i], 0, 255); }
}
#endif  // ROLE_MASTER

// ─── Application de l'etat (ESCLAVE) ─────────────────────────────────────────
static void applyState(const StatePacket &s) {
    phase = s.phase; wallSide = s.wallSide; charge = s.charge / 255.0f;
    linkCount = s.linkCount; gVibe = s.vibe / 255.0f;
    pX = s.px; pY = s.py; score = s.score; holdMask = s.holdMask; frame = s.seq;
    if (maxScore < 2) { maxScore = TIME_BONUS_MAX; for (int i = 0; i < NHOLDS; i++) maxScore += HOLDS[i].val; for (int i = 0; i < NBHOLDS; i++) maxScore += BHOLDS[i].val; }
    for (int i = 0; i < MAXLINK; i++) { chX[i] = s.lx[i]; chY[i] = s.ly[i]; }
}

#endif  // T_GAME_H
