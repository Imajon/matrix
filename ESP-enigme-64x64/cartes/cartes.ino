/*
 * JEUX 64x64 — diaporama = effets de demo de matrice_controle (POINTS, CARACT, CUBE), ~18 s chacun.
 * JEU : un appui sur la manette ESP-NOW (cartes_manette : GAUCHE 12, TIR 14, DROITE 27)
 * interrompt le diaporama et ouvre le menu (gauche/droite ou haut/bas = choisir, tir = lancer) :
 * INVADERS (3 vies, score), TRON (1 joueur contre l'ordi, trait de 1 px, joystick 4 directions),
 * TETRIS (gauche/droite = deplacer, tir = tourner, bas ou gauche+droite = chute rapide)
 * PLATEFORME (gauche/droite = courir, tir ou haut = sauter, 3 vies)
 * ou MOTS (tetris de lettres : une ligne part si elle ecrit le mot affiche, tir = echanger).
 * 2 JOUEURS : apres le choix du jeu, ecran 1 JOUEUR / 2 JOUEURS (manettes reconnues par adresse MAC, J1 = 1re entendue).
 * Invaders/Plateforme cooperatifs, Tron J1 contre J2, Tetris deux puits, Mots chacun son tour.
 * Retour au diaporama apres GAME OVER ou PAD_IDLE_MS sans appui.
 * ESP32-S3 + Seengreat v2 + dalle 64x64. Formes calculees (pas de bitmap).
 */
#include <Arduino.h>
#include <ESP32-HUB75-MatrixPanel-I2S-DMA.h>
#include <FastLED.h>
#include <WiFi.h>
#include <esp_now.h>
#include <esp_wifi.h>

// Etats de jeu (ici : avant les prototypes que genere Arduino)
#define TE_W 10
#define TE_H 20
struct Te {
  uint8_t b[TE_H][TE_W];          // 0 vide, sinon 1 + type
  int8_t  c[4][2];                // cellules de la piece courante (boite 4x4)
  int type, next, x, y, lines, score, x0, dropY, dropType;
  uint32_t fall, move, clearAt, full, dropAt;   // full : lignes pleines (bits) qui clignotent
  struct { uint32_t at; uint16_t dur; uint8_t kind, type; int8_t cx, cy; } gp[4];   // pulsations de grille
  uint32_t gpNext;                // prochaine pulsation spontanee
};
struct Pl { float x, y, vy, safeX; bool ground; uint32_t hitAt; };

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
// Deux manettes reconnues par leur adresse MAC : la 1re entendue = J1, la 2e = J2.
// Une place muette depuis 10 s est reprise par une nouvelle manette.
struct Pad { uint8_t mac[6]; volatile uint8_t btn; volatile uint32_t at; };
Pad pads[2];                      // at = derniere trame recue (0 = jamais)

enum { SPADE, HEART, CLUB, DIAMOND };

MatrixPanel_I2S_DMA *matrix = nullptr;
uint16_t WHITE, RED, YELLOW, CYAN;   // CYAN = joueur 2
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
void onPad(const esp_now_recv_info_t *info, const uint8_t *d, int len) {
  const uint8_t *mac = info->src_addr;
#else
void onPad(const uint8_t *mac, const uint8_t *d, int len) {
#endif
  if (len < (int)sizeof(PadPacket)) return;
  PadPacket p; memcpy(&p, d, sizeof p);
  if (p.magic != CMAGIC || p.ver != CVER) return;
  uint32_t now = millis();
  int k = -1;
  for (int i = 0; i < 2 && k < 0; i++) if (pads[i].at && !memcmp(pads[i].mac, mac, 6)) k = i;
  for (int i = 0; i < 2 && k < 0; i++) if (!pads[i].at || now - pads[i].at > 10000) { k = i; memcpy(pads[i].mac, mac, 6); }
  if (k < 0) return;              // 3e manette : ignoree
  pads[k].btn = p.buttons; pads[k].at = now;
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
  CYAN   = matrix->color565(0, 200, 255);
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

// ---- Onde de choc commune (comme la pose rapide du Tetris) ----
// Deux lignes qui s'ecartent en haut et en bas depuis y, sur toute la largeur, a travers la scene.
// cell > 0 : les lignes passent dans les interlignes d'une grille (cases de `cell` px depuis y0).
#define FX_MS 380
uint32_t fxAt; int fxY, fxCell, fxY0; uint8_t fxRGB[3];
static void fxStart(uint32_t t, int y, uint8_t r, uint8_t g, uint8_t b, int cell, int y0) {
  fxAt = t; fxY = y; fxCell = cell; fxY0 = y0; fxRGB[0] = r; fxRGB[1] = g; fxRGB[2] = b;
}
static void fxDraw(uint32_t t) {
  if (!fxAt || t - fxAt >= FX_MS) { fxAt = 0; return; }
  float q = (t - fxAt) / (float)FX_MS, f = (1 - q) * (1 - q);
  uint16_t col = matrix->color565(fxRGB[0] * f, fxRGB[1] * f, fxRGB[2] * f), hot = matrix->color565(255 * f, 255 * f, 255 * f);
  int r = q * 40, w = 64 * (1 - q);
  for (int d : {-r, r}) {
    int yy = fxY + d;
    if (fxCell && yy >= fxY0) yy = (yy - fxY0) / fxCell * fxCell + fxY0 + fxCell - 1;
    if (yy >= 0 && yy < 64) matrix->drawFastHLine(0, yy, 64, col);
  }
  matrix->drawFastHLine(32 - w / 2, fxY, w, hot);                  // eclat au point d'impact
}

// ---- Jeu Space Invaders en symboles (2 joueurs : deux vaisseaux, vies et score communs) ----
#define INV_COLS 6
#define INV_ROWS 3
#define INV_GAP  9
const int INV_KIND[INV_ROWS] = {SPADE, HEART, CLUB};     // une couleur par rangee, carreaux en alternance
bool  invAlive[INV_ROWS][INV_COLS];
int   invDx, invDy, invDir, invStepMs;
float shipX[2], shotX[2], shotY[2], bombX, bombY, boomX, boomY;
bool  shotOn[2], bombOn;
uint32_t lastT, lastStep, boomAt, hitAt;
bool  playing = false;            // false = demo automatique du diaporama
bool  duo = false;                // 2 joueurs (deux manettes allumees au lancement)
int   lives, score, wave;
uint32_t overAt = 0;              // instant du GAME OVER (0 = en jeu)

static void invReset() {
  for (int r = 0; r < INV_ROWS; r++) for (int c = 0; c < INV_COLS; c++) invAlive[r][c] = true;
  invDx = 0; invDy = 0; invDir = 1; invStepMs = max(140, 320 - (playing ? wave * 30 : 0));
  shipX[0] = duo ? 20 : 32; shipX[1] = 44; shotOn[0] = shotOn[1] = bombOn = false; boomAt = hitAt = 0; lastStep = lastT;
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

static void sceneInvaders(uint32_t t, uint8_t b0, uint8_t b1) {
  if (!playing && (t < lastT || t == 0)) { lastT = t; invReset(); }   // debut de scene (demo)
  float dt = t - lastT; lastT = t;
  if (dt > 100) dt = 100;
  int ns = playing && duo ? 2 : 1;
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

  if (playing) for (int s = 0; s < ns; s++) {           // vaisseaux pilotes par les manettes
    uint8_t btn = s ? b1 : b0;
    if (btn & B_LEFT)  shipX[s] -= SHIP_SPEED * dt;
    if (btn & B_RIGHT) shipX[s] += SHIP_SPEED * dt;
    shipX[s] = constrain(shipX[s], 4.0f, 59.0f);
    if ((btn & B_FIRE) && !shotOn[s]) { shotOn[s] = true; shotX[s] = shipX[s]; shotY[s] = 51; }
  } else if (targetC >= 0) {                            // demo : vise la colonne vivante la plus centrale
    float tx = invX(targetC), d = tx - shipX[0];
    shipX[0] += constrain(d, -0.03f * dt, 0.03f * dt);
    if (!shotOn[0] && fabsf(d) < 1) { shotOn[0] = true; shotX[0] = shipX[0]; shotY[0] = 51; }
  }
  for (int s = 0; s < ns; s++) if (shotOn[s]) {
    shotY[s] -= 0.09f * dt;
    if (shotY[s] < 2) shotOn[s] = false;
    for (int r = 0; r < INV_ROWS && shotOn[s]; r++) for (int c = 0; c < INV_COLS; c++)
      if (invAlive[r][c] && fabsf(shotX[s] - invX(c)) < 3.5f && fabsf(shotY[s] - invY(r)) < 3.5f) {
        invAlive[r][c] = false; shotOn[s] = false; boomX = invX(c); boomY = invY(r); boomAt = t; score += 10 * (INV_ROWS - r);
        if (r == 1) fxStart(t, boomY, 255, 16, 16, 0, 0); else fxStart(t, boomY, 255, 255, 255, 0, 0);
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
    for (int s = 0; s < ns && bombOn; s++) if (bombY > 52 && bombY < 61 && fabsf(bombX - shipX[s]) < 3.5f) {
      bombOn = false; hitAt = t; fxStart(t, 56, 255, 0, 0, 0, 0);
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
  for (int s = 0; s < ns; s++) if (shotOn[s]) matrix->drawFastVLine(shotX[s], shotY[s], 3, YELLOW);
  if (bombOn) { matrix->drawPixel(bombX, bombY, RED); matrix->drawPixel(bombX, bombY + 1, RED); }
  bool blink = hitAt && t - hitAt < 600 && ((t - hitAt) / 100) & 1;
  if (!blink) for (int s = 0; s < ns; s++) {            // carte : cadre (blanc J1, cyan J2) + coeur
    int x = shipX[s] - 3;
    matrix->drawRect(x, 52, 7, 9, s ? CYAN : WHITE);
    drawSymbol(HEART, shipX[s] + 0.5f, 56.5f, 2.2f);
  }
  if (playing) for (int i = 0; i < lives; i++) { matrix->drawPixel(62 - i * 3, 1, RED); matrix->drawPixel(61 - i * 3, 1, RED); }
}

// Fin de partie a 2 : w = 0 (J1 gagne), 1 (J2 gagne), 2 (nul).
static void drawWinner(int w, uint32_t t) {
  textLine(w == 2 ? "NUL" : w ? "J2" : "J1", 20, w == 1 ? CYAN : w == 0 ? YELLOW : RED, t / TYPE_MS);
  if (w < 2) textLine("GAGNE", 32, WHITE, t / TYPE_MS - 2);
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
int pX, pY, pD, cX, cY, cD, pTurn, cTurn, trResult;   // trResult : 0 en cours, 1 gagne, 2 perdu, 3 nul
uint32_t trLast, trEndAt;

static bool trFree(int x, int y) { return x >= 0 && y >= 0 && x < TR_N && y < TR_N && !trG[y][x]; }
static int trRun(int x, int y, int d) {                  // cases libres devant, jusqu'a 16
  int n = 0;
  while (n < 16 && trFree(x + TDX[d] * (n + 1), y + TDY[d] * (n + 1))) n++;
  return n;
}

static void tronStart(uint32_t t) {
  memset(trG, 0, sizeof trG);
  pX = 8;  pY = 32; pD = 1; cX = 55; cY = 32; cD = 3; pTurn = cTurn = -1; trResult = 0; trEndAt = 0; trLast = t;
  trG[pY][pX] = 1; trG[cY][cX] = 2;
}

static int cpuChoose() {                                 // ordi : tout droit, vire avant le mur/trace
  int a = trRun(cX, cY, cD), l = trRun(cX, cY, (cD + 3) & 3), r = trRun(cX, cY, (cD + 1) & 3);
  bool wantTurn = a < 4 || (esp_random() % 40 == 0 && max(l, r) >= 8);
  if (!wantTurn) return cD;
  if (l == r) return (esp_random() & 1) ? (cD + 3) & 3 : (cD + 1) & 3;
  return (l > r) ? (cD + 3) & 3 : (cD + 1) & 3;
}

static int trWant(uint8_t btn, int cur) {               // direction tenue = direction voulue (absolue)
  return (btn & B_UP) ? 0 : (btn & B_RIGHT) ? 1 : (btn & B_DOWN) ? 2 : (btn & B_LEFT) ? 3 : cur;
}
static void tronScene(uint32_t t, uint8_t btn, uint8_t btn2) {   // 2 joueurs : J2 remplace l'ordi
  if (trResult == 0) {
    pTurn = trWant(btn, pTurn); cTurn = trWant(btn2, cTurn);
    if (t - trLast > 4 * TR_STEP_MS) trLast = t - TR_STEP_MS;   // hoquet : pas de rafale
    while (trResult == 0 && t - trLast >= TR_STEP_MS) {         // rattrape si l'image a pris du retard
      trLast += TR_STEP_MS;
      if (pTurn >= 0 && pTurn != ((pD + 2) & 3)) pD = pTurn;   // demi-tour interdit
      pTurn = -1;
      if (!duo) cD = cpuChoose();
      else if (cTurn >= 0 && cTurn != ((cD + 2) & 3)) cD = cTurn;
      cTurn = -1;
      int nx = pX + TDX[pD], ny = pY + TDY[pD], mx = cX + TDX[cD], my = cY + TDY[cD];
      bool pDead = !trFree(nx, ny), cDead = !trFree(mx, my);
      if (nx == mx && ny == my) pDead = cDead = true;    // face a face
      if (!pDead) { pX = nx; pY = ny; trG[pY][pX] = 1; }
      if (!cDead) { cX = mx; cY = my; trG[cY][cX] = 2; }
      if (pDead || cDead) {
        trResult = pDead && cDead ? 3 : pDead ? 2 : 1; trEndAt = t;
        if (trResult == 3) fxStart(t, pY, 255, 255, 255, 0, 0);
        else if (pDead) fxStart(t, pY, 0, 200, 255, 0, 0); else fxStart(t, cY, 255, 110, 0, 0, 0);
      }
    }
  }
  uint16_t cp = CYAN, cc = matrix->color565(255, 110, 0);
  for (int y = 0; y < TR_N; y++) for (int x = 0; x < TR_N; x++)
    if (trG[y][x]) matrix->drawPixel(x, y, trG[y][x] == 1 ? cp : cc);
  matrix->drawPixel(pX, pY, WHITE); matrix->drawPixel(cX, cY, YELLOW);
  if (trResult) {
    matrix->fillRect(0, 22, 64, 20, 0);
    if (duo) drawWinner(trResult - 1, 9999);
    else textLine(trResult == 1 ? "GAGNE" : trResult == 2 ? "PERDU" : "NUL", 28, trResult == 1 ? YELLOW : RED, 9);
  }
}

// ---- Jeu TETRIS : GAUCHE/DROITE = deplacer, TIR = tourner, BAS ou les deux = chute rapide ----
// 2 joueurs : deux puits cote a cote (J1 a gauche), le premier qui deborde perd.
#define TE_CELL 3                 // 10x20 cellules de 3 px = 30x60, centre
#define TE_X0 17
#define TE_Y0 2
const int8_t TE_SHAPE[7][4][2] = {   // I O T S Z J L, dans une boite 4x4
  {{0,1},{1,1},{2,1},{3,1}}, {{1,1},{2,1},{1,2},{2,2}}, {{0,1},{1,1},{2,1},{1,0}},
  {{1,0},{2,0},{0,1},{1,1}}, {{0,0},{1,0},{1,1},{2,1}}, {{0,0},{0,1},{1,1},{2,1}}, {{2,0},{0,1},{1,1},{2,1}}};
const uint8_t TE_RGB[7][3] = {{0,220,255},{255,220,0},{180,0,255},{0,220,0},{255,0,0},{0,60,255},{255,130,0}};
#define TE_CLEAR_MS 450
#define TE_DROP_MS  380           // onde de choc d'une piece posee en chute rapide
Te te[2];
int teLoser;                      // joueur qui a deborde

// Pulsations dans la grille eteinte entre les cases, declenchees par le jeu, de 5 formes :
enum { GP_DIAG, GP_DIAG2, GP_RING, GP_ROWS, GP_CROSS, GP_SWEEP };
static void tePulse(Te &p, uint32_t t, uint8_t kind, int cx, int cy, uint8_t type, uint16_t dur) {
  int k = 0;                                              // remplace la plus ancienne
  for (int i = 1; i < 4; i++) if (p.gp[i].at < p.gp[k].at) k = i;
  p.gp[k] = {t, dur, kind, type, (int8_t)cx, (int8_t)cy};
}
static int tePieceCx(Te &p) { int s = 0; for (int i = 0; i < 4; i++) s += p.x + p.c[i][0]; return s * TE_CELL / 4 + 1; }
static int tePieceCy(Te &p) { int s = 0; for (int i = 0; i < 4; i++) s += p.y + p.c[i][1]; return s * TE_CELL / 4 + 1; }

static bool teFits(Te &p, const int8_t c[4][2], int ox, int oy) {
  for (int i = 0; i < 4; i++) {
    int x = ox + c[i][0], y = oy + c[i][1];
    if (x < 0 || x >= TE_W || y >= TE_H || (y >= 0 && p.b[y][x])) return false;
  }
  return true;
}

static void teSpawn(Te &p, uint32_t t) {
  p.type = p.next; p.next = esp_random() % 7;
  memcpy(p.c, TE_SHAPE[p.type], sizeof p.c);
  p.x = 3; p.y = -1; p.fall = t;
  if (!teFits(p, p.c, p.x, p.y)) { overAt = t; teLoser = &p - te; }
}

static void tetrisStart(uint32_t t) {
  overAt = 0; teLoser = 0;
  for (int i = 0; i < 2; i++) {
    Te &p = te[i]; memset(&p, 0, sizeof p);
    p.x0 = duo ? 1 + 32 * i : TE_X0;
    p.next = esp_random() % 7; teSpawn(p, t);
  }
}

static void teLock(Te &p, uint32_t t) {
  for (int i = 0; i < 4; i++) { int y = p.y + p.c[i][1]; if (y >= 0) p.b[y][p.x + p.c[i][0]] = 1 + p.type; }
  p.full = 0;
  for (int y = 0; y < TE_H; y++) {
    bool full = true;
    for (int x = 0; x < TE_W; x++) if (!p.b[y][x]) full = false;
    if (full) p.full |= 1u << y;
  }
  if (!p.full && p.dropAt != t) tePulse(p, t, GP_RING, tePieceCx(p), tePieceCy(p), p.type, 650);   // pose : anneau autour de la piece
  if (p.full) p.clearAt = t; else teSpawn(p, t);   // lignes pleines : elles clignotent d'abord
}

static void teClear(Te &p, uint32_t t) {        // fin du clignotement : on retire les lignes
  int n = 0, w = TE_H - 1;
  for (int y = TE_H - 1; y >= 0; y--) {
    if (p.full >> y & 1) { n++; continue; }
    if (w != y) memcpy(p.b[w], p.b[y], TE_W);
    w--;
  }
  for (; w >= 0; w--) memset(p.b[w], 0, TE_W);
  static const int pts[5] = {0, 100, 300, 500, 800};
  int low = 0; for (int y = 0; y < TE_H; y++) if (p.full >> y & 1) low = y;
  tePulse(p, t, GP_ROWS, 0, low * TE_CELL + 1, p.type, 600 + 150 * n);            // lignes : bande qui remonte le puits
  if (n >= 4) { tePulse(p, t, GP_SWEEP, 0, 0, 2, 700); tePulse(p, t, GP_DIAG2, 0, 0, 0, 900); }   // tetris : en plus balayage + diagonale
  if ((p.lines + n) / 10 > p.lines / 10) { tePulse(p, t, GP_DIAG, 0, 0, 6, 1100); tePulse(p, t, GP_DIAG2, 0, 0, 6, 1300); }  // niveau +1
  p.score += pts[n] * (1 + p.lines / 10); p.lines += n;
  p.full = 0; p.clearAt = 0;
  teSpawn(p, t);
}

static void teCell(int px, int py, int type, int size) {
  matrix->fillRect(px, py, size, size, matrix->color565(TE_RGB[type][0], TE_RGB[type][1], TE_RGB[type][2]));
}

static void teStep(Te &p, uint32_t t, uint8_t btn, uint8_t press) {
  if (p.clearAt) { if (t - p.clearAt >= TE_CLEAR_MS) teClear(p, t); return; }
  bool both = (btn & B_LEFT) && (btn & B_RIGHT);
  if (press & B_FIRE) {                                   // rotation (+ petit decalage si contre un mur)
    int8_t r[4][2];
    for (int i = 0; i < 4; i++) { r[i][0] = 3 - p.c[i][1]; r[i][1] = p.c[i][0]; }
    for (int k : {0, -1, 1, -2, 2}) if (teFits(p, r, p.x + k, p.y)) { memcpy(p.c, r, sizeof r); p.x += k; break; }
  }
  if (!both && (btn & (B_LEFT | B_RIGHT)) && (press || t - p.move > 130)) {
    int d = (btn & B_RIGHT) ? 1 : -1;
    if (teFits(p, p.c, p.x + d, p.y)) p.x += d;
    p.move = t;
  }
  bool fast = both || (btn & B_DOWN);
  uint32_t gap = fast ? 40 : max(90, 520 - 45 * (p.lines / 10));
  if (t - p.fall >= gap) {
    p.fall = t;
    if (teFits(p, p.c, p.x, p.y + 1)) p.y++;
    else {
      if (fast) {                                         // pose rapide : onde de choc a sa hauteur
        int b = 0; for (int i = 0; i < 4; i++) b = max(b, (int)p.c[i][1]);
        p.dropAt = t; p.dropY = TE_Y0 + (p.y + b) * TE_CELL + 1; p.dropType = p.type;
        tePulse(p, t, GP_CROSS, tePieceCx(p), (p.y + b) * TE_CELL + 2, p.type, 480);   // pose rapide : croix depuis l'impact
      }
      teLock(p, t);
    }
  }
}

static void teDraw(Te &p, uint32_t t) {
  // Filigrane : le score, tres sombre, derriere le puits (en grand si un seul joueur).
  char buf[8]; snprintf(buf, sizeof buf, "%d", p.score);
  int sz = duo ? 1 : 2;
  matrix->setTextSize(sz); matrix->setTextColor(matrix->color565(28, 28, 40));
  matrix->setCursor(p.x0 + (TE_W * TE_CELL - (int)strlen(buf) * 6 * sz + sz) / 2, 25); matrix->print(buf); matrix->setTextSize(1);
  uint16_t wall = matrix->color565(45, 45, 55);
  matrix->drawFastVLine(p.x0 - 1, TE_Y0, TE_H * TE_CELL, wall); matrix->drawFastVLine(p.x0 + TE_W * TE_CELL - 1, TE_Y0, TE_H * TE_CELL, wall);
  // Pulsations dans la grille eteinte (colonnes x0-1+3k, lignes TE_Y0+2+3k) : elles passent a travers
  // les pieces. Declenchees par le jeu (pose, pose rapide, lignes, niveau) + quelques spontanees a
  // intervalle irregulier (4 a 12 s), chacune avec sa forme.
  if (!p.gpNext) p.gpNext = t + 3000;
  if (t >= p.gpNext) { tePulse(p, t, esp_random() & 1 ? GP_DIAG : GP_SWEEP, 0, 0, esp_random() % 7, 900 + esp_random() % 900); p.gpNext = t + 4000 + esp_random() % 8000; }
  bool any = false;
  for (auto &g : p.gp) if (g.at && t - g.at < g.dur) any = true;
  if (any) {
    auto pulse = [&](int x, int y) {
      int lx = x - p.x0, ly = y - TE_Y0;
      float best = 0; const uint8_t *rgb = TE_RGB[0];
      for (auto &g : p.gp) {
        if (!g.at || t - g.at >= g.dur) continue;
        float q = (t - g.at) / (float)g.dur, d, w;
        switch (g.kind) {
          case GP_DIAG:  d = fabsf(lx + ly - (q * 100 - 18)); w = 9; break;               // diagonale haut-gauche -> bas-droite
          case GP_DIAG2: d = fabsf((29 - lx) + (59 - ly) - (q * 100 - 18)); w = 9; break; // diagonale inverse, depuis le bas
          case GP_RING:  d = fabsf(hypotf(lx - g.cx, ly - g.cy) - q * 40); w = 4; break;  // anneau qui s'elargit
          case GP_ROWS:  d = fabsf(ly - (g.cy - q * (g.cy + 12))); w = 6; break;          // bande qui remonte
          case GP_CROSS: d = min(fabsf(ly - g.cy) <= 4 ? fabsf(fabsf(lx - g.cx) - q * 34) : 99.0f,
                                 fabsf(lx - g.cx) <= 4 ? fabsf(fabsf(ly - g.cy) - q * 60) : 99.0f); w = 4; break;
          default:       d = fabsf(lx - (q * 42 - 6)); w = 5; break;                       // balayage gauche -> droite
        }
        if (d >= w) continue;
        float f = (1 - d / w) * (1 - d / w) * (1 - q * q);
        if (f > best) { best = f; rgb = TE_RGB[g.type]; }
      }
      if (best > 0.02f) matrix->drawPixel(x, y, matrix->color565(min(255.0f, (rgb[0] + 90) * best), min(255.0f, (rgb[1] + 90) * best), min(255.0f, (rgb[2] + 90) * best)));
    };
    for (int k = 0; k <= TE_W; k++) for (int y = TE_Y0; y < TE_Y0 + TE_H * TE_CELL; y++) pulse(p.x0 - 1 + k * TE_CELL, y);
    for (int k = 0; k < TE_H; k++) for (int x = p.x0; x < p.x0 + TE_W * TE_CELL - 1; x++) if ((x - p.x0) % TE_CELL != TE_CELL - 1) pulse(x, TE_Y0 + k * TE_CELL + TE_CELL - 1);
  }
  for (int y = 0; y < TE_H; y++) for (int x = 0; x < TE_W; x++)
    if (p.b[y][x]) {
      if (p.full >> y & 1) {                    // ligne pleine : blanc / eteint, 75 ms
        if ((t - p.clearAt) / 75 % 2 == 0) matrix->fillRect(p.x0 + x * TE_CELL, TE_Y0 + y * TE_CELL, TE_CELL - 1, TE_CELL - 1, WHITE);
      } else teCell(p.x0 + x * TE_CELL, TE_Y0 + y * TE_CELL, p.b[y][x] - 1, TE_CELL - 1);
    }
  if (!p.clearAt) for (int i = 0; i < 4; i++) if (p.y + p.c[i][1] >= 0)
    teCell(p.x0 + (p.x + p.c[i][0]) * TE_CELL, TE_Y0 + (p.y + p.c[i][1]) * TE_CELL, p.type, TE_CELL - 1);
}

static void teEffects(Te &p, uint32_t t) {     // 1 joueur : colonnes libres a gauche (1..15) et a droite (48..62)
  const int L1 = TE_X0 - 2, R0 = TE_X0 + TE_W * TE_CELL;     // bords interieurs des zones libres
  float boost = 0;
  if (p.clearAt) {                              // lignes pleines : faisceaux qui jaillissent vers les bords
    float q = min(1.0f, (t - p.clearAt) / (float)TE_CLEAR_MS), f = 1 - q;
    int len = 15 * min(1.0f, q * 2.5f);
    for (int y = 0; y < TE_H; y++) if (p.full >> y & 1) {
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
  if (p.dropAt && t - p.dropAt < TE_DROP_MS) {  // pose rapide : onde qui s'ecarte en haut et en bas
    float q = (t - p.dropAt) / (float)TE_DROP_MS, f = (1 - q) * (1 - q);
    const uint8_t *rgb = TE_RGB[p.dropType];
    uint16_t col = matrix->color565(rgb[0] * f, rgb[1] * f, rgb[2] * f), hot = matrix->color565(255 * f, 255 * f, 255 * f);
    int r = q * 26, w = 15 * (1 - q) + 1;
    for (int d : {-r, r}) {
      int yy = p.dropY + d;
      if (yy < 1 || yy > 62) continue;
      matrix->drawFastHLine(L1 - 14, yy, 15, col); matrix->drawFastHLine(R0, yy, 15, col);
      int g = (yy - TE_Y0) / TE_CELL * TE_CELL + TE_Y0 + TE_CELL - 1;   // traverse le puits dans l'interligne
      if (g < TE_Y0 + TE_H * TE_CELL) matrix->drawFastHLine(L1 + 1, g, R0 - L1 - 1, col);
    }
    matrix->drawFastHLine(L1 - w + 1, p.dropY, w, hot); matrix->drawFastHLine(R0, p.dropY, w, hot);   // eclat au point d'impact
    boost = max(boost, 0.6f * (1 - q));
  } else p.dropAt = 0;

  // Cadre = toute la matrice : il pulse aux couleurs de la piece, plus vite avec le niveau.
  float period = max(450, 1300 - 90 * (p.lines / 10));
  float v = min(1.0f, 0.3f + 0.22f * sinf(t * TWO_PI / period) + boost);
  const uint8_t *rgb = TE_RGB[p.type];
  auto ch = [&](int i) { return (uint8_t)min(255.0f, rgb[i] * v + 128 * boost); };   // boost -> vers le blanc
  matrix->drawRect(0, 0, 64, 64, matrix->color565(ch(0), ch(1), ch(2)));
}

static void tetrisScene(uint32_t t, uint8_t b0, uint8_t p0, uint8_t b1, uint8_t p1) {
  if (!overAt) { teStep(te[0], t, b0, p0); if (duo && !overAt) teStep(te[1], t, b1, p1); }
  if (overAt) {
    if (duo) drawWinner(1 - teLoser, t - overAt);
    else { score = te[0].score; drawGameOver(t - overAt); }
    return;
  }
  teDraw(te[0], t);
  if (duo) teDraw(te[1], t); else teEffects(te[0], t);
}

// ---- Jeu PLATEFORME : GAUCHE/DROITE = courir, TIR ou HAUT = sauter (maintenu = plus haut) ----
// Niveau infini calcule (pas de tableau) : troncons de 16 px, sol a 4 hauteurs, trous, pieces.
// 2 joueurs : cooperatif, vies et score communs ; la camera suit le premier, le retardataire
// sorti de l'ecran reapparait au-dessus de lui.
#define PL_SEG    16
#define PL_RUN    0.04f           // px/ms
#define PL_GRAV   0.0004f         // px/ms^2
#define PL_JUMP   0.115f          // px/ms -> saut de ~16 px de haut, ~22 px de long
#define PL_W 3
#define PL_H 5
Pl pl[2];
int   plBest;
uint32_t plLast;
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
  for (int i = 0; i < 2; i++) pl[i] = {10.0f + 6 * i, 48.0f - PL_H, 0, 10.0f + 6 * i, true, 0};
  plBest = 0; score = 0; lives = 3; overAt = 0; plLast = t; memset(plGot, 0, sizeof plGot);
}

static void plStep(Pl &p, uint32_t t, float dt, uint8_t btn, uint8_t press) {
  float dx = ((btn & B_RIGHT) ? PL_RUN : 0) - ((btn & B_LEFT) ? PL_RUN : 0);
  if (!plSolid(p.x + dx * dt, p.y)) p.x += dx * dt;
  if ((press & (B_FIRE | B_UP)) && p.ground) p.vy = -PL_JUMP;
  if (p.vy < -0.04f && !(btn & (B_FIRE | B_UP))) p.vy = -0.04f;   // relache = saut court
  p.vy += PL_GRAV * dt;
  float ny = p.y + p.vy * dt;
  p.ground = false;
  if (p.vy > 0 && plSolid(p.x, ny)) {                     // atterrissage
    int c0 = floorf(p.x), top = 64;
    for (int c = c0; c < c0 + PL_W; c++) top = min(top, plTop(c));
    if (p.vy > 0.09f) fxStart(t, top, 40, 200, 40, 0, 0);   // reception d'un grand saut
    p.y = top - PL_H; p.vy = 0; p.ground = true;
    if (plTop(c0) < 64 && plTop(c0 + PL_W - 1) < 64) p.safeX = c0;
  } else if (p.vy < 0 && plSolid(p.x, ny)) p.vy = 0;      // tete contre une marche
  else p.y = ny;
  int seg = (int)(p.x + 1) / PL_SEG, coinX = seg * PL_SEG + 8;   // piece au milieu du troncon
  if (plCoin(seg) && plGot[seg & 7] != (uint32_t)seg + 1 && fabsf(p.x + 1 - coinX) < 3 &&
      fabsf(p.y + 2 - (plTop(coinX) - 9)) < 4) { plGot[seg & 7] = seg + 1; score += 50; fxStart(t, plTop(coinX) - 9, 255, 170, 0, 0, 0); }
  if ((int)p.x / 4 > plBest) { score += (int)p.x / 4 - plBest; plBest = (int)p.x / 4; }
  if (p.y > 66) {                                         // chute dans un trou
    p.hitAt = t; fxStart(t, 63, 255, 0, 0, 0, 0);
    if (--lives <= 0) overAt = t;
    else { p.x = p.safeX; p.y = plTop(p.safeX) - PL_H - 8; p.vy = 0; }
  }
}

static void platScene(uint32_t t, uint8_t b0, uint8_t p0, uint8_t b1, uint8_t p1) {
  float dt = min<uint32_t>(t - plLast, 40); plLast = t;
  int np = duo ? 2 : 1;
  if (!overAt) { plStep(pl[0], t, dt, b0, p0); if (duo && !overAt) plStep(pl[1], t, dt, b1, p1); }
  if (overAt) { drawGameOver(t - overAt); return; }
  int lead = np == 2 && pl[1].x > pl[0].x ? 1 : 0;
  int cam = max(0, (int)pl[lead].x - 24);
  if (np == 2 && pl[1 - lead].x < cam - PL_W) {           // retardataire hors ecran : rejoint le premier
    Pl &q = pl[1 - lead]; q.x = pl[lead].safeX; q.y = plTop(q.x) - PL_H - 8; q.vy = 0;
  }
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
  for (int i = 0; i < np; i++) {
    Pl &p = pl[i];
    bool blink = p.hitAt && t - p.hitAt < 800 && ((t - p.hitAt) / 100) & 1;
    if (!blink) { int x = p.x - cam, y = p.y; matrix->fillRect(x, y + 1, PL_W, PL_H - 1, i ? CYAN : WHITE); matrix->drawFastHLine(x, y, PL_W, RED); }
  }
  char buf[8]; snprintf(buf, sizeof buf, "%d", score);
  matrix->setTextColor(WHITE); matrix->setCursor(1, 1); matrix->print(buf);
  for (int i = 0; i < lives; i++) { matrix->drawPixel(62 - i * 3, 1, RED); matrix->drawPixel(61 - i * 3, 1, RED); }
}

// ---- Jeu MOTS : tetris de lettres. Une ligne ne part que si elle ECRIT le mot du haut ----
// GAUCHE/DROITE = deplacer, TIR = echanger avec la lettre suivante, BAS ou les deux = chute rapide.
// Ligne pleine mais fausse = elle reste (grise). Lettre a la bonne place = verte.
#define MO_N    6                 // mots de 6 lettres -> puits de 6 colonnes de 6 px
#define MO_H    7                 // 7 rangees de 8 px sous le mot affiche
#define MO_X0   ((64 - MO_N * 6) / 2)
#define MO_Y0   8
const char *const MO_WORDS[] = {"ENIGME", "SECRET", "INDICE", "ORACLE", "TRESOR", "DESTIN", "CARTES", "MIROIR", "MAGIES"};
#define MO_NW (sizeof MO_WORDS / sizeof *MO_WORDS)
char moB[MO_H][MO_N];             // 0 vide, sinon la lettre
const char *moWord;
char moCur, moNext;
int  moX, moY, moDone, moTurn;   // moTurn : a 2, les joueurs posent une lettre chacun leur tour
uint32_t moFall, moMove, moClearAt;
int  moFullY;                     // rangee qui clignote (-1 = aucune)

static char moPick() { return moWord[esp_random() % MO_N]; }   // ponytail: lettres du mot seulement
static void moSpawn(uint32_t t) {
  moCur = moNext; moNext = moPick(); moX = MO_N / 2; moY = 0; moFall = t; moTurn = duo ? !moTurn : 0;
  if (moB[0][moX]) overAt = t;
}
static void motsStart(uint32_t t) {
  memset(moB, 0, sizeof moB); score = 0; moDone = 0; overAt = 0; moMove = 0; moClearAt = 0; moFullY = -1; moTurn = 1;
  moWord = MO_WORDS[esp_random() % MO_NW]; moNext = moPick(); moSpawn(t);
}
static void moLock(uint32_t t) {
  moB[moY][moX] = moCur;
  if (moTurn) fxStart(t, MO_Y0 + moY * 8 + 3, 0, 160, 160, 8, MO_Y0); else fxStart(t, MO_Y0 + moY * 8 + 3, 0, 90, 255, 8, MO_Y0);
  if (!memcmp(moB[moY], moWord, MO_N)) { moFullY = moY; moClearAt = t; } else moSpawn(t);
}
static void moClear(uint32_t t) {               // fin du clignotement : rangee retiree, mot suivant
  for (int y = moFullY; y > 0; y--) memcpy(moB[y], moB[y - 1], MO_N);
  memset(moB[0], 0, MO_N);
  score += 100 * (1 + moDone); moDone++;
  const char *w = moWord; while (w == moWord) moWord = MO_WORDS[esp_random() % MO_NW];
  fxStart(t, MO_Y0 + moFullY * 8 + 3, 0, 220, 60, 8, MO_Y0);
  moFullY = -1; moClearAt = 0; moSpawn(t);
}

static void motsScene(uint32_t t, uint8_t b0, uint8_t p0, uint8_t b1, uint8_t p1) {
  uint8_t btn = moTurn ? b1 : b0, press = moTurn ? p1 : p0;
  if (moClearAt) { if (t - moClearAt >= TE_CLEAR_MS) moClear(t); }
  else if (!overAt) {
    bool both = (btn & B_LEFT) && (btn & B_RIGHT);
    if (press & B_FIRE) { char c = moCur; moCur = moNext; moNext = c; }
    if (!both && (btn & (B_LEFT | B_RIGHT)) && (press || t - moMove > 150)) {
      int nx = moX + ((btn & B_RIGHT) ? 1 : -1);
      if (nx >= 0 && nx < MO_N && !moB[moY][nx]) moX = nx;
      moMove = t;
    }
    uint32_t gap = (both || (btn & B_DOWN)) ? 40 : max(150, 700 - 60 * moDone);
    if (t - moFall >= gap) {
      moFall = t;
      if (moY + 1 < MO_H && !moB[moY + 1][moX]) moY++; else moLock(t);
    }
  }
  if (overAt) { drawGameOver(t - overAt); return; }
  for (int i = 0; i < MO_N; i++) chDraw(MO_X0 + i * 6, 0, moWord[i], 255);   // mot a ecrire (gris clair)
  uint16_t wall = matrix->color565(45, 45, 55);
  matrix->drawFastVLine(MO_X0 - 2, MO_Y0, MO_H * 8, wall); matrix->drawFastVLine(MO_X0 + MO_N * 6, MO_Y0, MO_H * 8, wall);
  uint16_t ok = matrix->color565(0, 220, 60), grey = matrix->color565(70, 70, 80), lit = matrix->color565(255, 140, 0);
  for (int y = 0; y < MO_H; y++) {
    bool full = true; for (int x = 0; x < MO_N; x++) if (!moB[y][x]) full = false;
    for (int x = 0; x < MO_N; x++) if (moB[y][x]) {
      uint16_t col = y == moFullY ? ((t - moClearAt) / 75 % 2 ? 0 : WHITE) : moB[y][x] == moWord[x] ? ok : full ? grey : lit;
      matrix->setTextColor(col); matrix->setCursor(MO_X0 + x * 6, MO_Y0 + y * 8); matrix->write(moB[y][x]);
    }
  }
  if (!moClearAt) {                             // lettre qui tombe, sur fond colore
    matrix->fillRect(MO_X0 + moX * 6 - 1, MO_Y0 + moY * 8 - 1, 7, 9, moTurn ? matrix->color565(0, 110, 110) : matrix->color565(0, 60, 160));
    matrix->setTextColor(WHITE); matrix->setCursor(MO_X0 + moX * 6, MO_Y0 + moY * 8); matrix->write(moCur);
  }
  matrix->setTextColor(YELLOW); matrix->setCursor(MO_X0 + MO_N * 6 + 4, MO_Y0); matrix->write(moNext);   // suivante
  char buf[8]; snprintf(buf, sizeof buf, "%d", moDone);
  matrix->setTextColor(grey); matrix->setCursor(1, MO_Y0); matrix->print(buf);                         // mots faits
}

// ---- Selection du jeu + etat : demo -> menu -> jeu ----
enum { M_DEMO, M_MENU, M_NJ, M_INV, M_TRON, M_TET, M_PLAT, M_MOTS };
#define NGAMES 5
const char *const GAME_NAME[NGAMES] = {"INVADERS", "TRON", "TETRIS", "PLATEFORME", "MOTS"};
static int  mode = M_DEMO, sel = 0;
static uint32_t lastPress = 0;
static uint8_t  prevBtn[2];

static void sceneMenu(uint32_t t) {
  textLine("CHOIX", 2, WHITE, 9);
  for (int i = 0; i < NGAMES; i++) {
    int y = 12 + i * 9;
    textLine(GAME_NAME[i], y, i == sel ? YELLOW : matrix->color565(90, 90, 90), 10);
    if (i == sel && (t / 300) & 1 && strlen(GAME_NAME[i]) < 10) { matrix->drawPixel(1, y + 2, YELLOW); matrix->drawPixel(2, y + 3, YELLOW); matrix->drawPixel(1, y + 4, YELLOW); }
  }
  textLine("TIR=OK", 57, WHITE, 9);
}

static void sceneNJ(uint32_t t, bool twoPads) {   // 1 ou 2 joueurs pour le jeu choisi
  textLine(GAME_NAME[sel], 4, YELLOW, 10);
  const char *opt[2] = {"1 JOUEUR", "2 JOUEURS"};
  for (int i = 0; i < 2; i++) {
    int y = 22 + i * 12;
    textLine(opt[i], y, i == duo ? (i ? CYAN : WHITE) : matrix->color565(90, 90, 90), 9);
    if (i == duo && (t / 300) & 1) { matrix->drawPixel(1, y + 2, YELLOW); matrix->drawPixel(2, y + 3, YELLOW); matrix->drawPixel(1, y + 4, YELLOW); }
  }
  if (duo && !twoPads && (t / 500) & 1) textLine("MANETTE 2 ?", 47, RED, 11);
  textLine("TIR=OK", 57, WHITE, 9);
}

static bool gameStep(uint32_t now) {
  uint8_t b[2], p[2];
  bool on[2];
  for (int i = 0; i < 2; i++) {
    on[i] = pads[i].at && now - pads[i].at < 300;           // manette muette = rien d'appuye
    b[i] = on[i] ? pads[i].btn : 0; p[i] = b[i] & ~prevBtn[i]; prevBtn[i] = b[i];
  }
  uint8_t btn = b[0] | b[1], press = p[0] | p[1];          // 1 joueur / menu : n'importe quelle manette
  if (btn) lastPress = now;
  if (!duo || mode == M_NJ) { b[0] = btn; p[0] = press; b[1] = p[1] = 0; }
  if (mode == M_DEMO) { if (!press) return false; mode = M_MENU; sel = 0; return true; }
  bool over = ((mode == M_INV || mode == M_TET || mode == M_PLAT || mode == M_MOTS) && overAt && now - overAt > GAMEOVER_MS) || (mode == M_TRON && trEndAt && now - trEndAt > TR_END_MS);
  if (over || now - lastPress > PAD_IDLE_MS) {
    mode = M_DEMO; playing = false; duo = false; lastT = UINT32_MAX; return false;   // retour diaporama
  }
  if (mode == M_MENU) {
    if (press & (B_LEFT | B_UP))    sel = (sel + NGAMES - 1) % NGAMES;
    if (press & (B_RIGHT | B_DOWN)) sel = (sel + 1) % NGAMES;
    if (press & B_FIRE) { mode = M_NJ; duo = on[0] && on[1]; }   // propose 2 J si deux manettes sont allumees
    sceneMenu(now);
  } else if (mode == M_NJ) {
    if (press & (B_LEFT | B_UP | B_RIGHT | B_DOWN)) duo = !duo;
    if (press & B_FIRE) {
      fxAt = 0;
      if (sel == 0) { mode = M_INV; gameStart(now); }
      else if (sel == 1) { mode = M_TRON; tronStart(now); }
      else if (sel == 2) { mode = M_TET; tetrisStart(now); }
      else if (sel == 3) { mode = M_PLAT; platStart(now); }
      else { mode = M_MOTS; motsStart(now); }
    } else sceneNJ(now, on[0] && on[1]);
  } else if (mode == M_INV) sceneInvaders(now, b[0], b[1]);
  else if (mode == M_TRON) tronScene(now, b[0], b[1]);
  else if (mode == M_TET) tetrisScene(now, b[0], p[0], b[1], p[1]);
  else if (mode == M_PLAT) platScene(now, b[0], p[0], b[1], p[1]);
  else motsScene(now, b[0], p[0], b[1], p[1]);
  if (mode != M_MENU) fxDraw(now);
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
