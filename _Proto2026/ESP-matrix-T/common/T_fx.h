// ═══════════════════════════════════════════════════════════════════════════
//  T_fx.h — totem : ambiance crepuscule + feuilles + 2 jeux + effets VJ
// ═══════════════════════════════════════════════════════════════════════════
//  Repere PIECE : V 0(bas pied)..255(haut barre), H 0..127 (pied 32..95).
//  Fond : lumiere crepuscule (jaune->rouge) + feuilles vert->marron + cometes
//  ambre montantes SUR TOUTE LA LARGEUR (1/4 rouges = accrochables).
//  Jeu 1 (MODE_COMET) : balle physique (glisse, saute, rebondit sur les bords).
//  Jeu 2 (MODE_STACK) : stacker 4px ; le morceau coupe s'ESTOMPE ; jet "VJ" a
//  chaque pose, avec 4 types alternes (points / feuilles / flocons / oiseaux).
//  Bascule : pin25. Score gros/gras en filigrane (clignote en fin).
// ═══════════════════════════════════════════════════════════════════════════
#ifndef T_FX_H
#define T_FX_H
#include <Arduino.h>
#include <math.h>

#define VMAX 256
#define STEM_V 192
#define STEM_H0 32
#define STEM_H1 96
#define NP 56
#define RED_EVERY 4
#define FX_SEED 20260904UL
#define FX_SPEED 0.9f
#define MONO_R 1.00f
#define MONO_G 0.60f
#define MONO_B 0.18f

#define PLAT_TH 4
#define PLAT_I  0.26f          // plateforme posee (plus sombre)
#define PLAT_MI 0.34f          // plateforme mobile

#define G1_GRAV   0.13f
#define G1_JVY    3.1f
#define G1_JVX    1.7f
#define G1_SLIDE  0.5f
#define G1_CATCH  4.5f
#define G1_CHARGE 0.045f

#define NLEAF 30

#define IN_MAGIC 0x5447
#define IN_VER   3
#define B_JUMP 0x01
#define B_MODE 0x02
#define B_DUO  0x04
#define B_P2   0x08

typedef struct __attribute__((packed)) {
    uint16_t magic; uint8_t ver; uint8_t type; uint32_t seq; uint8_t buttons;
} InputPacket;

#define MODE_COMET 0
#define MODE_STACK 1
#define FX_MAGIC 0x4658
#define EVR 8
typedef struct __attribute__((packed)) { uint8_t level, xstart, width, flags, mx, mw; } LockEv;
typedef struct __attribute__((packed)) {
    uint16_t magic; uint8_t ver; uint8_t type;
    uint32_t frame; uint8_t mode;
    int16_t avV, avH; uint8_t avCharge;
    uint8_t towerTop; uint8_t curW;
    uint16_t score; uint8_t over; uint8_t idle;
    uint16_t lastEvId; LockEv ev[EVR];
} FXState;

static uint32_t frame = 0;
static uint8_t  mode = MODE_COMET;
static uint16_t score = 0;
static uint8_t  over = 0;
static int      overTimer = 0;
static uint32_t lastInputMs = 0;
static uint8_t  idle = 1;          // au boot : effet simple (veille), un appui reveille

struct Comet { float pos0; float spd; int lane; int len; float amp; bool red; };
static Comet CM[NP];
static float cometV[NP];

static float ballV = 8, ballH = 64, bvV = 0, bvH = 0, charge = 0;
static int   latched = -1, onEdge = 0, jumpCd = 0;
static bool  avInit = false;

struct Leaf { float baseH, phase, fallSpd, swayAmp, swayFreq, phase2; };
static Leaf LF[NLEAF];

static uint8_t twX[VMAX], twW[VMAX];
static int     towerTop = 0;
static float   curW = 40;
static uint16_t evId = 0, evApplied = 0;
static LockEv   evRing[EVR]; static int evHead = 0;

// Bursts VJ (4 types)
#define NPART 120
struct Part { float V0, H0, vV, vH; uint32_t f0; bool on; uint8_t type; };
static Part PT[NPART]; static int ptHead = 0; static uint32_t lcg = 1;

// Morceaux de plateforme coupes, en fondu
#define NFADE 8
struct Fade { uint8_t level, x0, w; uint32_t f0; bool on; };
static Fade FD[NFADE]; static int fdHead = 0;

void plotRoom(int V, int H, uint8_t r, uint8_t g, uint8_t b);
static inline float clampf(float v, float a, float b){ return v<a?a:(v>b?b:v); }
static inline void amber(float I, uint8_t &r, uint8_t &g, uint8_t &b){
    I=clampf(I,0,1); r=(uint8_t)(I*MONO_R*255); g=(uint8_t)(I*MONO_G*255); b=(uint8_t)(I*MONO_B*255);
}
static inline float lrnd(){ lcg = lcg*1664525u + 1013904223u; return (lcg >> 8) / 16777216.0f; }
static inline void regionH(float V, int &hmin, int &hmax){ if (V >= STEM_V) { hmin = 0; hmax = 127; } else { hmin = STEM_H0; hmax = STEM_H1 - 1; } }

static void fxInitField() {
    randomSeed(FX_SEED);
    for (int i = 0; i < NP; i++) {
        CM[i].lane = random(128);                       // toute la largeur (barre pleine)
        CM[i].pos0 = random(VMAX);
        CM[i].spd  = FX_SPEED * (0.45f + 0.9f * (random(1000) / 1000.0f));
        CM[i].len  = 8 + random(16);
        CM[i].amp  = 0.5f + 0.5f * (random(1000) / 1000.0f);
        CM[i].red  = (i % RED_EVERY == 0);
    }
    for (int i = 0; i < NLEAF; i++) {
        LF[i].baseH   = random(128);
        LF[i].phase   = random(VMAX);
        LF[i].fallSpd = 0.25f + 0.35f * (random(1000) / 1000.0f);
        LF[i].swayAmp = 4 + random(9);
        LF[i].swayFreq= 0.03f + 0.05f * (random(1000) / 1000.0f);
        LF[i].phase2  = random(628) / 100.0f;
    }
}
static void fieldHeads(uint32_t t) { for (int i = 0; i < NP; i++) cometV[i] = fmodf(CM[i].pos0 + CM[i].spd * t, VMAX); }

static void drawLeaves() {
    for (int i = 0; i < NLEAF; i++) {
        Leaf &l = LF[i];
        float v = VMAX - 1 - fmodf(l.fallSpd * frame + l.phase, VMAX);
        float h = l.baseH + l.swayAmp * sinf(frame * l.swayFreq + l.phase2);
        float prog = clampf(1.0f - v / 255.0f, 0, 1);
        float tw = 0.55f + 0.45f * sinf(frame * 0.18f + i);
        uint8_t r = (uint8_t)((70*(1-prog) + 120*prog) * tw), g = (uint8_t)((175*(1-prog) + 65*prog) * tw), b = (uint8_t)((40*(1-prog) + 20*prog) * tw);
        plotRoom((int)v, (int)h, r, g, b);
        int dh = (sinf(frame * l.swayFreq + l.phase2) > 0) ? 1 : -1;
        plotRoom((int)v, (int)h + dh, r/2, g/2, b/2);
    }
}
static void drawField() {
    for (int i = 0; i < NP; i++) {
        Comet &c = CM[i];
        for (int k = 0; k < c.len; k++) {
            float f = 1.0f - (float)k / c.len;
            float V = cometV[i] - k; V = fmodf(V, VMAX); if (V < 0) V += VMAX;
            float I = c.amp * f * f; uint8_t r, g, b;
            if (c.red) { r = (uint8_t)(clampf(I,0,1)*255); g = (uint8_t)(I*40); b = (uint8_t)(I*25); }
            else amber(I, r, g, b);
            plotRoom((int)V, c.lane, r, g, b);
        }
    }
}
static void drawAvatar() {
    for (int dv = -2; dv <= 2; dv++)
        for (int dh = -2; dh <= 2; dh++) {
            if (dv*dv + dh*dh > 5) continue;
            plotRoom((int)ballV + dv, (int)ballH + dh, 255, 235, 205);
        }
    int seg = (int)(charge * 12);
    for (int s = 0; s < seg; s++) { float a = s / 12.0f * 6.2831853f; plotRoom((int)(ballV + sinf(a)*4), (int)(ballH + cosf(a)*4), 200, 150, 70); }
}
static void drawStack() {
    for (int v = 0; v < VMAX; v++) {
        if (!twW[v]) continue; uint8_t r, g, b; amber(PLAT_I, r, g, b);
        for (int th = 0; th < PLAT_TH; th++) for (int h = twX[v]; h < twX[v] + twW[v]; h++) plotRoom(v + th, h, r, g, b);
    }
    float span = 128.0f - curW; if (span < 1) span = 1;
    float p = fmodf(frame * 1.6f, 2 * span); float x0 = (p < span) ? p : (2 * span - p);
    uint8_t r, g, b; amber(PLAT_MI, r, g, b);
    for (int th = 0; th < PLAT_TH; th++) for (int h = (int)x0; h < (int)x0 + (int)curW; h++) plotRoom(towerTop + th, h, r, g, b);
}
static void drawFades() {
    for (int i = 0; i < NFADE; i++) {
        Fade &f = FD[i]; if (!f.on) continue;
        float life = 1.0f - (float)(frame - f.f0) / 28.0f;
        if (life <= 0) { f.on = false; continue; }
        uint8_t r, g, b; amber(PLAT_I * life, r, g, b);
        for (int th = 0; th < PLAT_TH; th++) for (int h = f.x0; h < f.x0 + f.w; h++) plotRoom(f.level + th, h, r, g, b);
    }
}
static void drawParts() {
    for (int i = 0; i < NPART; i++) {
        Part &p = PT[i]; if (!p.on) continue;
        float age = (float)(frame - p.f0), life = 1.0f - age * 0.017f;
        if (life <= 0) { p.on = false; continue; }
        float Vf = p.V0 + p.vV * age, Hf = p.H0 + p.vH * age;
        if (Vf >= VMAX) { p.on = false; continue; }
        int V = (int)Vf, H = (int)Hf;
        switch (p.type) {
            case 1: {   // feuille vert->marron
                float pr = clampf(age / 40.0f, 0, 1);
                uint8_t r=(uint8_t)((80*(1-pr)+120*pr)*life), g=(uint8_t)((185*(1-pr)+70*pr)*life), b=(uint8_t)((45*(1-pr)+20*pr)*life);
                plotRoom(V, H, r, g, b); plotRoom(V, H+1, r/2, g/2, b/2); break; }
            case 2: {   // flocon blanc scintillant (croix)
                float tw = 0.6f + 0.4f * sinf(frame*0.5f + p.f0); uint8_t w=(uint8_t)(life*tw*255);
                plotRoom(V,H,w,w,w); plotRoom(V+1,H,w/2,w/2,w/2); plotRoom(V-1,H,w/2,w/2,w/2); plotRoom(V,H+1,w/2,w/2,w/2); plotRoom(V,H-1,w/2,w/2,w/2); break; }
            case 3: {   // oiseau (chevron)
                uint8_t r=(uint8_t)(life*235), g=(uint8_t)(life*205), b=(uint8_t)(life*155);
                plotRoom(V,H,r,g,b); plotRoom(V-1,H-1,r,g,b); plotRoom(V-1,H+1,r,g,b); break; }
            default: {  // points eclatants
                uint8_t r=(uint8_t)(life*255), g=(uint8_t)(life*230), b=(uint8_t)(life*175);
                plotRoom(V,H,r,g,b); plotRoom(V+1,H,r/2,g/2,b/2); plotRoom(V,H+1,r/2,g/2,b/2); break; }
        }
    }
}

static const uint8_t FONT[10][5] = {
    {7,5,5,5,7},{2,6,2,2,7},{7,1,7,4,7},{7,1,7,1,7},{5,5,7,1,1},
    {7,4,7,1,7},{7,4,7,5,7},{7,1,2,2,2},{7,5,7,5,7},{7,5,7,1,7},
};
#define SCORE_S 3
static void drawDigit(int baseV, int baseH, int d, uint8_t r, uint8_t g, uint8_t b) {
    for (int rr = 0; rr < 5; rr++) {
        uint8_t row = FONT[d][rr];
        for (int cc = 0; cc < 3; cc++)
            if (row & (1 << (2 - cc)))
                for (int sv = 0; sv < SCORE_S; sv++) for (int sh = 0; sh < SCORE_S; sh++)
                    plotRoom(baseV + (4 - rr) * SCORE_S + sv, baseH + cc * SCORE_S + sh, r, g, b);
    }
}
static void drawScore() {
    float I = 0.16f;
    if (over) I = ((frame / 8) % 2) ? 0.9f : 0.0f;
    if (I <= 0.01f) return;
    uint8_t r, g, b; amber(I, r, g, b);
    char buf[6]; int n = snprintf(buf, sizeof(buf), "%u", (unsigned)score);
    int dw = 3 * SCORE_S, step = dw + SCORE_S, totalW = n * step - SCORE_S;
    int baseH = 64 - totalW / 2, baseV = 255 - (5 * SCORE_S) - 2;
    for (int i = 0; i < n; i++) drawDigit(baseV, baseH + i * step, buf[i] - '0', r, g, b);
}

static void drawScene() {
    drawField();
    drawLeaves();
    if (!idle) {                       // veille = effet simple (fond seul), sans jeu
        if (mode == MODE_COMET) drawAvatar();
        else { drawStack(); drawFades(); }
        drawParts();
        drawScore();
    }
}

static void spawnBurst(int V, int H, uint32_t seed, int n, uint8_t type) {
    lcg = seed ? seed : 1;
    for (int i = 0; i < n; i++) {
        Part &p = PT[ptHead]; ptHead = (ptHead + 1) % NPART;
        p.V0 = V; p.H0 = H + (lrnd()*2 - 1) * 6; p.vV = 1.6f + lrnd() * 3.0f; p.vH = (lrnd()*2 - 1) * 0.5f;
        p.f0 = frame; p.on = true; p.type = type;
    }
}
static void spawnFade(uint8_t level, int x0, int w) {
    if (w <= 0) return;
    Fade &f = FD[fdHead]; fdHead = (fdHead + 1) % NFADE;
    f.level = level; f.x0 = (uint8_t)x0; f.w = (uint8_t)w; f.f0 = frame; f.on = true;
}
static void applyLock(const LockEv &e) {
    if (e.flags & 1) { for (int v = 0; v < VMAX; v++) twW[v] = 0; towerTop = e.level; curW = e.width; return; }
    if (e.level < VMAX) { twX[e.level] = e.xstart; twW[e.level] = e.width; }
    towerTop = e.level + PLAT_TH; curW = e.width;
    // morceaux coupes -> fondu
    if (e.mw > 0) {
        spawnFade(e.level, e.mx, e.xstart - e.mx);                          // partie gauche coupee
        spawnFade(e.level, e.xstart + e.width, (e.mx + e.mw) - (e.xstart + e.width)); // partie droite
    }
    // jet VJ, type alterne par pose
    uint8_t type = (uint8_t)((e.level / PLAT_TH) & 3);
    uint32_t seed = (uint32_t)(e.level*73856093u) ^ (uint32_t)(e.xstart*19349663u) ^ (uint32_t)(e.width*83492791u);
    spawnBurst(e.level, e.xstart + e.width / 2, seed, 16, type);
}

#if ROLE_MASTER
static void pushEv(uint8_t level, uint8_t xstart, uint8_t width, uint8_t flags, uint8_t mx, uint8_t mw) {
    LockEv e = { level, xstart, width, flags, mx, mw };
    evId++; evRing[evHead] = e; evHead = (evHead + 1) % EVR; applyLock(e);
}
static void stackReset() { pushEv(4, 44, 40, 1, 0, 0); score = 0; over = 0; overTimer = 0; }

static int nearestRedAbove(float fromV, float fromH) {
    int best = -1; float bestD = 1e9f;
    for (int i = 0; i < NP; i++) {
        if (!CM[i].red) continue;
        float dV = cometV[i] - fromV; if (dV < 2 || dV > 90) continue;
        float d = dV + fabsf(CM[i].lane - fromH) * 0.5f;
        if (d < bestD) { bestD = d; best = i; }
    }
    return best;
}
static void resetBall() {
    int best = -1; float bv = 1e9f;
    for (int i = 0; i < NP; i++) if (CM[i].red && cometV[i] < bv) { bv = cometV[i]; best = i; }
    latched = best; onEdge = 0; charge = 0; bvV = bvH = 0; jumpCd = 0;
    if (best >= 0) { ballV = cometV[best]; ballH = CM[best].lane; } else { ballV = 6; ballH = 64; }
}
static void impulse(float towardH) {
    bvV = G1_JVY * (0.6f + 0.4f * charge);
    bvH = clampf((towardH - ballH) * 0.15f, -G1_JVX, G1_JVX);
    latched = -1; onEdge = 0; charge = 0; jumpCd = 7;
}
static void masterUpdate(uint8_t btn, uint8_t prev, uint32_t nowMs) {
    bool modeEdge = (btn & B_MODE) && !(prev & B_MODE);
    bool jumpEdge = (btn & B_JUMP) && !(prev & B_JUMP);
    if (btn) lastInputMs = nowMs;

    frame++; fieldHeads(frame);
    if (!avInit) { resetBall(); avInit = true; lastInputMs = nowMs; }

    if (idle) { if (btn) { idle = 0; if (mode == MODE_STACK) stackReset(); else resetBall(); } return; }
    if (nowMs - lastInputMs > 20000UL) { idle = 1; return; }   // 20 s sans jouer -> effet simple

    if (modeEdge) { mode = (mode == MODE_COMET) ? MODE_STACK : MODE_COMET; if (mode == MODE_STACK) stackReset(); else { score = 0; over = 0; } }

    if (mode == MODE_COMET) {
        if (jumpCd > 0) jumpCd--;
        if (latched >= 0) {
            ballH = CM[latched].lane; ballV -= G1_SLIDE;
            charge += G1_CHARGE; if (charge > 1) charge = 1;
            float head = cometV[latched], tail = head - CM[latched].len;
            if (ballV < tail || ballV < 2) { latched = -1; bvV = 0; bvH = 0; }
            if (jumpEdge) { int t = nearestRedAbove(ballV, ballH); impulse(t >= 0 ? CM[t].lane : ballH); }
        } else if (onEdge) {
            ballV -= G1_SLIDE * 0.7f; charge += G1_CHARGE; if (charge > 1) charge = 1;
            int hmin, hmax; regionH(ballV, hmin, hmax); ballH = (onEdge == 1) ? hmin : hmax;
            if (ballV < 192 && (ballH < STEM_H0 || ballH > STEM_H1 - 1)) onEdge = 0;
            if (ballV < 2) resetBall();
            if (jumpEdge) impulse(onEdge == 1 ? ballH + 40 : ballH - 40);
        } else {
            bvV -= G1_GRAV; ballV += bvV; ballH += bvH;
            int hmin, hmax; regionH(ballV, hmin, hmax);
            if (ballH <= hmin) { ballH = hmin; onEdge = 1; charge = 0; if (bvV < -1) bvV = -1; }
            else if (ballH >= hmax) { ballH = hmax; onEdge = 2; charge = 0; if (bvV < -1) bvV = -1; }
            if (jumpCd == 0)
                for (int i = 0; i < NP; i++) {
                    if (!CM[i].red) continue;
                    float dv = ballV - cometV[i], dh = ballH - CM[i].lane;
                    if (dv*dv + dh*dh < G1_CATCH * G1_CATCH) { latched = i; charge = 0; bvV = bvH = 0; score++; break; }
                }
            if (ballV >= 254) { ballV = 254; bvV = -0.5f; }
            if (ballV <= 0) resetBall();
        }
    } else {
        if (overTimer > 0) { if (--overTimer == 0) stackReset(); }
        else if (jumpEdge) {
            float span = 128.0f - curW; if (span < 1) span = 1;
            float p = fmodf(frame * 1.6f, 2 * span); float x0 = (p < span) ? p : (2 * span - p);
            int L = towerTop, below = L - PLAT_TH;
            int ps = (below >= 0 && twW[below]) ? twX[below] : (int)x0;
            int pe = (below >= 0 && twW[below]) ? twX[below] + twW[below] : (int)(x0 + curW);
            int ns = max((int)x0, ps), ne = min((int)(x0 + curW), pe), nw = ne - ns;
            if (nw <= 0 || L >= VMAX - PLAT_TH) { over = 1; overTimer = 120; }
            else { pushEv((uint8_t)L, (uint8_t)ns, (uint8_t)nw, 0, (uint8_t)x0, (uint8_t)curW); score++; }
        }
    }
}
static void packState(FXState &s) {
    s.magic = FX_MAGIC; s.ver = 7; s.type = 3; s.frame = frame; s.mode = mode;
    s.avV = (int16_t)lroundf(ballV); s.avH = (int16_t)lroundf(ballH); s.avCharge = (uint8_t)(charge * 255);
    s.towerTop = (uint8_t)towerTop; s.curW = (uint8_t)curW;
    s.score = score; s.over = over; s.idle = idle; s.lastEvId = evId;
    for (int i = 0; i < EVR; i++) s.ev[i] = evRing[(evHead + i) % EVR];
}
#endif  // ROLE_MASTER

static void applyState(const FXState &s) {
    frame = s.frame; mode = s.mode; fieldHeads(frame);
    ballV = s.avV; ballH = s.avH; charge = s.avCharge / 255.0f;
    towerTop = s.towerTop; curW = s.curW; score = s.score; over = s.over; idle = s.idle;
    if (s.lastEvId != evApplied) {
        int n = (int)(uint16_t)(s.lastEvId - evApplied); if (n > EVR) n = EVR;
        for (int i = EVR - n; i < EVR; i++) applyLock(s.ev[i]);
        evApplied = s.lastEvId;
    }
}
#endif  // T_FX_H
