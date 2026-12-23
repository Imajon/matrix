/*
 * CARTES — pique, coeur, carreau, trefle en 2x2 sur la dalle 64x64, animes :
 * chaque symbole bat (double pulsation decalee), puis les 4 tournent d'une
 * case dans le sens horaire (glissement adouci) toutes les 3 s.
 * 7 scenes enchainees toutes les 10 s : symboles, pluie de symboles, carte Roi de coeur,
 * space invaders en symboles, tirage (dos de carte -> la Mort),
 * "Musee de la carte a jouer", "To be continued... 2028".
 * JEU : un appui sur la manette ESP-NOW (cartes_manette : GAUCHE 12, TIR 14, DROITE 27)
 * interrompt le diaporama et ouvre le menu (gauche/droite = choisir, tir = lancer) :
 * INVADERS (3 vies, score), TRON (1 joueur contre l'ordi, gauche/droite = tourner)
 * ou TETRIS (gauche/droite = deplacer, tir = tourner, bas ou gauche+droite = chute rapide).
 * Retour au diaporama apres GAME OVER ou PAD_IDLE_MS sans appui.
 * ESP32-S3 + Seengreat v2 + dalle 64x64. Formes calculees (pas de bitmap).
 */
#include <Arduino.h>
#include <ESP32-HUB75-MatrixPanel-I2S-DMA.h>
#include <FastLED.h>
#include <WiFi.h>
#include <esp_now.h>
#include <esp_wifi.h>
#include "cartes_img.h"           // gen_cartes_img.py

#define GLOBAL_BRIGHTNESS 90
#define FLIP_SETTLE_MS    24      // > 1 cycle d'affichage apres chaque flip (cf. enigme_64x64)
#define CYCLE_MS          3000    // une rotation toutes les 3 s
#define SLIDE_MS          700     // duree du glissement
#define BEAT_MS           1000    // periode du battement
#define RADIUS            11.0f   // demi-taille d'un symbole (px)
#define BEAT_AMP          0.14f   // amplitude du battement
#define SCENE_MS          10000   // duree d'une scene
#define TYPE_MS           70      // apparition des lettres (effet machine a ecrire)

// Ambilight : meme cadre que matrice_effets (36 WS2812B GRB en serie, data GPIO9,
// alim 5 V dediee + GND commun). Blanc <-> rouge qui respire, independant de l'image.
#define LED_STRIP_PIN    9
#define LED_STRIP_COUNT  36
#define LED_STRIP_BRIGHT 150
#define AMBI_PERIOD_MS   4000     // une respiration
CRGB gStrip[LED_STRIP_COUNT];

// Manette (cartes_manette) : protocole IDENTIQUE des deux cotes.
#define RADIO_CHANNEL 1
#define CMAGIC        0x434A      // "CJ"
#define CVER          1
#define B_LEFT  1
#define B_FIRE  2
#define B_RIGHT 4
#define B_UP    8                 // joystick J_manette (cartes_manette n'a pas haut/bas)
#define B_DOWN  16
#define PAD_IDLE_MS   30000       // sans appui : retour au diaporama
#define GAMEOVER_MS   4000
#define SHIP_SPEED    0.045f      // px/ms
typedef struct __attribute__((packed)) { uint16_t magic; uint8_t ver; uint8_t buttons; uint32_t seq; } PadPacket;
volatile uint8_t padBtn = 0;
volatile uint32_t padAt = 0;      // derniere trame recue (0 = jamais)

enum { SPADE, HEART, CLUB, DIAMOND };
// Cases dans le sens horaire : HG, HD, BD, BG. Depart = disposition de l'image.
const float SLOT_X[4] = {18, 46, 46, 18};
const float SLOT_Y[4] = {18, 18, 46, 46};
const uint8_t START_SLOT[4] = {0, 1, 2, 3};   // pique HG, coeur HD, trefle BD, carreau BG

MatrixPanel_I2S_DMA *matrix = nullptr;
uint16_t WHITE, RED, YELLOW;
uint32_t lastFlipAt = 0;

static inline float sqr(float v) { return v * v; }

static bool heartAt(float X, float Y) {                  // (x²+y²-1)³ <= x²y³
  float a = X * X + Y * Y - 1;
  return a * a * a <= X * X * Y * Y * Y;
}

static bool stemAt(float x, float y, float top) {        // pied evase des pique/trefle
  if (y < top || y > 1) return false;
  return fabsf(x) <= 0.08f + 0.32f * (y - top) / (1 - top);
}

// x,y dans [-1,1], y vers le bas.
static bool inside(int k, float x, float y) {
  switch (k) {
    case HEART:   return heartAt(x * 1.14f, -y * 1.12f + 0.12f);
    case DIAMOND: return fabsf(x) / 0.72f + fabsf(y) <= 1;
    case SPADE:   return heartAt(x * 1.25f, y * 1.49f + 0.49f) || stemAt(x, y, 0.2f);
    default:      // CLUB
      return sqr(x) + sqr(y + 0.52f) <= sqr(0.36f) ||
             sqr(x + 0.48f) + sqr(y - 0.08f) <= sqr(0.36f) ||
             sqr(x - 0.48f) + sqr(y - 0.08f) <= sqr(0.36f) ||
             sqr(x) + sqr(y + 0.05f) <= sqr(0.22f) || stemAt(x, y, 0.1f);
  }
}

static void drawSymbol(int k, float cx, float cy, float r) {
  uint16_t col = (k == HEART || k == DIAMOND) ? RED : WHITE;
  int x0 = max(0, (int)(cx - r - 1)), x1 = min(63, (int)(cx + r + 1));
  int y0 = max(0, (int)(cy - r - 1)), y1 = min(63, (int)(cy + r + 1));
  for (int py = y0; py <= y1; py++)
    for (int px = x0; px <= x1; px++)
      if (inside(k, (px + 0.5f - cx) / r, (py + 0.5f - cy) / r)) matrix->drawPixel(px, py, col);
}

static float beat(uint32_t t) {                         // double pulsation type coeur
  float a = t, b = t - 180.0f;
  return expf(-sqr(a / 70)) + 0.6f * expf(-sqr(b / 70));
}

#if ESP_ARDUINO_VERSION_MAJOR >= 3
void onPad(const esp_now_recv_info_t *, const uint8_t *d, int len) {
#else
void onPad(const uint8_t *, const uint8_t *d, int len) {
#endif
  if (len < (int)sizeof(PadPacket)) return;
  PadPacket p; memcpy(&p, d, sizeof p);
  if (p.magic != CMAGIC || p.ver != CVER) return;
  padBtn = p.buttons; padAt = millis();
}

void setup() {
  HUB75_I2S_CFG cfg(64, 64, 1);
  cfg.gpio.r1 = 18; cfg.gpio.g1 = 8;  cfg.gpio.b1 = 17;
  cfg.gpio.r2 = 16; cfg.gpio.g2 = 1;  cfg.gpio.b2 = 15;
  cfg.gpio.a  = 7;  cfg.gpio.b  = 48; cfg.gpio.c  = 6;
  cfg.gpio.d  = 47; cfg.gpio.e  = 2;
  cfg.gpio.clk = 5; cfg.gpio.lat = 21; cfg.gpio.oe = 4;
  cfg.i2sspeed = HUB75_I2S_CFG::HZ_8M;
  cfg.double_buff = true;
  matrix = new MatrixPanel_I2S_DMA(cfg);
  matrix->begin(); matrix->setBrightness8(GLOBAL_BRIGHTNESS); matrix->clearScreen();
  WHITE = matrix->color565(255, 255, 255);
  RED   = matrix->color565(255, 16, 16);
  YELLOW = matrix->color565(255, 170, 0);
  matrix->setTextWrap(false);
  FastLED.addLeds<WS2812B, LED_STRIP_PIN, GRB>(gStrip, LED_STRIP_COUNT);
  FastLED.setBrightness(LED_STRIP_BRIGHT);
  WiFi.mode(WIFI_STA); WiFi.disconnect();
  esp_wifi_set_ps(WIFI_PS_NONE);
  esp_wifi_set_channel(RADIO_CHANNEL, WIFI_SECOND_CHAN_NONE);
  if (esp_now_init() == ESP_OK) esp_now_register_recv_cb(onPad);
  matrix->flipDMABuffer(); lastFlipAt = millis();
}

// ---- Scene 1 : les 4 symboles battent puis tournent ----
static void sceneSuits(uint32_t now) {
  uint32_t step = now / CYCLE_MS, t = now % CYCLE_MS;
  uint32_t hold = CYCLE_MS - SLIDE_MS;
  float p = t < hold ? 0 : (float)(t - hold) / SLIDE_MS;
  p = p * p * (3 - 2 * p);                               // smoothstep
  for (int k = 0; k < 4; k++) {
    int s0 = (START_SLOT[k] + step) & 3, s1 = (s0 + 1) & 3;
    float cx = SLOT_X[s0] + (SLOT_X[s1] - SLOT_X[s0]) * p;
    float cy = SLOT_Y[s0] + (SLOT_Y[s1] - SLOT_Y[s0]) * p;
    float b = t < hold ? beat((now + k * 250) % BEAT_MS) : 0;  // pas de battement pendant le glissement
    drawSymbol(k, cx, cy, RADIUS * (1 + BEAT_AMP * b));
  }
}

// ---- Scene 2 : carte Roi de coeur ----
const uint8_t GLYPH_R[7] = {0x1E, 0x11, 0x11, 0x1E, 0x14, 0x12, 0x11};   // "R" 5x7, bit4 = gauche

static void drawR(int x, int y, bool flip, uint16_t col) {
  for (int j = 0; j < 7; j++)
    for (int i = 0; i < 5; i++)
      if (GLYPH_R[flip ? 6 - j : j] & (0x10 >> (flip ? 4 - i : i))) matrix->drawPixel(x + i, y + j, col);
}

static void sceneCard(uint32_t t) {
  matrix->drawRoundRect(14, 3, 36, 58, 4, WHITE);
  drawR(17, 6, false, RED);       drawSymbol(HEART, 19.5f, 17, 3);
  drawR(42, 50, true, RED);       drawSymbol(HEART, 44.5f, 46, 3);
  drawSymbol(HEART, 32, 32, 10 * (1 + 0.18f * beat(t % BEAT_MS)));
}

// ---- Scene 3 : Musee de la carte a jouer ----
// Ecrit `str` centre a la ligne y, limite a `*budget` lettres (machine a ecrire).
static int textLine(const char *str, int y, uint16_t col, int budget) {
  int n = strlen(str), shown = constrain(budget, 0, n);
  int x = (64 - (n * 6 - 1)) / 2;
  matrix->setTextColor(col); matrix->setCursor(x, y);
  for (int i = 0; i < shown; i++) matrix->write(str[i]);
  return x;
}

static void sceneMusee(uint32_t t) {
  int c = t / TYPE_MS;
  int xm = textLine("MUSEE", 4, WHITE, c);
  if (c > 3) { matrix->drawPixel(xm + 21, 2, WHITE); matrix->drawPixel(xm + 20, 3, WHITE); }  // accent aigu du E
  c -= 5;
  textLine("DE LA", 13, WHITE, c);            c -= 5;
  textLine("CARTE", 22, WHITE, c);            c -= 5;
  int x = textLine("A JOUER", 32, YELLOW, c);
  if (c > 0) { matrix->drawPixel(x + 1, 29, YELLOW); matrix->drawPixel(x + 2, 30, YELLOW); }  // accent grave du A
  if (c < 9) return;
  const int order[4] = {SPADE, HEART, DIAMOND, CLUB};
  for (int i = 0; i < 4; i++) {
    float b = beat((t + 4 * BEAT_MS - i * 250) % BEAT_MS);
    drawSymbol(order[i], 14 + i * 12, 52, 4.5f * (1 + 0.2f * b));
  }
}

// ---- Scene 4 : To be continued... 2028 ----
static void sceneContinued(uint32_t t) {
  int c = t / TYPE_MS;
  textLine("TO BE", 5, WHITE, c);             c -= 5;
  textLine("CONTINUED", 17, YELLOW, c);       c -= 9;
  if (c > 0) textLine("...", 28, WHITE, (t / 400) % 4);  // points qui defilent
  if (c < 6) return;
  uint8_t v = 120 + 135 * (0.5f + 0.5f * sinf(t * 0.004f));  // 2028 respire
  matrix->setTextSize(2);
  matrix->setTextColor(matrix->color565(v, v / 16, v / 16));
  matrix->setCursor(9, 41); matrix->print("2028");
  matrix->setTextSize(1);
}

// ---- Scene 5 : pluie de symboles (10 px de large) ----
#define RAIN_N 12
static uint32_t hash32(uint32_t x) { x ^= x >> 16; x *= 0x7feb352d; x ^= x >> 15; x *= 0x846ca68b; return x ^ (x >> 16); }

static void sceneRain(uint32_t t) {
  for (int i = 0; i < RAIN_N; i++) {
    float v = 0.018f + 0.0025f * (hash32(i * 7 + 1) % 10);            // px/ms
    float pos = t * v + (hash32(i * 13 + 5) % 76);
    uint32_t lap = pos / 76, h = hash32(i * 101 + lap * 977);         // nouvelle colonne/symbole a chaque chute
    float y = fmodf(pos, 76) - 6;
    drawSymbol(h & 3, 7 + (h >> 8) % 50, y, 5);
  }
}

// ---- Scene 6 : Space Invaders en symboles (demo automatique) ----
#define INV_COLS 6
#define INV_ROWS 3
#define INV_GAP  9
const int INV_KIND[INV_ROWS] = {SPADE, HEART, CLUB};     // une couleur par rangee, carreaux en alternance
bool  invAlive[INV_ROWS][INV_COLS];
int   invDx, invDy, invDir, invStepMs;
float shipX, shotX, shotY, bombX, bombY, boomX, boomY;
bool  shotOn, bombOn;
uint32_t lastT, lastStep, boomAt, hitAt;
bool  playing = false;            // false = demo automatique du diaporama
int   lives, score, wave;
uint32_t overAt = 0;              // instant du GAME OVER (0 = en jeu)

static void invReset() {
  for (int r = 0; r < INV_ROWS; r++) for (int c = 0; c < INV_COLS; c++) invAlive[r][c] = true;
  invDx = 0; invDy = 0; invDir = 1; invStepMs = max(140, 320 - (playing ? wave * 30 : 0));
  shipX = 32; shotOn = bombOn = false; boomAt = hitAt = 0; lastStep = lastT;
}

static float invX(int c) { return 9 + invDx + c * INV_GAP; }
static float invY(int r) { return 8 + invDy + r * INV_GAP; }

static void drawGameOver(uint32_t t) {
  textLine("GAME", 8, RED, t / TYPE_MS);
  textLine("OVER", 18, RED, t / TYPE_MS - 4);
  if (t < 600) return;
  char buf[8]; snprintf(buf, sizeof buf, "%d", score);
  textLine("SCORE", 34, WHITE, 5);
  textLine(buf, 45, YELLOW, 8);
}

static void gameStart(uint32_t t) {
  playing = true; lives = 3; score = 0; wave = 0; overAt = 0; lastT = t; invReset();
}

static void sceneInvaders(uint32_t t, uint8_t btn) {
  if (!playing && (t < lastT || t == 0)) { lastT = t; invReset(); }   // debut de scene (demo)
  float dt = t - lastT; lastT = t;
  if (dt > 100) dt = 100;
  int alive = 0, targetC = -1;
  for (int c = 0; c < INV_COLS; c++) for (int r = 0; r < INV_ROWS; r++) if (invAlive[r][c]) { alive++; if (targetC < 0 || abs(c - 2) < abs(targetC - 2)) targetC = c; }
  if (playing && !overAt && alive && invY(INV_ROWS - 1) > 44) overAt = t;    // envahisseurs au sol
  if (!alive) { if (playing) wave++; invReset(); }       // vague nettoyee : la suivante (plus rapide en jeu)
  else if (!playing && invY(INV_ROWS - 1) > 40) invReset();
  if (overAt) { drawGameOver(t - overAt); return; }

  // Marche des envahisseurs : pas a pas, demi-tour + descente aux bords.
  if (t - lastStep >= (uint32_t)invStepMs) {
    lastStep = t;
    int minC = INV_COLS, maxC = -1;
    for (int c = 0; c < INV_COLS; c++) for (int r = 0; r < INV_ROWS; r++) if (invAlive[r][c]) { minC = min(minC, c); maxC = max(maxC, c); }
    if ((invDir > 0 && invX(maxC) + invDir > 56) || (invDir < 0 && invX(minC) + invDir < 7)) { invDir = -invDir; invDy += 2; }
    else invDx += invDir;
  }

  if (playing) {                                        // vaisseau pilote par la manette
    if (btn & B_LEFT)  shipX -= SHIP_SPEED * dt;
    if (btn & B_RIGHT) shipX += SHIP_SPEED * dt;
    shipX = constrain(shipX, 4.0f, 59.0f);
    if ((btn & B_FIRE) && !shotOn) { shotOn = true; shotX = shipX; shotY = 51; }
  } else if (targetC >= 0) {                            // demo : vise la colonne vivante la plus centrale
    float tx = invX(targetC), d = tx - shipX;
    shipX += constrain(d, -0.03f * dt, 0.03f * dt);
    if (!shotOn && fabsf(d) < 1) { shotOn = true; shotX = shipX; shotY = 51; }
  }
  if (shotOn) {
    shotY -= 0.09f * dt;
    if (shotY < 2) shotOn = false;
    for (int r = 0; r < INV_ROWS && shotOn; r++) for (int c = 0; c < INV_COLS; c++)
      if (invAlive[r][c] && fabsf(shotX - invX(c)) < 3.5f && fabsf(shotY - invY(r)) < 3.5f) {
        invAlive[r][c] = false; shotOn = false; boomX = invX(c); boomY = invY(r); boomAt = t; score += 10 * (INV_ROWS - r);
        invStepMs = max(120, invStepMs - 10);           // ca accelere
        break;
      }
  }
  // Bombe d'un envahisseur au hasard.
  if (!bombOn) {
    int c = esp_random() % INV_COLS;
    for (int r = INV_ROWS - 1; r >= 0; r--) if (invAlive[r][c]) { bombOn = true; bombX = invX(c); bombY = invY(r) + 4; break; }
  } else {
    bombY += 0.035f * dt;
    if (bombY > 52 && bombY < 61 && fabsf(bombX - shipX) < 3.5f) {
      bombOn = false; hitAt = t;
      if (playing && --lives <= 0) overAt = t;
    }
    if (bombY > 60) bombOn = false;
  }

  // Dessin
  for (int r = 0; r < INV_ROWS; r++) for (int c = 0; c < INV_COLS; c++) if (invAlive[r][c]) {
    int k = (r == 1 && (c & 1)) ? DIAMOND : INV_KIND[r];
    drawSymbol(k, invX(c), invY(r), (invDx & 1) ? 3.0f : 3.4f);   // petit battement a chaque pas
  }
  if (boomAt && t - boomAt < 200) {
    int e = (t - boomAt) / 50 + 1;
    for (int i = 0; i < 8; i++) matrix->drawPixel(boomX + e * ((i % 3) - 1), boomY + e * ((i / 3) - 1), YELLOW);
  }
  if (shotOn) matrix->drawFastVLine(shotX, shotY, 3, YELLOW);
  if (bombOn) { matrix->drawPixel(bombX, bombY, RED); matrix->drawPixel(bombX, bombY + 1, RED); }
  bool blink = hitAt && t - hitAt < 600 && ((t - hitAt) / 100) & 1;
  if (!blink) {                                         // carte : cadre blanc + coeur
    int x = shipX - 3;
    matrix->drawRect(x, 52, 7, 9, WHITE);
    drawSymbol(HEART, shipX + 0.5f, 56.5f, 2.2f);
  }
  if (playing) for (int i = 0; i < lives; i++) { matrix->drawPixel(62 - i * 3, 1, RED); matrix->drawPixel(61 - i * 3, 1, RED); }
}

// ---- Scene 7 : dos de carte (image) avec reflet et etincelles ----
// Reflet diagonal : eclaircit les pixels proches de la droite x + y = pos.
static void drawImageShine(const uint16_t *img, int pos) {
  for (int i = 0; i < 4096; i++) {
    uint16_t c = pgm_read_word(&img[i]);
    if (!c) continue;
    int x = i & 63, y = i >> 6, d = abs(x + y - pos);
    if (d < 3) {                                          // melange 50 % vers le blanc
      uint8_t r = (c >> 11) << 3, g = ((c >> 5) & 63) << 2, b = (c & 31) << 3;
      int k = d ? 1 : 2;
      r += (255 - r) * k / 4; g += (255 - g) * k / 4; b += (255 - b) * k / 4;
      c = matrix->color565(r, g, b);
    }
    matrix->drawPixel(x, y, c);
  }
}

static void sparkle(const uint16_t *img, int cx, int cy, int arm) {
  uint16_t bg = pgm_read_word(&img[cy * 64 + cx - 3]);   // bleu du fond a cote
  for (int a = -2; a <= 2; a++) { matrix->drawPixel(cx + a, cy, bg); matrix->drawPixel(cx, cy + a, bg); }
  for (int a = -arm; a <= arm; a++) { matrix->drawPixel(cx + a, cy, WHITE); matrix->drawPixel(cx, cy + a, WHITE); }
}

static void drawDosEffects(uint32_t t) {
  sparkle(IMG_DOS_CARTE, 25, 18, (t / 150) % 4 == 3 ? 0 : (t / 150) % 4 == 0 ? 1 : 2);
  sparkle(IMG_DOS_CARTE, 38, 43, ((t + 300) / 150) % 4 == 3 ? 0 : ((t + 300) / 150) % 4 == 0 ? 1 : 2);
  uint8_t v = 140 + 115 * (0.5f + 0.5f * sinf(t * 0.006f));   // gemme qui pulse
  matrix->drawPixel(32, 30, matrix->color565(v / 4, v, v));
  matrix->drawPixel(31, 30, matrix->color565(v / 5, v * 4 / 5, v * 4 / 5));
  matrix->drawPixel(32, 29, matrix->color565(v / 5, v * 4 / 5, v * 4 / 5));
}

// Image ecrasee horizontalement autour de x = 32 (sx dans ]0,1]) : retournement de carte.
static void drawImageScaledX(const uint16_t *img, float sx) {
  for (int x = 0; x < 64; x++) {
    int src = 32 + (int)floorf((x + 0.5f - 32) / sx);
    if (src < 0 || src > 63) continue;
    for (int y = 0; y < 64; y++) { uint16_t c = pgm_read_word(&img[y * 64 + src]); if (c) matrix->drawPixel(x, y, c); }
  }
}

// Tirage : dos (reflet, etincelles) -> retournement -> la Mort (XIII).
#define FLIP_AT  3500
#define FLIP_LEN 800
static void sceneTirage(uint32_t t) {
  if (t < FLIP_AT) {
    drawImageShine(IMG_DOS_CARTE, (int)(t % 2500) / 15 - 20);
    drawDosEffects(t);
  } else if (t < FLIP_AT + FLIP_LEN) {
    float p = (float)(t - FLIP_AT) / FLIP_LEN;          // 0..0.5 dos qui se ferme, 0.5..1 Mort qui s'ouvre
    float sx = fabsf(cosf(p * PI));
    if (sx > 0.04f) drawImageScaledX(p < 0.5f ? IMG_DOS_CARTE : IMG_TAROT_MORT, sx);
  } else {
    drawImageShine(IMG_TAROT_MORT, (int)((t - FLIP_AT - FLIP_LEN) % 3000) / 18 - 20);
  }
}

// Respiration : intensite 25..100 %, teinte qui glisse blanc -> rouge -> blanc
// sur deux respirations. Leger decalage entre LED pour que le cadre ondule.
static void renderAmbilight(uint32_t now) {
  for (int i = 0; i < LED_STRIP_COUNT; i++) {
    float ph = (now + i * 40) * TWO_PI / AMBI_PERIOD_MS;
    uint8_t v = 64 + 191 * (0.5f + 0.5f * sinf(ph));
    uint8_t w = 255 * (0.5f + 0.5f * sinf(ph / 2));     // 255 = blanc, 0 = rouge pur
    gStrip[i] = CRGB(v, scale8(v, w), scale8(v, w));
  }
  FastLED.show();
}

// ---- Jeu TRON : moto de lumiere contre l'ordi (GAUCHE / DROITE = tourner) ----
#define TR_N       32             // grille 32x32, cellule 2x2 px
#define TR_STEP_MS 110
#define TR_END_MS  3500
const int8_t TDX[4] = {0, 1, 0, -1}, TDY[4] = {-1, 0, 1, 0};   // haut, droite, bas, gauche
uint8_t trG[TR_N][TR_N];          // 0 vide, 1 joueur, 2 ordi
int pX, pY, pD, cX, cY, cD, pTurn, trResult;   // trResult : 0 en cours, 1 gagne, 2 perdu, 3 nul
uint32_t trLast, trEndAt;

static bool trFree(int x, int y) { return x >= 0 && y >= 0 && x < TR_N && y < TR_N && !trG[y][x]; }
static int trRun(int x, int y, int d) {                  // cases libres devant, jusqu'a 8
  int n = 0;
  while (n < 8 && trFree(x + TDX[d] * (n + 1), y + TDY[d] * (n + 1))) n++;
  return n;
}

static void tronStart(uint32_t t) {
  memset(trG, 0, sizeof trG);
  pX = 4;  pY = 16; pD = 1; cX = 27; cY = 16; cD = 3; pTurn = 0; trResult = 0; trEndAt = 0; trLast = t;
  trG[pY][pX] = 1; trG[cY][cX] = 2;
}

static int cpuChoose() {                                 // ordi : tout droit, vire avant le mur/trace
  int a = trRun(cX, cY, cD), l = trRun(cX, cY, (cD + 3) & 3), r = trRun(cX, cY, (cD + 1) & 3);
  bool wantTurn = a < 3 || (esp_random() % 14 == 0 && max(l, r) >= 4);
  if (!wantTurn) return cD;
  if (l == r) return (esp_random() & 1) ? (cD + 3) & 3 : (cD + 1) & 3;
  return (l > r) ? (cD + 3) & 3 : (cD + 1) & 3;
}

static void tronScene(uint32_t t, uint8_t press) {
  if (trResult == 0) {
    if (press & B_LEFT)  pTurn = -1;
    if (press & B_RIGHT) pTurn = 1;
    if (t - trLast >= TR_STEP_MS) {
      trLast = t;
      pD = (pD + pTurn + 4) & 3; pTurn = 0;
      cD = cpuChoose();
      int nx = pX + TDX[pD], ny = pY + TDY[pD], mx = cX + TDX[cD], my = cY + TDY[cD];
      bool pDead = !trFree(nx, ny), cDead = !trFree(mx, my);
      if (nx == mx && ny == my) pDead = cDead = true;    // face a face
      if (!pDead) { pX = nx; pY = ny; trG[pY][pX] = 1; }
      if (!cDead) { cX = mx; cY = my; trG[cY][cX] = 2; }
      if (pDead || cDead) { trResult = pDead && cDead ? 3 : pDead ? 2 : 1; trEndAt = t; }
    }
  }
  uint16_t cp = matrix->color565(0, 200, 255), cc = matrix->color565(255, 110, 0);
  for (int y = 0; y < TR_N; y++) for (int x = 0; x < TR_N; x++)
    if (trG[y][x]) matrix->fillRect(x * 2, y * 2, 2, 2, trG[y][x] == 1 ? cp : cc);
  matrix->fillRect(pX * 2, pY * 2, 2, 2, WHITE); matrix->fillRect(cX * 2, cY * 2, 2, 2, YELLOW);
  if (trResult) {
    matrix->fillRect(0, 22, 64, 20, 0);
    textLine(trResult == 1 ? "GAGNE" : trResult == 2 ? "PERDU" : "NUL", 28, trResult == 1 ? YELLOW : RED, 9);
  }
}

// ---- Jeu TETRIS : GAUCHE/DROITE = deplacer, TIR = tourner, BAS ou les deux = chute rapide ----
#define TE_W 10
#define TE_H 20
#define TE_CELL 3                 // 10x20 cellules de 3 px = 30x60, centre
#define TE_X0 17
#define TE_Y0 2
const int8_t TE_SHAPE[7][4][2] = {   // I O T S Z J L, dans une boite 4x4
  {{0,1},{1,1},{2,1},{3,1}}, {{1,1},{2,1},{1,2},{2,2}}, {{0,1},{1,1},{2,1},{1,0}},
  {{1,0},{2,0},{0,1},{1,1}}, {{0,0},{1,0},{1,1},{2,1}}, {{0,0},{0,1},{1,1},{2,1}}, {{2,0},{0,1},{1,1},{2,1}}};
const uint8_t TE_RGB[7][3] = {{0,220,255},{255,220,0},{180,0,255},{0,220,0},{255,0,0},{0,60,255},{255,130,0}};
uint8_t teB[TE_H][TE_W];          // 0 vide, sinon 1 + type
int8_t  teC[4][2];                // cellules de la piece courante (boite 4x4)
int teType, teNext, teX, teY, teLines;
uint32_t teFall, teMove, teClearAt, teFull;   // teFull : lignes pleines (bits) qui clignotent
#define TE_CLEAR_MS 450

static bool teFits(const int8_t c[4][2], int ox, int oy) {
  for (int i = 0; i < 4; i++) {
    int x = ox + c[i][0], y = oy + c[i][1];
    if (x < 0 || x >= TE_W || y >= TE_H || (y >= 0 && teB[y][x])) return false;
  }
  return true;
}

static void teSpawn(uint32_t t) {
  teType = teNext; teNext = esp_random() % 7;
  memcpy(teC, TE_SHAPE[teType], sizeof teC);
  teX = 3; teY = -1; teFall = t;
  if (!teFits(teC, teX, teY)) overAt = t;
}

static void tetrisStart(uint32_t t) {
  memset(teB, 0, sizeof teB); score = 0; teLines = 0; overAt = 0; teMove = 0; teClearAt = 0;
  teNext = esp_random() % 7; teSpawn(t);
}

static void teLock(uint32_t t) {
  for (int i = 0; i < 4; i++) { int y = teY + teC[i][1]; if (y >= 0) teB[y][teX + teC[i][0]] = 1 + teType; }
  teFull = 0;
  for (int y = 0; y < TE_H; y++) {
    bool full = true;
    for (int x = 0; x < TE_W; x++) if (!teB[y][x]) full = false;
    if (full) teFull |= 1u << y;
  }
  if (teFull) teClearAt = t; else teSpawn(t);   // lignes pleines : elles clignotent d'abord
}

static void teClear(uint32_t t) {               // fin du clignotement : on retire les lignes
  int n = 0, w = TE_H - 1;
  for (int y = TE_H - 1; y >= 0; y--) {
    if (teFull >> y & 1) { n++; continue; }
    if (w != y) memcpy(teB[w], teB[y], TE_W);
    w--;
  }
  for (; w >= 0; w--) memset(teB[w], 0, TE_W);
  static const int pts[5] = {0, 100, 300, 500, 800};
  score += pts[n] * (1 + teLines / 10); teLines += n;
  teFull = 0; teClearAt = 0;
  teSpawn(t);
}

static void teCell(int px, int py, int type, int size) {
  matrix->fillRect(px, py, size, size, matrix->color565(TE_RGB[type][0], TE_RGB[type][1], TE_RGB[type][2]));
}

static void tetrisScene(uint32_t t, uint8_t btn, uint8_t press) {
  if (teClearAt) { if (t - teClearAt >= TE_CLEAR_MS) teClear(t); }
  else if (!overAt) {
    bool both = (btn & B_LEFT) && (btn & B_RIGHT);
    if (press & B_FIRE) {                                   // rotation (+ petit decalage si contre un mur)
      int8_t r[4][2];
      for (int i = 0; i < 4; i++) { r[i][0] = 3 - teC[i][1]; r[i][1] = teC[i][0]; }
      for (int k : {0, -1, 1, -2, 2}) if (teFits(r, teX + k, teY)) { memcpy(teC, r, sizeof r); teX += k; break; }
    }
    if (!both && (btn & (B_LEFT | B_RIGHT)) && (press || t - teMove > 130)) {
      int d = (btn & B_RIGHT) ? 1 : -1;
      if (teFits(teC, teX + d, teY)) teX += d;
      teMove = t;
    }
    uint32_t gap = (both || (btn & B_DOWN)) ? 40 : max(90, 520 - 45 * (teLines / 10));
    if (t - teFall >= gap) {
      teFall = t;
      if (teFits(teC, teX, teY + 1)) teY++; else teLock(t);
    }
  }
  if (overAt) { drawGameOver(t - overAt); return; }
  matrix->drawRect(TE_X0 - 1, TE_Y0 - 1, TE_W * TE_CELL + 2, TE_H * TE_CELL + 2, matrix->color565(70, 70, 70));
  for (int y = 0; y < TE_H; y++) for (int x = 0; x < TE_W; x++)
    if (teB[y][x]) {
      if (teFull >> y & 1) {                    // ligne pleine : blanc / eteint, 75 ms
        if ((t - teClearAt) / 75 % 2 == 0) matrix->fillRect(TE_X0 + x * TE_CELL, TE_Y0 + y * TE_CELL, TE_CELL - 1, TE_CELL - 1, WHITE);
      } else teCell(TE_X0 + x * TE_CELL, TE_Y0 + y * TE_CELL, teB[y][x] - 1, TE_CELL - 1);
    }
  if (!teClearAt) for (int i = 0; i < 4; i++) if (teY + teC[i][1] >= 0)
    teCell(TE_X0 + (teX + teC[i][0]) * TE_CELL, TE_Y0 + (teY + teC[i][1]) * TE_CELL, teType, TE_CELL - 1);
  for (int i = 0; i < 4; i++) teCell(51 + TE_SHAPE[teNext][i][0] * 3, 4 + TE_SHAPE[teNext][i][1] * 3, teNext, 2);   // prochaine piece
  char buf[6]; snprintf(buf, sizeof buf, "%d", teLines);
  matrix->setTextColor(WHITE); matrix->setCursor(51, 22); matrix->print(buf);
}

// ---- Selection du jeu + etat : demo -> menu -> jeu ----
enum { M_DEMO, M_MENU, M_INV, M_TRON, M_TET };
#define NGAMES 3
const char *const GAME_NAME[NGAMES] = {"INVADERS", "TRON", "TETRIS"};
static int  mode = M_DEMO, sel = 0;
static uint32_t lastPress = 0;
static uint8_t  prevBtn = 0;

static void sceneMenu(uint32_t t) {
  textLine("CHOIX", 4, WHITE, 9);
  for (int i = 0; i < NGAMES; i++) {
    textLine(GAME_NAME[i], 18 + i * 11, i == sel ? YELLOW : matrix->color565(90, 90, 90), 9);
    if (i == sel && (t / 300) & 1) { matrix->drawPixel(4, 21 + i * 11, YELLOW); matrix->drawPixel(5, 22 + i * 11, YELLOW); matrix->drawPixel(4, 23 + i * 11, YELLOW); }
  }
  textLine("TIR=OK", 54, WHITE, 9);
}

static bool gameStep(uint32_t now) {
  uint8_t btn = (padAt && now - padAt < 300) ? padBtn : 0;   // manette muette = rien d'appuye
  uint8_t press = btn & ~prevBtn; prevBtn = btn;
  if (btn) lastPress = now;
  if (mode == M_DEMO) { if (!press) return false; mode = M_MENU; sel = 0; return true; }
  bool over = ((mode == M_INV || mode == M_TET) && overAt && now - overAt > GAMEOVER_MS) || (mode == M_TRON && trEndAt && now - trEndAt > TR_END_MS);
  if (over || now - lastPress > PAD_IDLE_MS) {
    mode = M_DEMO; playing = false; lastT = UINT32_MAX; return false;   // retour diaporama
  }
  if (mode == M_MENU) {
    if (press & (B_LEFT | B_UP))    sel = (sel + NGAMES - 1) % NGAMES;
    if (press & (B_RIGHT | B_DOWN)) sel = (sel + 1) % NGAMES;
    if (press & B_FIRE) {
      if (sel == 0) { mode = M_INV; gameStart(now); }
      else if (sel == 1) { mode = M_TRON; tronStart(now); }
      else { mode = M_TET; tetrisStart(now); }
    }
    sceneMenu(now);
  } else if (mode == M_INV) sceneInvaders(now, btn);
  else if (mode == M_TRON) tronScene(now, press);
  else tetrisScene(now, btn, press);
  return true;
}

void loop() {
  if (millis() - lastFlipAt < FLIP_SETTLE_MS) { delay(1); return; }
  uint32_t now = millis(), t = now % SCENE_MS;
  matrix->clearScreen();
  if (!gameStep(now)) switch ((now / SCENE_MS) % 7) {
    case 0: sceneSuits(now); break;
    case 1: sceneRain(t); break;
    case 2: sceneCard(t); break;
    case 3: sceneMusee(t); break;
    case 4: sceneInvaders(t, 0); break;
    case 5: sceneTirage(t); break;
    default: sceneContinued(t); break;
  }
  matrix->flipDMABuffer(); lastFlipAt = millis();
  renderAmbilight(now);
}
