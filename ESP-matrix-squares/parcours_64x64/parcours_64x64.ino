/*
 * PARCOURS — 64x64 LED Matrix (ESP32 / HUB75)
 * Firmware genere automatiquement par le simulateur le 2026-07-08.
 * Moteur d'effets a framebuffer (fusion par maximum) rendu ~60 fps.
 *
 * Effets : Carres, Anneaux, Horizontal, Vertical, Diagonale, Ondes, Atome,
 *          Guitar Hero, Voiture, Balle, Orbite, Eclair, Voronoi.
 * Librairie : ESP32-HUB75-MatrixPanel-I2S-DMA
 */
#include <Arduino.h>
#include <ESP32-HUB75-MatrixPanel-I2S-DMA.h>
#include <math.h>
#include <string.h>

#define PANEL_W 64
#define PANEL_H 64
#define PANEL_CHAIN 1
MatrixPanel_I2S_DMA *matrix = nullptr;

// ─── Parametres (exportes depuis le simulateur) ───
int     NUM_PARTICLES = 10;
float   BASE_SPEED    = 1.000f;
float   SPEED_SPREAD  = 0.600f;
bool    USE_COLOR     = false;
uint8_t SATURATION    = 255;
int     ROTATION_MODE = 0;   // 0 alterne, +1/-1 sens impose
int     TRAIL_SAMPLES = 12;
uint8_t HEAD_LEVEL    = 255;
float   ANGLE_DEG     = 0.0f;
#define EFFECT_DURATION_MS 10000
#define PAUSE_MS 800
#define AUTO_CYCLE false
uint8_t GLOBAL_BRIGHTNESS = 90;

const float CXf = (PANEL_W - 1) / 2.0f, CYf = (PANEL_H - 1) / 2.0f;
#define MAX_P 64

// ─── Framebuffer + primitives ───
uint8_t fb[PANEL_H * PANEL_W * 3];
inline void fbClear() { memset(fb, 0, sizeof(fb)); }
inline void px(int x, int y, int r, int g, int b) {
  if (x < 0 || x >= PANEL_W || y < 0 || y >= PANEL_H) return;
  if (r < 0) r = 0; if (r > 255) r = 255;
  if (g < 0) g = 0; if (g > 255) g = 255;
  if (b < 0) b = 0; if (b > 255) b = 255;
  int i = (y * PANEL_W + x) * 3;
  if (r > fb[i]) fb[i] = r; if (g > fb[i + 1]) fb[i + 1] = g; if (b > fb[i + 2]) fb[i + 2] = b;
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
  for (int i = 0; i < steps; i++) { float a = (float)i / steps * 2 * PI; pxf(cx + cosf(a) * rad, cy + sinf(a) * rad, r, g, b); }
}
void lineC(int x0, int y0, int x1, int y1, int r, int g, int b) {
  int dx = abs(x1 - x0), dy = -abs(y1 - y0), sx = x0 < x1 ? 1 : -1, sy = y0 < y1 ? 1 : -1, err = dx + dy;
  for (;;) { px(x0, y0, r, g, b); if (x0 == x1 && y0 == y1) break; int e2 = 2 * err; if (e2 >= dy) { err += dy; x0 += sx; } if (e2 <= dx) { err += dx; y0 += sy; } }
}
void hsv2rgb(uint8_t h, uint8_t s, uint8_t v, uint8_t &r, uint8_t &g, uint8_t &b) {
  uint8_t region = h / 43, rem = (h - region * 43) * 6;
  uint8_t p = (v * (255 - s)) >> 8, q = (v * (255 - ((s * rem) >> 8))) >> 8, t = (v * (255 - ((s * (255 - rem)) >> 8))) >> 8;
  switch (region) { case 0: r=v;g=t;b=p;break; case 1: r=q;g=v;b=p;break; case 2: r=p;g=v;b=t;break; case 3: r=p;g=q;b=v;break; case 4: r=t;g=p;b=v;break; default: r=v;g=p;b=q;break; }
}
float frand(float lo, float hi) { return lo + (hi - lo) * (random(0, 10001) / 10000.0f); }
float wrapf(float v, float s) { v = fmodf(v, s); if (v < 0) v += s; return v; }
void perimeterPoint(float side, float d, float &x, float &y) {
  float h = side / 2, left = CXf - h, right = CXf + h, top = CYf - h, bottom = CYf + h;
  float perim = 4 * side; d = fmodf(d, perim); if (d < 0) d += perim;
  if (d < side)        { x = left + d;               y = top; }
  else if (d < 2*side) { x = right;                  y = top + (d - side); }
  else if (d < 3*side) { x = right - (d - 2 * side); y = bottom; }
  else                 { x = left;                   y = bottom - (d - 3 * side); }
}
int dirFor(int i) { if (ROTATION_MODE > 0) return 1; if (ROTATION_MODE < 0) return -1; return (i % 2 == 0) ? 1 : -1; }
float speedFor(int i, int n) { if (n <= 1) return BASE_SPEED; float t = (float)i / (n - 1); return BASE_SPEED * (1 + SPEED_SPREAD * (t - 0.5f) * 2); }

// ─── Effets ───
enum { EFF_SQUARES, EFF_RINGS, EFF_LINEAR_H, EFF_LINEAR_V, EFF_LINEAR_D,
       EFF_ONDES, EFF_ATOME, EFF_GUITARE, EFF_VOITURE, EFF_BALLE, EFF_ORBITE,
       EFF_ECLAIR, EFF_VORONOI, EFF_COUNT };

struct Part { float side, pos, x, y, ux, uy, speed; int dir; uint8_t hue; };
Part parts[MAX_P]; int partN = 0;
void initParticles(int eff) {
  int n = NUM_PARTICLES; if (n < 1) n = 1; if (n > MAX_P) n = MAX_P; partN = n;
  bool squareLike = (eff == EFF_SQUARES || eff == EFF_RINGS);
  bool isLinear = (eff == EFF_LINEAR_H || eff == EFF_LINEAR_V || eff == EFF_LINEAR_D);
  float baseDeg = eff == EFF_LINEAR_V ? 90 : (eff == EFF_LINEAR_D ? 45 : 0);
  float rad = (baseDeg + ANGLE_DEG) * PI / 180.0f, dx = cosf(rad), dy = sinf(rad);
  for (int i = 0; i < n; i++) {
    Part &p = parts[i]; p.speed = fabsf(speedFor(i, n)); p.dir = dirFor(i); p.hue = (uint8_t)(i * 255 / n);
    if (squareLike) { float minS = 4, maxS = PANEL_W; p.side = (n == 1) ? maxS : minS + (maxS - minS) * i / (n - 1); p.pos = 4 * p.side * ((float)i / n); }
    else if (isLinear) { p.ux = dx * p.dir; p.uy = dy * p.dir; p.x = frand(0, PANEL_W); p.y = frand(0, PANEL_H); }
  }
}
void renderParticles(int eff) {
  int TS = TRAIL_SAMPLES; float STEP = 0.55f; bool squareLike = (eff == EFF_SQUARES || eff == EFF_RINGS);
  if (eff == EFF_RINGS)
    for (int i = 0; i < partN; i++) { Part &p = parts[i]; float perim = 4 * p.side;
      for (float d = 0; d < perim; d += 1) { float x, y; perimeterPoint(p.side, d, x, y); float f = 0.16f; uint8_t r, g, b;
        if (USE_COLOR) hsv2rgb(p.hue, SATURATION, (uint8_t)(HEAD_LEVEL * f), r, g, b); else r = g = b = (uint8_t)(HEAD_LEVEL * f);
        pxf(x, y, r, g, b); } }
  for (int i = 0; i < partN; i++) { Part &p = parts[i];
    if (squareLike) { p.pos += p.speed * p.dir;
      for (int k = TS; k >= 0; k--) { float x, y; perimeterPoint(p.side, p.pos - p.dir * (k * STEP), x, y);
        float f = 1.0f - (float)k / (TS + 1); f *= f; uint8_t r, g, b;
        if (USE_COLOR) hsv2rgb(p.hue, SATURATION, (uint8_t)(HEAD_LEVEL * f), r, g, b); else r = g = b = (uint8_t)(HEAD_LEVEL * f);
        pxf(x, y, r, g, b); }
    } else { p.x = wrapf(p.x + p.ux * p.speed, PANEL_W); p.y = wrapf(p.y + p.uy * p.speed, PANEL_H);
      for (int k = TS; k >= 0; k--) { float tx = wrapf(p.x - p.ux * (k * STEP), PANEL_W), ty = wrapf(p.y - p.uy * (k * STEP), PANEL_H);
        float f = 1.0f - (float)k / (TS + 1); f *= f; uint8_t r, g, b;
        if (USE_COLOR) hsv2rgb(p.hue, SATURATION, (uint8_t)(HEAD_LEVEL * f), r, g, b); else r = g = b = (uint8_t)(HEAD_LEVEL * f);
        pxf(tx, ty, r, g, b); }
    }
  }
}

float ondesPhase = 0;
void renderOndes() {
  float Rmax = 46, spacing = 11, B = HEAD_LEVEL / 255.0f; ondesPhase += BASE_SPEED * 0.5f;
  int nRings = (int)ceilf(Rmax / spacing) + 1;
  for (int k = 0; k < nRings; k++) { float rad = fmodf(ondesPhase + k * spacing, Rmax + spacing); if (rad < 0.5f) continue;
    float f = 1.0f - rad / Rmax; if (f < 0) f = 0; uint8_t r, g, b;
    if (USE_COLOR) hsv2rgb((uint8_t)(((int)(rad * 5 + ondesPhase * 2)) & 255), SATURATION, (uint8_t)(255 * f * B), r, g, b);
    else r = g = b = (uint8_t)(255 * f * B);
    ringC(CXf, CYf, rad, r, g, b); }
}

struct Elec { float a, tilt, phase, speed; uint8_t hue; };
Elec elec[MAX_P]; int elecN = 0;
void initAtome() { int n = NUM_PARTICLES; if (n < 1) n = 1; if (n > 40) n = 40; elecN = n;
  for (int i = 0; i < n; i++) { elec[i].a = 12 + (i % 4) * 6; elec[i].tilt = (i * 137.5f) * PI / 180.0f; elec[i].phase = frand(0, 2 * PI);
    elec[i].speed = (0.03f + 0.02f * (i % 3)) * BASE_SPEED * ((i % 2) ? 1 : -1); elec[i].hue = (uint8_t)(i * 255 / n); } }
void renderAtome() {
  float B = HEAD_LEVEL / 255.0f, t = millis() * 0.001f, pulse = 3 + sinf(t * 3) * 1.2f;
  int nP = NUM_PARTICLES / 2; if (nP < 1) nP = 1; if (nP > 12) nP = 12;
  for (int i = 0; i < nP * 2; i++) { float a = (float)i / (nP * 2) * 2 * PI + t, rr = (i % 2) * pulse * 0.5f;
    float x = CXf + cosf(a) * rr, y = CYf + sinf(a) * rr;
    if (i % 2 == 0) disc(x, y, 1.4f, (int)(255*B), (int)(70*B), (int)(50*B));
    else            disc(x, y, 1.4f, (int)(120*B), (int)(150*B), (int)(255*B)); }
  disc(CXf, CYf, pulse * 0.6f, (int)(255*B), (int)(180*B), (int)(120*B));
  int TS = TRAIL_SAMPLES; if (TS > 18) TS = 18;
  for (int e = 0; e < elecN; e++) { Elec &E = elec[e]; E.phase += E.speed; float b2 = E.a * 0.42f, ca = cosf(E.tilt), sa = sinf(E.tilt);
    uint8_t r, g, b; if (USE_COLOR) hsv2rgb(E.hue, SATURATION, (uint8_t)(255*B), r, g, b); else r = g = b = (uint8_t)(255*B);
    for (int k = TS; k >= 1; k--) { float ph = E.phase - E.speed * k * 1.5f, lx = cosf(ph) * E.a, ly = sinf(ph) * b2, f = 1.0f - (float)k / (TS + 1);
      pxf(CXf + lx*ca - ly*sa, CYf + lx*sa + ly*ca, (int)(r*f), (int)(g*f), (int)(b*f)); }
    float lx = cosf(E.phase) * E.a, ly = sinf(E.phase) * b2;
    disc(CXf + lx*ca - ly*sa, CYf + lx*sa + ly*ca, 1, r, g, b); }
}

const uint8_t GH_COL[5][3] = {{40,220,60},{230,50,50},{240,220,40},{60,120,240},{240,140,30}};
struct Note { int lane; float y; };
Note ghNotes[128]; int ghN = 0, ghSpawn = 0;
void initGuitare() { ghN = 0; ghSpawn = 0; }
void renderGuitare() {
  float B = HEAD_LEVEL / 255.0f, laneW = PANEL_W / 5.0f; int hitY = PANEL_H - 8;
  for (int l = 0; l <= 5; l++) { int x = (int)roundf(l * laneW); for (int y = 0; y < PANEL_H; y++) px(x, y, (int)(18*B), (int)(18*B), (int)(24*B)); }
  for (int x = 0; x < PANEL_W; x++) px(x, hitY, (int)(150*B), (int)(150*B), (int)(165*B));
  if (--ghSpawn <= 0) { if (ghN < 120) { ghNotes[ghN].lane = random(0, 5); ghNotes[ghN].y = -2; ghN++; } ghSpawn = 6 + random(0, 12); }
  float sp = 0.6f * BASE_SPEED;
  for (int i = 0; i < ghN; i++) { Note &nt = ghNotes[i]; nt.y += sp; const uint8_t *cc = GH_COL[nt.lane];
    int x0 = (int)roundf(nt.lane * laneW) + 2, x1 = (int)roundf((nt.lane + 1) * laneW) - 2;
    bool near = fabsf(nt.y - hitY) < 3; float g = near ? 1.7f : 1.0f;
    for (int x = x0; x <= x1; x++) { px(x, (int)roundf(nt.y), (int)(cc[0]*B*g), (int)(cc[1]*B*g), (int)(cc[2]*B*g));
      px(x, (int)roundf(nt.y) - 1, (int)(cc[0]*B*0.5f), (int)(cc[1]*B*0.5f), (int)(cc[2]*B*0.5f));
      if (near) px(x, hitY, (int)(cc[0]*B), (int)(cc[1]*B), (int)(cc[2]*B)); } }
  int w = 0; for (int i = 0; i < ghN; i++) if (ghNotes[i].y < PANEL_H + 3) ghNotes[w++] = ghNotes[i]; ghN = w;
}

float carPhase = 0;
void initVoiture() { carPhase = 0; }
float roadX(int side, int y, int horizon, int bottom, float halfTop, float halfBot) { float z = (float)(y - horizon) / (bottom - horizon); return CXf + side * (halfTop + (halfBot - halfTop) * z); }
void renderVoiture() {
  float B = HEAD_LEVEL / 255.0f; int horizon = 18, bottom = PANEL_H - 1; float halfTop = 2, halfBot = 26; carPhase += 0.02f * BASE_SPEED;
  for (int y = horizon; y <= bottom; y++) { pxf(roadX(-1, y, horizon, bottom, halfTop, halfBot), y, (int)(200*B), (int)(200*B), (int)(210*B)); pxf(roadX(1, y, horizon, bottom, halfTop, halfBot), y, (int)(200*B), (int)(200*B), (int)(210*B)); }
  int dashes = 8;
  for (int d = 0; d < dashes; d++) { float z = fmodf((float)d / dashes + carPhase, 1.0f), zz = z * z, y = horizon + (bottom - horizon) * zz, len = 1 + zz * 3;
    for (int k = 0; k < (int)len; k++) { int yy = (int)(y + k); if (yy > bottom) yy = bottom; px((int)roundf(CXf), yy, (int)(240*B), (int)(220*B), (int)(40*B)); } }
  disc(CXf, bottom - 3, 3, (int)(230*B), (int)(40*B), (int)(40*B));
  for (int x = -4; x <= 4; x++) px((int)roundf(CXf) + x, bottom - 1, (int)(200*B), (int)(30*B), (int)(30*B));
}

float ballx, bally, ballvx, ballvy; const float ballr = 3;
float btrailx[96], btraily[96]; int btrailN = 0;
void initBalle() { ballx = CXf; bally = 10; ballvx = frand(-0.6f, 0.6f); ballvy = 0; btrailN = 0; }
void ballKick() { ballvy = -3.2f; ballvx += frand(-1.2f, 1.2f); }   // a appeler depuis un capteur/bouton
void renderBalle() {
  float B = HEAD_LEVEL / 255.0f, g = 0.15f;
  ballvy += g; ballx += ballvx * BASE_SPEED; bally += ballvy * BASE_SPEED;
  if (ballx < ballr) { ballx = ballr; ballvx = fabsf(ballvx) * 0.9f; }
  if (ballx > PANEL_W - 1 - ballr) { ballx = PANEL_W - 1 - ballr; ballvx = -fabsf(ballvx) * 0.9f; }
  if (bally > PANEL_H - 1 - ballr) { bally = PANEL_H - 1 - ballr; ballvy = -fabsf(ballvy) * 0.8f; ballvx *= 0.98f; }
  if (bally < ballr) { bally = ballr; ballvy = fabsf(ballvy) * 0.8f; }
  for (int x = 0; x < PANEL_W; x++) px(x, PANEL_H - 1, (int)(40*B), (int)(40*B), (int)(48*B));
  int maxT = TRAIL_SAMPLES; if (maxT < 2) maxT = 2; if (maxT > 96) maxT = 96;
  if (btrailN < maxT) { btrailx[btrailN] = ballx; btraily[btrailN] = bally; btrailN++; }
  else { for (int i = 1; i < maxT; i++) { btrailx[i-1] = btrailx[i]; btraily[i-1] = btraily[i]; } btrailx[maxT-1] = ballx; btraily[maxT-1] = bally; btrailN = maxT; }
  uint8_t hue = (uint8_t)(((unsigned long)(millis() * 5 / 100)) & 255);
  for (int i = 0; i < btrailN; i++) { float f = (float)(i + 1) / btrailN; uint8_t r, gg, b;
    if (USE_COLOR) hsv2rgb(hue, SATURATION, (uint8_t)(255*B*f), r, gg, b); else r = gg = b = (uint8_t)(255*B*f);
    disc(btrailx[i], btraily[i], ballr * (0.35f + 0.65f * f), r, gg, b); }
}

struct Orb { float rad, phase, speed, size, moonPhase; uint8_t hue; bool moon; };
Orb orb[MAX_P]; int orbN = 0;
void initOrbite() { int n = NUM_PARTICLES; if (n < 1) n = 1; if (n > 24) n = 24; orbN = n;
  for (int i = 0; i < n; i++) { orb[i].rad = 8 + (i + 1) * (26.0f / n); orb[i].phase = frand(0, 2 * PI);
    orb[i].speed = (0.06f - i * 0.0015f) * BASE_SPEED * dirFor(i); orb[i].size = 1 + (i % 3); orb[i].hue = (uint8_t)(i * 255 / n);
    orb[i].moon = (random(0, 100) < 30); orb[i].moonPhase = frand(0, 2 * PI); } }
void renderOrbite() {
  float B = HEAD_LEVEL / 255.0f, t = millis() * 0.001f, sun = 3 + sinf(t * 2) * 0.6f;
  disc(CXf, CYf, sun, (int)(255*B), (int)(210*B), (int)(90*B));
  disc(CXf, CYf, sun * 0.5f, (int)(255*B), (int)(255*B), (int)(200*B));
  int TS = TRAIL_SAMPLES; if (TS > 22) TS = 22;
  for (int i = 0; i < orbN; i++) { Orb &o = orb[i]; ringC(CXf, CYf, o.rad, (int)(38*B), (int)(44*B), (int)(60*B)); o.phase += o.speed;
    uint8_t r, g, b; if (USE_COLOR) hsv2rgb(o.hue, SATURATION, (uint8_t)(255*B), r, g, b); else r = g = b = (uint8_t)(255*B);
    for (int k = TS; k >= 1; k--) { float ph = o.phase - o.speed * k * 1.2f, f = 1.0f - (float)k / (TS + 1);
      pxf(CXf + cosf(ph) * o.rad, CYf + sinf(ph) * o.rad, (int)(r*f), (int)(g*f), (int)(b*f)); }
    float x = CXf + cosf(o.phase) * o.rad, y = CYf + sinf(o.phase) * o.rad; disc(x, y, o.size, r, g, b);
    if (o.moon) { o.moonPhase += o.speed * 3; float mr = o.size + 2.5f; disc(x + cosf(o.moonPhase) * mr, y + sinf(o.moonPhase) * mr, 0.8f, (int)(200*B), (int)(200*B), (int)(210*B)); } }
}

struct Seg { float x0, y0, x1, y1, inten; };
Seg segs[160]; int segN = 0; float boltFlash = 0; int boltTimer = 0;
void makeBolt() {
  segN = 0; float x = frand(20, 44), y = 0;
  while (y < PANEL_H - 1 && segN < 150) {
    float nx = x + frand(-5, 5); if (nx < 2) nx = 2; if (nx > PANEL_W - 3) nx = PANEL_W - 3;
    float ny = y + frand(3, 7); if (ny > PANEL_H - 1) ny = PANEL_H - 1;
    segs[segN].x0 = x; segs[segN].y0 = y; segs[segN].x1 = nx; segs[segN].y1 = ny; segs[segN].inten = 1; segN++;
    if (random(0, 100) < 28 && segN < 150) { float bxx = nx + frand(-11, 11); if (bxx < 0) bxx = 0; if (bxx > PANEL_W - 1) bxx = PANEL_W - 1; float byy = ny + frand(4, 11); if (byy > PANEL_H - 1) byy = PANEL_H - 1;
      segs[segN].x0 = nx; segs[segN].y0 = ny; segs[segN].x1 = bxx; segs[segN].y1 = byy; segs[segN].inten = 0.5f; segN++; }
    x = nx; y = ny;
  }
  boltFlash = 1;
}
void initEclair() { segN = 0; boltFlash = 0; boltTimer = 0; }
void renderEclair() {
  float B = HEAD_LEVEL / 255.0f;
  if (--boltTimer <= 0) { makeBolt(); boltTimer = (int)roundf((20 + random(0, 40)) / fmaxf(0.3f, BASE_SPEED)); }
  boltFlash *= 0.82f; float scale = fmaxf(0.07f, boltFlash);
  for (int i = 0; i < segN; i++) { Seg &s = segs[i]; float it = s.inten * scale; int r, g, b;
    if (USE_COLOR) { r = (int)(170*B*it); g = (int)(195*B*it); b = (int)(255*B*it); } else r = g = b = (int)(255*B*it);
    lineC((int)lroundf(s.x0), (int)lroundf(s.y0), (int)lroundf(s.x1), (int)lroundf(s.y1), r, g, b); }
}

struct Vs { float x, y, vx, vy; uint8_t hue; };
Vs vs[MAX_P]; int vsN = 0; uint8_t vown[PANEL_H * PANEL_W];
void initVoronoi() { int n = NUM_PARTICLES; if (n < 2) n = 2; if (n > 20) n = 20; vsN = n;
  for (int i = 0; i < n; i++) { vs[i].x = frand(2, PANEL_W - 2); vs[i].y = frand(2, PANEL_H - 2); vs[i].vx = frand(-0.15f, 0.15f); vs[i].vy = frand(-0.15f, 0.15f); vs[i].hue = (uint8_t)(i * 255 / n); } }
void renderVoronoi() {
  float B = HEAD_LEVEL / 255.0f, sp = fmaxf(0.2f, BASE_SPEED);
  for (int i = 0; i < vsN; i++) { Vs &s = vs[i]; s.x += s.vx * sp; s.y += s.vy * sp;
    if (s.x < 2 || s.x > PANEL_W - 2) s.vx = -s.vx; if (s.y < 2 || s.y > PANEL_H - 2) s.vy = -s.vy;
    if (s.x < 2) s.x = 2; if (s.x > PANEL_W - 2) s.x = PANEL_W - 2; if (s.y < 2) s.y = 2; if (s.y > PANEL_H - 2) s.y = PANEL_H - 2; }
  for (int y = 0; y < PANEL_H; y++) for (int x = 0; x < PANEL_W; x++) { float best = 1e9f; int bi = 0;
    for (int i = 0; i < vsN; i++) { float dx = x - vs[i].x, dy = y - vs[i].y, d = dx * dx + dy * dy; if (d < best) { best = d; bi = i; } }
    vown[y * PANEL_W + x] = bi; }
  for (int y = 0; y < PANEL_H; y++) for (int x = 0; x < PANEL_W; x++) { uint8_t o = vown[y * PANEL_W + x];
    if ((x + 1 < PANEL_W && vown[y * PANEL_W + x + 1] != o) || (y + 1 < PANEL_H && vown[(y + 1) * PANEL_W + x] != o)) px(x, y, (int)(200*B), (int)(210*B), (int)(230*B)); }
  for (int i = 0; i < vsN; i++) { Vs &s = vs[i]; uint8_t r, g, b; if (USE_COLOR) hsv2rgb(s.hue, SATURATION, (uint8_t)(255*B), r, g, b); else r = g = b = (uint8_t)(255*B); disc(s.x, s.y, 1.2f, r, g, b); }
}

void initEffect(int eff) {
  switch (eff) {
    case EFF_ONDES:   ondesPhase = 0; break;
    case EFF_ATOME:   initAtome();   break;
    case EFF_GUITARE: initGuitare(); break;
    case EFF_VOITURE: initVoiture(); break;
    case EFF_BALLE:   initBalle();   break;
    case EFF_ORBITE:  initOrbite();  break;
    case EFF_ECLAIR:  initEclair();  break;
    case EFF_VORONOI: initVoronoi(); break;
    default:          initParticles(eff); break;
  }
}
void renderEffect(int eff) {
  fbClear();
  switch (eff) {
    case EFF_ONDES:   renderOndes();   break;
    case EFF_ATOME:   renderAtome();   break;
    case EFF_GUITARE: renderGuitare(); break;
    case EFF_VOITURE: renderVoiture(); break;
    case EFF_BALLE:   renderBalle();   break;
    case EFF_ORBITE:  renderOrbite();  break;
    case EFF_ECLAIR:  renderEclair();  break;
    case EFF_VORONOI: renderVoronoi(); break;
    default:          renderParticles(eff); break;
  }
}

int curEff = 0; bool phaseRun = true; unsigned long phaseSince = 0;

void setup() {
  Serial.begin(115200);
  randomSeed(analogRead(0));
  HUB75_I2S_CFG cfg(PANEL_W, PANEL_H, PANEL_CHAIN);
  cfg.gpio.e = 32;                       // requis pour un 64x64 (scan 1/32)
  cfg.i2sspeed = HUB75_I2S_CFG::HZ_8M;
  cfg.double_buff = true;
  matrix = new MatrixPanel_I2S_DMA(cfg);
  matrix->begin();
  matrix->setBrightness8(GLOBAL_BRIGHTNESS);
  matrix->clearScreen();
  initEffect(curEff);
  phaseSince = millis();
}

void loop() {
  unsigned long now = millis();
  if (AUTO_CYCLE) {
    if (phaseRun && now - phaseSince >= EFFECT_DURATION_MS) { phaseRun = false; phaseSince = now; }
    else if (!phaseRun && now - phaseSince >= PAUSE_MS) { curEff = (curEff + 1) % EFF_COUNT; initEffect(curEff); phaseRun = true; phaseSince = now; }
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
  matrix->flipDMABuffer();
  delay(16);
}
