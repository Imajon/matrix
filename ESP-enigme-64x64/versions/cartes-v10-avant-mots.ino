/*
 * JEUX 64x64 — diaporama = effets de demo de matrice_controle (POINTS, CARACT, CUBE), ~18 s chacun.
 * JEU : un appui sur la manette ESP-NOW (cartes_manette : GAUCHE 12, TIR 14, DROITE 27)
 * interrompt le diaporama et ouvre le menu (gauche/droite ou haut/bas = choisir, tir = lancer) :
 * INVADERS (3 vies, score), TRON (1 joueur contre l'ordi, trait de 1 px, joystick 4 directions),
 * TETRIS (gauche/droite = deplacer, tir = tourner, bas ou gauche+droite = chute rapide)
 * ou PLATEFORME (gauche/droite = courir, tir ou haut = sauter, 3 vies).
 * Retour au diaporama apres GAME OVER ou PAD_IDLE_MS sans appui.
 * ESP32-S3 + Seengreat v2 + dalle 64x64. Formes calculees (pas de bitmap).
 */
#include <Arduino.h>
#include <ESP32-HUB75-MatrixPanel-I2S-DMA.h>
#include <FastLED.h>
#include <WiFi.h>
#include <esp_now.h>
#include <esp_wifi.h>

#define GLOBAL_BRIGHTNESS 90
#define FLIP_SETTLE_MS    24      // > 1 cycle d'affichage apres chaque flip (cf. enigme_64x64)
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

// Ecrit `str` centre a la ligne y, limite a `*budget` lettres (machine a ecrire).
static int textLine(const char *str, int y, uint16_t col, int budget) {
  int n = strlen(str), shown = constrain(budget, 0, n);
  int x = (64 - (n * 6 - 1)) / 2;
  matrix->setTextColor(col); matrix->setCursor(x, y);
  for (int i = 0; i < shown; i++) matrix->write(str[i]);
  return x;
}
static uint32_t hash32(uint32_t x) { x ^= x >> 16; x *= 0x7feb352d; x ^= x >> 15; x *= 0x846ca68b; return x ^ (x >> 16); }
// ---- Diaporama : effets de demo de matrice-duel/matrice_controle (POINTS, CARACT, CUBE) ----
// Portage tel quel (monochrome), cadence d'origine 50 images/s : tf = millis()/20,
// dStep = images de 20 ms ecoulees depuis le dernier rendu (les effets a phase cumulee
// gardent ainsi leur vitesse meme si cette boucle tourne moins vite).
#define PANEL_W 64
#define PANEL_H 64
#define DEMO_CYCLE_FRAMES 900    // ~18 s par effet avant de changer, fondu de 40 images
static float dStep = 1;
static inline float clampf(float x,float a,float b){ return x<a?a:(x>b?b:x); }
static inline uint8_t V255(float f){ return (uint8_t)clampf(f,0,255); }
static inline void px(int x,int y,float v){
  if((unsigned)x>=(unsigned)PANEL_W || (unsigned)y>=(unsigned)PANEL_H) return;
  uint8_t g=V255(v); matrix->drawPixelRGB888(x,y,g,g,g);
}
// ─── Effets DEMO (monochromes, plein cadre) ──────────────────────────────
//  Trois effets seulement : POINTS (billes a rebond), CARACT et CUBE.
//  (ONDE, BANDES et PLASMA ont ete retires.) Tous dessinent via px() : niveau
//  de gris 0..255, `dim` = fondu de transition applique par demoRender().

// 0 : POINTS VERTICAUX A REBOND — des billes tombent et rebondissent sur le sol.
//  Chaque colonne a sa propre periode ; la hauteur suit une parabole (0 au sol,
//  1 au sommet) -> mouvement de rebond. Tout est fonction de tf : les 4 dalles
//  affichent EXACTEMENT la meme chose. Remplace l'ancien effet ONDE.
#define PTS_COLS 7
static void demoPoints(uint32_t tf,float dim){
  const int floorY=PANEL_H-3, topY=6;
  for(int x=0;x<PANEL_W;x++) px(x,floorY+2, 28.0f*dim);          // sol discret
  for(int c=0;c<PTS_COLS;c++){
    int cx = 5 + c*((PANEL_W-10)/(PTS_COLS-1));
    float per = 52.0f + 9.0f*((c*5)%7);                          // periode propre
    float u   = fmodf(tf/per + c*0.37f, 1.0f);                   // phase 0..1
    float h   = 1.0f-(2.0f*u-1.0f)*(2.0f*u-1.0f);                // parabole de rebond
    float y   = floorY - h*(floorY-topY);
    int   dir = (4.0f*u-2.0f) > 0 ? 1 : -1;                      // sens (derivee de h)
    for(int k=4;k>=0;k--){                                       // trainee derriere la bille
      int   yy = (int)y - dir*k;
      float f  = 1.0f-(float)k/5.0f;
      px(cx,   yy, 235.0f*f*f*dim);
      px(cx+1, yy, 120.0f*f*f*dim);                              // bille large de 2 px
    }
  }
}

// ─── Police 5x7 (portee de matrice_effets) ────────────────────────────
// Indexee par ASCII 32..90 (espace -> 'Z'), 7 octets par glyphe, bits 4..0 = les
// 5 colonnes de gauche a droite. Les caracteres hors table restent vides.
const uint8_t FONT5x7[59][7] PROGMEM = {
    {0,0,0,0,0,0,0},                                    // 32 espace
    {0x04,0x04,0x04,0x04,0x04,0x00,0x04},               // 33 !
    {0,0,0,0,0,0,0},                                    // 34 "
    {0x0A,0x0A,0x1F,0x0A,0x1F,0x0A,0x0A},               // 35 #
    {0,0,0,0,0,0,0},                                    // 36 $
    {0,0,0,0,0,0,0},                                    // 37 %
    {0,0,0,0,0,0,0},                                    // 38 &
    {0,0,0,0,0,0,0},                                    // 39 '
    {0,0,0,0,0,0,0},                                    // 40 (
    {0,0,0,0,0,0,0},                                    // 41 )
    {0x00,0x04,0x15,0x0E,0x15,0x04,0x00},               // 42 *
    {0x00,0x04,0x04,0x1F,0x04,0x04,0x00},               // 43 +
    {0,0,0,0,0,0,0},                                    // 44 ,
    {0x00,0x00,0x00,0x1F,0x00,0x00,0x00},               // 45 -
    {0x00,0x00,0x00,0x00,0x00,0x06,0x06},               // 46 .
    {0x01,0x02,0x02,0x04,0x08,0x08,0x10},               // 47 /
    {0x0E,0x11,0x13,0x15,0x19,0x11,0x0E},               // 48 0
    {0x04,0x0C,0x04,0x04,0x04,0x04,0x0E},               // 49 1
    {0x0E,0x11,0x01,0x02,0x04,0x08,0x1F},               // 50 2
    {0x1F,0x02,0x04,0x02,0x01,0x11,0x0E},               // 51 3
    {0x02,0x06,0x0A,0x12,0x1F,0x02,0x02},               // 52 4
    {0x1F,0x10,0x1E,0x01,0x01,0x11,0x0E},               // 53 5
    {0x06,0x08,0x10,0x1E,0x11,0x11,0x0E},               // 54 6
    {0x1F,0x01,0x02,0x04,0x08,0x08,0x08},               // 55 7
    {0x0E,0x11,0x11,0x0E,0x11,0x11,0x0E},               // 56 8
    {0x0E,0x11,0x11,0x0F,0x01,0x02,0x0C},               // 57 9
    {0,0,0,0,0,0,0},                                    // 58 :
    {0,0,0,0,0,0,0},                                    // 59 ;
    {0x02,0x04,0x08,0x10,0x08,0x04,0x02},               // 60 <
    {0x00,0x00,0x1F,0x00,0x1F,0x00,0x00},               // 61 =
    {0x08,0x04,0x02,0x01,0x02,0x04,0x08},               // 62 >
    {0x0E,0x11,0x01,0x02,0x04,0x00,0x04},               // 63 ?
    {0,0,0,0,0,0,0},                                    // 64 @
    {0x0E,0x11,0x11,0x1F,0x11,0x11,0x11},               // 65 A
    {0x1E,0x11,0x11,0x1E,0x11,0x11,0x1E},               // 66 B
    {0x0E,0x11,0x10,0x10,0x10,0x11,0x0E},               // 67 C
    {0x1E,0x11,0x11,0x11,0x11,0x11,0x1E},               // 68 D
    {0x1F,0x10,0x10,0x1E,0x10,0x10,0x1F},               // 69 E
    {0x1F,0x10,0x10,0x1E,0x10,0x10,0x10},               // 70 F
    {0x0E,0x11,0x10,0x17,0x11,0x11,0x0F},               // 71 G
    {0x11,0x11,0x11,0x1F,0x11,0x11,0x11},               // 72 H
    {0x0E,0x04,0x04,0x04,0x04,0x04,0x0E},               // 73 I
    {0x07,0x02,0x02,0x02,0x02,0x12,0x0C},               // 74 J
    {0x11,0x12,0x14,0x18,0x14,0x12,0x11},               // 75 K
    {0x10,0x10,0x10,0x10,0x10,0x10,0x1F},               // 76 L
    {0x11,0x1B,0x15,0x15,0x11,0x11,0x11},               // 77 M
    {0x11,0x11,0x19,0x15,0x13,0x11,0x11},               // 78 N
    {0x0E,0x11,0x11,0x11,0x11,0x11,0x0E},               // 79 O
    {0x1E,0x11,0x11,0x1E,0x10,0x10,0x10},               // 80 P
    {0x0E,0x11,0x11,0x11,0x15,0x12,0x0D},               // 81 Q
    {0x1E,0x11,0x11,0x1E,0x14,0x12,0x11},               // 82 R
    {0x0F,0x10,0x10,0x0E,0x01,0x01,0x1E},               // 83 S
    {0x1F,0x04,0x04,0x04,0x04,0x04,0x04},               // 84 T
    {0x11,0x11,0x11,0x11,0x11,0x11,0x0E},               // 85 U
    {0x11,0x11,0x11,0x11,0x11,0x0A,0x04},               // 86 V
    {0x11,0x11,0x11,0x15,0x15,0x1B,0x11},               // 87 W
    {0x11,0x11,0x0A,0x04,0x0A,0x11,0x11},               // 88 X
    {0x11,0x11,0x0A,0x04,0x04,0x04,0x04},               // 89 Y
    {0x1F,0x01,0x02,0x04,0x08,0x10,0x1F},               // 90 Z
};

// Dessine un glyphe 5x7 au coin (x,y), au niveau v.
static void chDraw(int x,int y,char c,float v){
  if(c>='a' && c<='z') c-=32;
  if(c<32 || c>90) return;
  const uint8_t* g = FONT5x7[(uint8_t)c-32];
  for(int row=0;row<7;row++){
    uint8_t bits = pgm_read_byte(&g[row]);
    for(int col=0;col<5;col++) if(bits & (0x10>>col)) px(x+col,y+row,v);
  }
}

// 1 : CARACT — un GRAND TABLEAU de texte FIXE, survole par une camera erratique.
//  Les lettres ne clignotent jamais : le seul mouvement est la translation (en
//  diagonale) de la camera au-dessus du tableau, qui s'enroule (torique) pour
//  que la promenade soit infinie. Le texte est PERSONNALISABLE ci-dessous.
static const char CARACT_TXT[] =
    "LE PASSE N EST PAS, MAIS IL PEUT SE PEINDRE,"
    "ET DANS UN VIVANT SOUVENIR SE VOIR ;"
    "L AVENIR N EST PAS, MAIS IL PEUT SE FEINDRE"
    "SOUS LES TRAITS BRILLANTS D UN CREDULE ESPOIR !";
#define CH_CW 6
#define CH_CH 8
#define CH_BOARD_COLS 16                 // largeur du tableau, en caracteres
static float chEX=0, chEY=0, chVX=0.7f, chVY=0.6f;
static uint32_t chDirNext=0;
static inline float wrapf(float v,float size){ v=fmodf(v,size); return v<0? v+size : v; }
static void demoCaract(uint32_t tf,float dim){
  // Camera : direction ERRATIQUE, mais toujours DIAGONALE (|vx| ~ |vy|).
  if(tf >= chDirNext){
    int sx=random(2)?1:-1, sy=random(2)?1:-1;
    chVX = sx*(0.5f + random(0,501)/1000.0f);
    chVY = sy*(0.5f + random(0,501)/1000.0f);
    chDirNext = tf + random(40,110);              // ~0.8 a 2.2 s a 50 img/s
  }
  chEX += chVX*0.55f*dStep; chEY += chVY*0.55f*dStep;         // pas de gigue -> lettres stables
  int len=(int)strlen(CARACT_TXT), cols=CH_BOARD_COLS;
  int rows=(len+cols-1)/cols; if(rows<8) rows=8;
  int boardW=cols*CH_CW, boardH=rows*CH_CH;
  float camX=wrapf(chEX,(float)boardW), camY=wrapf(chEY,(float)boardH);
  // Enroulement 2x2 : une case sortie par un bord revient par l'oppose.
  for(int r=0;r<rows;r++) for(int c=0;c<cols;c++){
    int ti=r*cols+c; char ch=(ti<len)? CARACT_TXT[ti] : ' ';
    if(ch==' ') continue;
    float v=(185 + ((c*7+r*13)%5)*12) * dim;      // niveau FIXE par case
    int gx0=c*CH_CW, gy0=r*CH_CH;
    for(int wx=0;wx<2;wx++) for(int wy=0;wy<2;wy++){
      int sx=gx0-(int)camX+wx*boardW, sy=gy0-(int)camY+wy*boardH;
      if(sx>-CH_CW && sx<PANEL_W && sy>-CH_CH && sy<PANEL_H) chDraw(sx,sy,ch,v);
    }
  }
}

// 2 : CUBE — cube central plein d'ou naissent des carres qui s'etendent en
//  s'estompant (contour double -> aspect floute, comme un halo).
static const int CCX = PANEL_W/2, CCY = PANEL_H/2;
static void chSquare(int cx,int cy,int side,float v){
  if(side<1) return;
  int h=side/2, l=cx-h, r=cx+h, t=cy-h, b=cy+h;
  for(int x=l;x<=r;x++){ px(x,t,v); px(x,b,v); }
  for(int y=t;y<=b;y++){ px(l,y,v); px(r,y,v); }
}
static float cubePh=0;
static void demoCube(uint32_t tf,float dim){
  cubePh += 0.25f*dStep;
  const int base=12, h=base/2;                    // taille du coeur plein
  for(int y=-h;y<=h;y++) for(int x=-h;x<=h;x++) px(CCX+x,CCY+y, 235.0f*dim);
  const float period=14.0f;
  for(int k=0;k<4;k++){
    float r=fmodf(cubePh + k*(period/4), period);
    int side=base+(int)(r*3.0f);
    float f=1.0f-r/period, v=120.0f*f*f*dim;
    chSquare(CCX,CCY,side,   v);
    chSquare(CCX,CCY,side+1, v*0.6f);             // contour epais -> halo floute
  }
}

static void demoRender(int which,uint32_t tf,float dim){
  switch(which%3){
    case 0:  demoPoints(tf,dim); break;
    case 1:  demoCaract(tf,dim); break;   // CARACT : conserve en boucle autonome
    default: demoCube(tf,dim);   break;
  }
}

static void sceneDemo(uint32_t now) {
  static uint32_t lastTf = 0;
  uint32_t tf = now / 20;
  dStep = constrain((int)(tf - lastTf), 0, 5); lastTf = tf;
  uint32_t idx = tf / DEMO_CYCLE_FRAMES, into = tf % DEMO_CYCLE_FRAMES;
  float fade = into < 40 ? into / 40.0f : into > DEMO_CYCLE_FRAMES - 40 ? (DEMO_CYCLE_FRAMES - into) / 40.0f : 1.0f;
  demoRender((int)idx, tf, fade);
}

// ---- Jeu Space Invaders en symboles ----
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
#define TR_N       64             // grille 64x64 : trait de 1 px
#define TR_STEP_MS 38             // 1 px tous les 38 ms (~26 px/s), cadence sur l'horloge
#define TR_END_MS  3500
const int8_t TDX[4] = {0, 1, 0, -1}, TDY[4] = {-1, 0, 1, 0};   // haut, droite, bas, gauche
uint8_t trG[TR_N][TR_N];          // 0 vide, 1 joueur, 2 ordi
int pX, pY, pD, cX, cY, cD, pTurn, trResult;   // trResult : 0 en cours, 1 gagne, 2 perdu, 3 nul
uint32_t trLast, trEndAt;

static bool trFree(int x, int y) { return x >= 0 && y >= 0 && x < TR_N && y < TR_N && !trG[y][x]; }
static int trRun(int x, int y, int d) {                  // cases libres devant, jusqu'a 16
  int n = 0;
  while (n < 16 && trFree(x + TDX[d] * (n + 1), y + TDY[d] * (n + 1))) n++;
  return n;
}

static void tronStart(uint32_t t) {
  memset(trG, 0, sizeof trG);
  pX = 8;  pY = 32; pD = 1; cX = 55; cY = 32; cD = 3; pTurn = -1; trResult = 0; trEndAt = 0; trLast = t;
  trG[pY][pX] = 1; trG[cY][cX] = 2;
}

static int cpuChoose() {                                 // ordi : tout droit, vire avant le mur/trace
  int a = trRun(cX, cY, cD), l = trRun(cX, cY, (cD + 3) & 3), r = trRun(cX, cY, (cD + 1) & 3);
  bool wantTurn = a < 4 || (esp_random() % 40 == 0 && max(l, r) >= 8);
  if (!wantTurn) return cD;
  if (l == r) return (esp_random() & 1) ? (cD + 3) & 3 : (cD + 1) & 3;
  return (l > r) ? (cD + 3) & 3 : (cD + 1) & 3;
}

static void tronScene(uint32_t t, uint8_t btn) {   // direction tenue = direction voulue (absolue)
  if (trResult == 0) {
    if (btn & B_UP) pTurn = 0; else if (btn & B_RIGHT) pTurn = 1; else if (btn & B_DOWN) pTurn = 2; else if (btn & B_LEFT) pTurn = 3;
    if (t - trLast > 4 * TR_STEP_MS) trLast = t - TR_STEP_MS;   // hoquet : pas de rafale
    while (trResult == 0 && t - trLast >= TR_STEP_MS) {         // rattrape si l'image a pris du retard
      trLast += TR_STEP_MS;
      if (pTurn >= 0 && pTurn != ((pD + 2) & 3)) pD = pTurn;   // demi-tour interdit
      pTurn = -1;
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
    if (trG[y][x]) matrix->drawPixel(x, y, trG[y][x] == 1 ? cp : cc);
  matrix->drawPixel(pX, pY, WHITE); matrix->drawPixel(cX, cY, YELLOW);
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
#define TE_DROP_MS  380           // onde de choc d'une piece posee en chute rapide
uint32_t teDropAt;                // 0 = pas d'onde en cours
int teDropY, teDropType;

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
  memset(teB, 0, sizeof teB); score = 0; teLines = 0; overAt = 0; teMove = 0; teClearAt = 0; teDropAt = 0;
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
    bool fast = both || (btn & B_DOWN);
    uint32_t gap = fast ? 40 : max(90, 520 - 45 * (teLines / 10));
    if (t - teFall >= gap) {
      teFall = t;
      if (teFits(teC, teX, teY + 1)) teY++;
      else {
        if (fast) {                                         // pose rapide : onde de choc a sa hauteur
          int b = 0; for (int i = 0; i < 4; i++) b = max(b, (int)teC[i][1]);
          teDropAt = t; teDropY = TE_Y0 + (teY + b) * TE_CELL + 1; teDropType = teType;
        }
        teLock(t);
      }
    }
  }
  if (overAt) { drawGameOver(t - overAt); return; }
  // Filigrane : le score en grand, tres sombre, derriere le puits.
  char buf[8]; snprintf(buf, sizeof buf, "%d", score);
  matrix->setTextSize(2); matrix->setTextColor(matrix->color565(28, 28, 40));
  matrix->setCursor((64 - (int)strlen(buf) * 12 + 2) / 2, 25); matrix->print(buf); matrix->setTextSize(1);
  uint16_t wall = matrix->color565(45, 45, 55);
  matrix->drawFastVLine(TE_X0 - 1, TE_Y0, TE_H * TE_CELL, wall); matrix->drawFastVLine(TE_X0 + TE_W * TE_CELL - 1, TE_Y0, TE_H * TE_CELL, wall);
  for (int y = 0; y < TE_H; y++) for (int x = 0; x < TE_W; x++)
    if (teB[y][x]) {
      if (teFull >> y & 1) {                    // ligne pleine : blanc / eteint, 75 ms
        if ((t - teClearAt) / 75 % 2 == 0) matrix->fillRect(TE_X0 + x * TE_CELL, TE_Y0 + y * TE_CELL, TE_CELL - 1, TE_CELL - 1, WHITE);
      } else teCell(TE_X0 + x * TE_CELL, TE_Y0 + y * TE_CELL, teB[y][x] - 1, TE_CELL - 1);
    }
  if (!teClearAt) for (int i = 0; i < 4; i++) if (teY + teC[i][1] >= 0)
    teCell(TE_X0 + (teX + teC[i][0]) * TE_CELL, TE_Y0 + (teY + teC[i][1]) * TE_CELL, teType, TE_CELL - 1);

  // Colonnes libres a gauche (1..15) et a droite (48..62) : effets.
  const int L1 = TE_X0 - 2, R0 = TE_X0 + TE_W * TE_CELL;     // bords interieurs des zones libres
  float boost = 0;
  if (teClearAt) {                              // lignes pleines : faisceaux qui jaillissent vers les bords
    float p = min(1.0f, (t - teClearAt) / (float)TE_CLEAR_MS), f = 1 - p;
    int len = 15 * min(1.0f, p * 2.5f);
    for (int y = 0; y < TE_H; y++) if (teFull >> y & 1) {
      CRGB c = CHSV(y * 23 + t / 4, 120, 255);
      uint16_t col = matrix->color565(c.r * f, c.g * f, c.b * f);
      for (int k = 0; k < TE_CELL - 1; k++) {
        int yy = TE_Y0 + y * TE_CELL + k;
        matrix->drawFastHLine(L1 - len + 1, yy, len, col); matrix->drawFastHLine(R0, yy, len, col);
      }
      int sx = len - 1;                         // etincelle en tete de faisceau
      matrix->drawPixel(L1 - sx, TE_Y0 + y * TE_CELL - 1, WHITE); matrix->drawPixel(R0 + sx, TE_Y0 + y * TE_CELL + 2, WHITE);
    }
    boost = f;
  }
  if (teDropAt && t - teDropAt < TE_DROP_MS) {  // pose rapide : onde qui s'ecarte en haut et en bas
    float p = (t - teDropAt) / (float)TE_DROP_MS, f = (1 - p) * (1 - p);
    const uint8_t *rgb = TE_RGB[teDropType];
    uint16_t col = matrix->color565(rgb[0] * f, rgb[1] * f, rgb[2] * f), hot = matrix->color565(255 * f, 255 * f, 255 * f);
    int r = p * 26, w = 15 * (1 - p) + 1;
    for (int d : {-r, r}) {
      int yy = teDropY + d;
      if (yy < 1 || yy > 62) continue;
      matrix->drawFastHLine(L1 - 14, yy, 15, col); matrix->drawFastHLine(R0, yy, 15, col);
    }
    matrix->drawFastHLine(L1 - w + 1, teDropY, w, hot); matrix->drawFastHLine(R0, teDropY, w, hot);   // eclat au point d'impact
    boost = max(boost, 0.6f * (1 - p));
  } else teDropAt = 0;

  // Cadre = toute la matrice : il pulse aux couleurs de la piece, plus vite avec le niveau.
  float period = max(450, 1300 - 90 * (teLines / 10));
  float v = min(1.0f, 0.3f + 0.22f * sinf(t * TWO_PI / period) + boost);
  const uint8_t *rgb = TE_RGB[teType];
  auto ch = [&](int i) { return (uint8_t)min(255.0f, rgb[i] * v + 128 * boost); };   // boost -> vers le blanc
  matrix->drawRect(0, 0, 64, 64, matrix->color565(ch(0), ch(1), ch(2)));
}

// ---- Jeu PLATEFORME : GAUCHE/DROITE = courir, TIR ou HAUT = sauter (maintenu = plus haut) ----
// Niveau infini calcule (pas de tableau) : troncons de 16 px, sol a 4 hauteurs, trous, pieces.
#define PL_SEG    16
#define PL_RUN    0.04f           // px/ms
#define PL_GRAV   0.0004f         // px/ms^2
#define PL_JUMP   0.115f          // px/ms -> saut de ~16 px de haut, ~22 px de long
#define PL_W 3
#define PL_H 5
float plX, plY, plVy, plSafeX;
bool  plGround;
int   plBest;
uint32_t plLast, plHitAt;
uint32_t plGot[8];                // pieces deja prises (numero de troncon + 1, anneau)

static uint32_t plHash(int seg) { return hash32(seg * 2654435761u + 17); }
static int plTop(int wx) {        // haut du sol a la colonne wx (64 = trou)
  if (wx < 0) return 0;           // mur a gauche du depart
  int seg = wx / PL_SEG; uint32_t h = plHash(seg);
  if (seg < 3) return 48;
  if (h % 4 == 0 && plHash(seg - 1) % 4) return 64;   // jamais deux trous de suite
  return 40 + (h >> 4) % 4 * 4;
}
static bool plSolid(float x, float y) {
  int c0 = floorf(x), yb = floorf(y) + PL_H - 1;
  for (int c = c0; c < c0 + PL_W; c++) if (yb >= plTop(c)) return true;
  return false;
}
static bool plCoin(int seg) { return seg >= 2 && plTop(seg * PL_SEG + 8) < 64 && (plHash(seg) >> 8) % 3 == 0; }

static void platStart(uint32_t t) {
  plX = 10; plY = 48 - PL_H; plVy = 0; plSafeX = plX; plGround = true; plBest = 0; plHitAt = 0;
  score = 0; lives = 3; overAt = 0; plLast = t; memset(plGot, 0, sizeof plGot);
}

static void platScene(uint32_t t, uint8_t btn, uint8_t press) {
  float dt = min<uint32_t>(t - plLast, 40); plLast = t;
  if (!overAt) {
    float dx = ((btn & B_RIGHT) ? PL_RUN : 0) - ((btn & B_LEFT) ? PL_RUN : 0);
    if (!plSolid(plX + dx * dt, plY)) plX += dx * dt;
    if ((press & (B_FIRE | B_UP)) && plGround) plVy = -PL_JUMP;
    if (plVy < -0.04f && !(btn & (B_FIRE | B_UP))) plVy = -0.04f;   // relache = saut court
    plVy += PL_GRAV * dt;
    float ny = plY + plVy * dt;
    plGround = false;
    if (plVy > 0 && plSolid(plX, ny)) {                     // atterrissage
      int c0 = floorf(plX), top = 64;
      for (int c = c0; c < c0 + PL_W; c++) top = min(top, plTop(c));
      plY = top - PL_H; plVy = 0; plGround = true;
      if (plTop(c0) < 64 && plTop(c0 + PL_W - 1) < 64) plSafeX = c0;
    } else if (plVy < 0 && plSolid(plX, ny)) plVy = 0;      // tete contre une marche
    else plY = ny;
    int seg = (int)(plX + 1) / PL_SEG, coinX = seg * PL_SEG + 8;   // piece au milieu du troncon
    if (plCoin(seg) && plGot[seg & 7] != (uint32_t)seg + 1 && fabsf(plX + 1 - coinX) < 3 &&
        fabsf(plY + 2 - (plTop(coinX) - 9)) < 4) { plGot[seg & 7] = seg + 1; score += 50; }
    if ((int)plX / 4 > plBest) { score += (int)plX / 4 - plBest; plBest = (int)plX / 4; }
    if (plY > 66) {                                         // chute dans un trou
      plHitAt = t;
      if (--lives <= 0) overAt = t;
      else { plX = plSafeX; plY = plTop(plSafeX) - PL_H - 8; plVy = 0; }
    }
  }
  if (overAt) { drawGameOver(t - overAt); return; }
  int cam = max(0, (int)plX - 24);
  uint16_t grass = matrix->color565(40, 200, 40), dirt = matrix->color565(110, 60, 20);
  for (int x = 0; x < 64; x++) {
    int top = plTop(cam + x);
    if (top < 64) { matrix->drawFastVLine(x, top + 1, 63 - top, dirt); matrix->drawPixel(x, top, grass); }
  }
  for (int seg = cam / PL_SEG; seg <= (cam + 63) / PL_SEG; seg++)
    if (plCoin(seg) && plGot[seg & 7] != (uint32_t)seg + 1) {
      int cx = seg * PL_SEG + 8 - cam, cy = plTop(seg * PL_SEG + 8) - 9;
      if ((t / 250 + seg) & 1) matrix->fillRect(cx - 1, cy - 1, 2, 3, YELLOW); else matrix->drawFastVLine(cx, cy - 1, 3, YELLOW);
    }
  bool blink = plHitAt && t - plHitAt < 800 && ((t - plHitAt) / 100) & 1;
  if (!blink) { int x = plX - cam, y = plY; matrix->fillRect(x, y + 1, PL_W, PL_H - 1, WHITE); matrix->drawFastHLine(x, y, PL_W, RED); }
  char buf[8]; snprintf(buf, sizeof buf, "%d", score);
  matrix->setTextColor(WHITE); matrix->setCursor(1, 1); matrix->print(buf);
  for (int i = 0; i < lives; i++) { matrix->drawPixel(62 - i * 3, 1, RED); matrix->drawPixel(61 - i * 3, 1, RED); }
}

// ---- Selection du jeu + etat : demo -> menu -> jeu ----
enum { M_DEMO, M_MENU, M_INV, M_TRON, M_TET, M_PLAT };
#define NGAMES 4
const char *const GAME_NAME[NGAMES] = {"INVADERS", "TRON", "TETRIS", "PLATEFORME"};
static int  mode = M_DEMO, sel = 0;
static uint32_t lastPress = 0;
static uint8_t  prevBtn = 0;

static void sceneMenu(uint32_t t) {
  textLine("CHOIX", 2, WHITE, 9);
  for (int i = 0; i < NGAMES; i++) {
    int y = 14 + i * 10;
    textLine(GAME_NAME[i], y, i == sel ? YELLOW : matrix->color565(90, 90, 90), 10);
    if (i == sel && (t / 300) & 1 && strlen(GAME_NAME[i]) < 10) { matrix->drawPixel(1, y + 2, YELLOW); matrix->drawPixel(2, y + 3, YELLOW); matrix->drawPixel(1, y + 4, YELLOW); }
  }
  textLine("TIR=OK", 56, WHITE, 9);
}

static bool gameStep(uint32_t now) {
  uint8_t btn = (padAt && now - padAt < 300) ? padBtn : 0;   // manette muette = rien d'appuye
  uint8_t press = btn & ~prevBtn; prevBtn = btn;
  if (btn) lastPress = now;
  if (mode == M_DEMO) { if (!press) return false; mode = M_MENU; sel = 0; return true; }
  bool over = ((mode == M_INV || mode == M_TET || mode == M_PLAT) && overAt && now - overAt > GAMEOVER_MS) || (mode == M_TRON && trEndAt && now - trEndAt > TR_END_MS);
  if (over || now - lastPress > PAD_IDLE_MS) {
    mode = M_DEMO; playing = false; lastT = UINT32_MAX; return false;   // retour diaporama
  }
  if (mode == M_MENU) {
    if (press & (B_LEFT | B_UP))    sel = (sel + NGAMES - 1) % NGAMES;
    if (press & (B_RIGHT | B_DOWN)) sel = (sel + 1) % NGAMES;
    if (press & B_FIRE) {
      if (sel == 0) { mode = M_INV; gameStart(now); }
      else if (sel == 1) { mode = M_TRON; tronStart(now); }
      else if (sel == 2) { mode = M_TET; tetrisStart(now); }
      else { mode = M_PLAT; platStart(now); }
    }
    sceneMenu(now);
  } else if (mode == M_INV) sceneInvaders(now, btn);
  else if (mode == M_TRON) tronScene(now, btn);
  else if (mode == M_TET) tetrisScene(now, btn, press);
  else platScene(now, btn, press);
  return true;
}

void loop() {
  if (millis() - lastFlipAt < FLIP_SETTLE_MS) { delay(1); return; }
  uint32_t now = millis();
  matrix->clearScreen();
  if (!gameStep(now)) sceneDemo(now);
  matrix->flipDMABuffer(); lastFlipAt = millis();
  renderAmbilight(now);
}
