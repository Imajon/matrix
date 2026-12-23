/*
 * MATRICE CONTROLE — panneau HUB75 64x64 "satellite" du MATRICE DUEL
 * Version : 2  (MONOCHROME + reaction par bouton)  — voir CHANGELOG.md
 *
 * Comportement :
 *   - MODE DEMO par defaut : effets MONOCHROMES (blanc) plein cadre qui se
 *     succedent doucement (onde, bandes, plasma) — l'ambiance "d'origine".
 *   - REACTION : ce panneau ecoute le PAD du duel (ESP-NOW, famille "TG") et
 *     REAGIT A UN SEUL BOUTON, celui de son numero MATRIX_INDEX (0..3). A chaque
 *     appui de CE bouton, une VAGUE monochrome (anneau qui s'etend) traverse
 *     l'ecran. Les autres boutons sont ignores par ce panneau.
 *   - Sans appui pendant un moment -> retour au MODE DEMO.
 *
 *   4 panneaux = 4 ESP32-S3. On flashe CHAQUE carte avec un MATRIX_INDEX
 *   different (0,1,2,3) pour qu'elle reponde a son bouton (pins pad au 09-11) :
 *       0 -> bit0 J1-A (GPIO27)
 *       1 -> bit1 J1-B (GPIO14)
 *       2 -> bit2 J2-A (GPIO25)
 *       3 -> bit3 J2-B (GPIO33)
 *   (Le bouton du milieu = selecteur bit4/GPIO26 ne pilote aucune matrice.)
 *
 * Carte : ESP32-S3 + adaptateur Seengreat RGB Matrix Adapter Board (E).
 * Librairie : ESP32-HUB75-MatrixPanel-I2S-DMA.
 */

#include <Arduino.h>
#include <ESP32-HUB75-MatrixPanel-I2S-DMA.h>
#include <WiFi.h>
#include <esp_now.h>
#include <esp_wifi.h>
#include <pgmspace.h>
#include <math.h>
#include <string.h>
#include "bird_frames.h"     // 59 frames 64x64 (silhouette 1 bit) pour l'effet OISEAU

// ═══════════════════════════════════════════════════════════════════════════
//  REGLAGES
// ═══════════════════════════════════════════════════════════════════════════
//  >>> A CHANGER SUR CHAQUE CARTE : 0, 1, 2 ou 3 (le bouton auquel ce panneau
//      repond). Peut aussi etre impose a la compilation (-DMATRIX_INDEX=2).
#ifndef MATRIX_INDEX
#define MATRIX_INDEX 0
#endif

#define SEENGREAT_VERSION 2      // revision de l'adaptateur Seengreat : 1 ou 2
#define GLOBAL_BRIGHTNESS 200    // 0..255
#define MIN_REFRESH_HZ    100
#define COLOR_DEPTH_BITS  6
#define I2S_FAST          false

#define FLIP_X false             // miroir gauche/droite selon le montage
#define FLIP_Y false             // miroir haut/bas

// ─── Radio (ecoute seule du pad) ──────────────────────────────────────────────
#define RADIO_CHANNEL     1      // DOIT etre identique au duel et au pad
#define PAD_TIMEOUT_MS    600    // au-dela : pad considere absent

// ─── Rythme demo / reaction ───────────────────────────────────────────────────
#define IDLE_FRAMES       220    // ~4.4 s sans appui -> retour en demo
#define DEMO_CYCLE_FRAMES 900    // ~18 s par effet demo avant de changer
#define WAVE_MAX          6      // vagues simultanees max
#define WAVE_SPEED        1.6f   // vitesse d'expansion (px/frame)
#define WAVE_THICK        3.0f   // epaisseur de l'anneau (px)
#define WAVE_LIFE         70     // duree de vie d'une vague (frames)

// ─── Panneau (1 dalle 64x64) ──────────────────────────────────────────────────
#define PANEL_RES_X 64
#define PANEL_RES_Y 64
#define PANEL_CHAIN 1
#define PANEL_W (PANEL_RES_X * PANEL_CHAIN)
#define PANEL_H PANEL_RES_Y

MatrixPanel_I2S_DMA *matrix = nullptr;

// ═══════════════════════════════════════════════════════════════════════════
//  PROTOCOLE "TG" — on ne lit QUE la trame manette (type=1).
// ═══════════════════════════════════════════════════════════════════════════
#define PROTO_MAGIC 0x5447
#define PROTO_VER   3
typedef struct __attribute__((packed)) {
  uint16_t magic; uint8_t ver; uint8_t type; uint32_t seq; uint8_t buttons;
} CtrlPacket;

// ─── Trame QUIZ (type=3) — PROTOCOLE H ───────────────────────────────────────
//  Le duel pousse ici le TEXTE que ce panneau doit afficher : une reponse de
//  QCM, un nom de code, une valeur... Le panneau devient un "bouton-reponse"
//  lisible. STRUCTURE IDENTIQUE a celle de matrice_duel/protocole_h.h.
//  slot 0..3 = les 4 satellites (= les 4 boutons joueurs), slot 4 = le pad.
enum PhSlotMode { PHM_AMBIANCE=0, PHM_TEXT, PHM_BIG, PHM_OK, PHM_KO, PHM_DIM };
typedef struct __attribute__((packed)) {
  uint16_t magic; uint8_t ver; uint8_t type;   // type=3
  uint32_t frame;
  uint8_t  slot;       // 0..3 satellite, 4 = pad
  uint8_t  mode;       // PhSlotMode
  uint8_t  hue;        // teinte (96 = vert J1, 150 = cyan J2, 32 = ambre machine)
  uint8_t  urg;        // avancement du chrono (inutilise ici)
  uint8_t  rev;        // revision du contenu
  char     l1[11];
  char     l2[11];
} QuizPacket;
#define QUIZ_TIMEOUT_MS 2500     // au-dela : plus de quiz -> on reprend les effets

// ─── Trame ETAT DE JEU (type=2) ──────────────────────────────────────────────
//  Diffusee ~25 Hz par le jeu. On y lit QUEL JEU tourne (pour choisir l'effet)
//  et le NUMERO DE FRAME : tous les effets de jeu sont calcules a partir de ce
//  compteur partage, donc les 4 dalles sont rigoureusement SYNCHRONISEES.
typedef struct __attribute__((packed)) {
  uint16_t magic; uint8_t ver; uint8_t type;   // type=2
  uint32_t frame;
  uint8_t  game, phase, hue1, hue2, winner, event;
} StatePacket;
#define STATE_TIMEOUT_MS 1200

// ─── Trame HUSKYLENS (type=4) ────────────────────────────────────────────────
//  Diffusee par le pad : 1er objet vu par la camera. DOIT rester IDENTIQUE cote
//  T_manette. On mappe (x,y) du repere 320x240 sur la dalle 64x64.
typedef struct __attribute__((packed)) {
  uint16_t magic; uint8_t ver; uint8_t type;   // type=4
  uint32_t seq;
  uint8_t  found; uint8_t id;
  int16_t  x, y, w, h;
} HuskyPacket;
#define HUSKY_TIMEOUT_MS 800     // au-dela : plus de camera -> retour demo

portMUX_TYPE rmux = portMUX_INITIALIZER_UNLOCKED;
volatile uint8_t  rButtons=0; volatile uint32_t rPadMs=0;
QuizPacket qCur = {};  volatile uint32_t qMs=0;
volatile uint8_t  sGame=0, sPhase=0;
volatile uint32_t sFrame=0, sMs=0;
volatile uint8_t  hkFound=0, hkId=0;
volatile int16_t  hkX=0, hkY=0, hkW=0, hkH=0;
volatile uint32_t hkMs=0;

#if ESP_ARDUINO_VERSION_MAJOR >= 3
void onRecv(const esp_now_recv_info_t*, const uint8_t* d, int len){
#else
void onRecv(const uint8_t*, const uint8_t* d, int len){
#endif
  if(len < (int)sizeof(CtrlPacket)) return;
  CtrlPacket p; memcpy(&p,d,sizeof(p));
  if(p.magic!=PROTO_MAGIC || p.ver!=PROTO_VER) return;
  if(p.type==1){                                   // manette
    portENTER_CRITICAL_ISR(&rmux);
    rButtons=p.buttons; rPadMs=millis();
    portEXIT_CRITICAL_ISR(&rmux);
    return;
  }
  if(p.type==2 && len >= (int)sizeof(StatePacket)){ // etat du jeu -> effet + sync
    StatePacket st; memcpy(&st,d,sizeof(st));
    portENTER_CRITICAL_ISR(&rmux);
    sGame=st.game; sPhase=st.phase; sFrame=st.frame; sMs=millis();
    portEXIT_CRITICAL_ISR(&rmux);
    return;
  }
  if(p.type==3 && len >= (int)sizeof(QuizPacket)){ // PROTOCOLE H
    QuizPacket q; memcpy(&q,d,sizeof(q));
    if(q.slot != (uint8_t)(MATRIX_INDEX & 3)) return;   // pas pour ce panneau
    portENTER_CRITICAL_ISR(&rmux);
    qCur = q; qMs = millis();
    portEXIT_CRITICAL_ISR(&rmux);
    return;
  }
  if(p.type==4 && len >= (int)sizeof(HuskyPacket)){ // donnees camera HuskyLens
    HuskyPacket hp; memcpy(&hp,d,sizeof(hp));
    portENTER_CRITICAL_ISR(&rmux);
    hkFound=hp.found; hkId=hp.id; hkX=hp.x; hkY=hp.y; hkW=hp.w; hkH=hp.h; hkMs=millis();
    portEXIT_CRITICAL_ISR(&rmux);
  }
}

void radioInit(){
  WiFi.mode(WIFI_STA); WiFi.disconnect();
  esp_wifi_set_ps(WIFI_PS_NONE);
  esp_wifi_set_channel(RADIO_CHANNEL, WIFI_SECOND_CHAN_NONE);
  Serial.print("[CTRL] MAC : "); Serial.println(WiFi.macAddress());
  if(esp_now_init()!=ESP_OK){ Serial.println("[CTRL] init ESP-NOW KO -> demo seule"); return; }
  esp_now_register_recv_cb(onRecv);
  Serial.printf("[CTRL] panneau #%d -> bit%d, ecoute canal %d\n",
                MATRIX_INDEX, (MATRIX_INDEX&3), RADIO_CHANNEL);
}

// ═══════════════════════════════════════════════════════════════════════════
//  DESSIN MONOCHROME (blanc teintable en luminosite seule)
// ═══════════════════════════════════════════════════════════════════════════
static inline float clampf(float x,float a,float b){ return x<a?a:(x>b?b:x); }
static inline uint8_t V255(float f){ return (uint8_t)clampf(f,0,255); }

inline void px(int x,int y,float v){
#if FLIP_X
  x = PANEL_W-1-x;
#endif
#if FLIP_Y
  y = PANEL_H-1-y;
#endif
  if((unsigned)x>=(unsigned)PANEL_W || (unsigned)y>=(unsigned)PANEL_H) return;
  uint8_t g=V255(v); matrix->drawPixelRGB888(x,y,g,g,g);
}

// ─── Dessin COULEUR (reserve aux effets qui en demandent, ex. TRON) ───────────
//  Le reste du panneau reste monochrome ; pxc() n'est utilise que la ou la teinte
//  porte du sens (les deux motos-lumiere du TRON = deux couleurs).
static void hsv888(uint8_t h,uint8_t s,uint8_t v,uint8_t &r,uint8_t &g,uint8_t &b){
  uint8_t region=h/43, rem=(h-region*43)*6;
  uint8_t p=(v*(255-s))>>8, q=(v*(255-((s*rem)>>8)))>>8, t=(v*(255-((s*(255-rem))>>8)))>>8;
  switch(region){ case 0:r=v;g=t;b=p;break; case 1:r=q;g=v;b=p;break; case 2:r=p;g=v;b=t;break;
                  case 3:r=p;g=q;b=v;break; case 4:r=t;g=p;b=v;break; default:r=v;g=p;b=q;break; }
}
inline void pxc(int x,int y,uint8_t hue,float v){
#if FLIP_X
  x = PANEL_W-1-x;
#endif
#if FLIP_Y
  y = PANEL_H-1-y;
#endif
  if((unsigned)x>=(unsigned)PANEL_W || (unsigned)y>=(unsigned)PANEL_H) return;
  uint8_t r,g,b; hsv888(hue,220,V255(v),r,g,b); matrix->drawPixelRGB888(x,y,r,g,b);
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
  chEX += chVX*0.55f; chEY += chVY*0.55f;         // pas de gigue -> lettres stables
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
  cubePh += 0.25f;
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

// ═══════════════════════════════════════════════════════════════════════════
//  EFFETS DE JEU — UN EFFET PAR JEU, LE MEME SUR LES 4 DALLES
// ═══════════════════════════════════════════════════════════════════════════
//  Quand un jeu tourne, les 4 panneaux quittent la demo et affichent TOUS LE
//  MEME effet, choisi par le jeu en cours (GAME_FX). Tout est calcule a partir
//  du NUMERO DE FRAME diffuse par le jeu (StatePacket.frame) et d'aucun tirage
//  aleatoire local : les 4 dalles sont donc rigoureusement synchronisees, sans
//  qu'on ait a leur envoyer quoi que ce soit de plus.
enum { FX_CARACT=0, FX_OISEAU, FX_DUEL, FX_PONG, FX_TRON, FX_CIRCUIT,
       FX_PLATEF, FX_INVADERS, FX_COUNT };

//  Gain par effet. CARACT est volontairement a 50 % : c'est un fond de texte,
//  il ne doit pas ecraser le mur de jeu.
static const float FX_GAIN[FX_COUNT] = { 0.50f, 1.00f, 1.00f, 1.00f,
                                         1.00f, 1.00f, 1.00f, 1.00f };

//  Jeu -> effet. L'index de jeu SUIT le menu courant de matrice_duel (enum Game) :
//  0 DUEL, 1 PONG, 2 TRON, 3 CIRCUIT, 4 PLATEFORME, 5 INVADERS. (LETTRES et OISEAU
//  ont ete retires du menu ; leurs anciens indices 6/7 restent mappes par prudence
//  au cas ou un jeu retire serait diffuse.) CHAQUE jeu affiche donc SON effet.
static const uint8_t GAME_FX[8] = {
  FX_DUEL,     // 0 DUEL
  FX_PONG,     // 1 PONG
  FX_TRON,     // 2 TRON
  FX_CIRCUIT,  // 3 CIRCUIT
  FX_PLATEF,   // 4 PLATEFORME
  FX_INVADERS, // 5 INVADERS
  FX_CARACT,   // 6 (LETTRES retire)
  FX_OISEAU,   // 7 (OISEAU retire)
};

// Hash deterministe : remplace random() pour que les 4 dalles calculent
// EXACTEMENT la meme chose a partir du meme numero de frame.
static inline uint32_t hash32(uint32_t x){
  x^=x>>16; x*=0x7feb352dU; x^=x>>15; x*=0x846ca68bU; x^=x>>16; return x;
}

// ─── POINTS — grille de points fixes + mobiles strictement H et V ────────────
#define PT_GSP   10
#define PT_TRAIL 6
static void fxPoints(uint32_t tf,float dim){
  const int off=PT_GSP/2, mid=off+PT_GSP/2;
  for(int y=off;y<PANEL_H;y+=PT_GSP)
    for(int x=off;x<PANEL_W;x+=PT_GSP) px(x,y, 60.0f*dim);
  // 6 mobiles : {axe 0=H 1=V, rangee, sens}
  static const int8_t MV[6][3] = { {0,0,1},{0,3,-1},{1,1,1},{1,4,-1},{0,6,1},{1,7,-1} };
  for(int i=0;i<6;i++){
    int axis=MV[i][0];
    int len  = axis? PANEL_H : PANEL_W;
    int perp = axis? PANEL_W : PANEL_H;
    float line = wrapf((float)(mid+MV[i][1]*PT_GSP), (float)perp);
    float spd  = MV[i][2]*(0.6f+0.12f*i);
    float head = wrapf(spd*tf*0.35f, (float)len);
    float step = (spd>0)?1.0f:-1.0f;
    for(int k=PT_TRAIL;k>=0;k--){
      float f=1.0f-(float)k/(PT_TRAIL+1);
      float pp=wrapf(head-step*k,(float)len);
      float v=235.0f*f*f*dim;
      if(axis) px((int)line,(int)pp, v); else px((int)pp,(int)line, v);
    }
  }
}

// ─── LIGNE — la ligne centrale, jamais tracee, seulement traversee ───────────
//  Des particules la traversent perpendiculairement ; elles sont les plus vives
//  au passage (off proche de 0), ce qui fait DEVINER la ligne.
#define LN_PTS 80
static void fxLigne(uint32_t tf,float dim){
  const float range=9.0f;
  for(int i=0;i<LN_PTS;i++){
    uint32_t h=hash32((uint32_t)i*2654435761U);
    float along = (float)(h & 63);                            // position le long de la ligne
    float vel   = 0.004f + ((h>>6)&255)/255.0f*0.012f;        // vitesse de traversee
    float ph    = ((h>>16)&255)/255.0f*6.2831853f;            // phase de scintillement
    float t     = tf*vel + ph;
    float tri   = fabsf(fmodf(t,2.0f)-1.0f)*2.0f-1.0f;        // va-et-vient -1..1
    int   off   = (int)lroundf(tri*range);
    float nearC = 1.0f-fabsf(tri);                            // 1 sur la ligne, 0 au bout
    float b     = 40.0f + 110.0f*(0.5f+0.5f*sinf(tf*0.12f+ph));
    px((int)along, PANEL_H/2+off, b*(0.2f+0.8f*nearC*nearC)*dim);
  }
}

// ─── BOULE — orbe central au bord deforme, halo et texture interne ───────────
static void fxBoule(uint32_t tf,float dim){
  static const float F[6] = {1.00f,1.31f,1.73f,2.11f,0.67f,0.89f};
  float ph[6]; for(int i=0;i<6;i++) ph[i]=tf*0.030f*F[i];
  const float R=13.0f; const int reach=(int)R+9;
  const float cx=(PANEL_W-1)/2.0f, cy=(PANEL_H-1)/2.0f;
  for(int y=(int)cy-reach;y<=(int)cy+reach;y++){
    if(y<0||y>=PANEL_H) continue;
    for(int x=(int)cx-reach;x<=(int)cx+reach;x++){
      if(x<0||x>=PANEL_W) continue;
      float dx=x-cx, dy=y-cy;
      float dist=sqrtf(dx*dx+dy*dy), ang=atan2f(dy,dx);
      // frequences non multiples entre elles -> le motif ne se referme jamais
      float rr = R + 2.6f*sinf(2*ang+ph[0]) + 1.9f*sinf(3*ang-ph[1])
                   + 1.4f*sinf(5*ang+ph[2]) + 1.0f*sinf(7*ang-ph[3]);
      float v;
      if(dist<rr){ float g=1.0f-dist/rr; v=sqrtf(g); }        // interieur : gradient doux
      else { float e=dist-rr; v=(e<3.0f)? 0.5f*(1.0f-e/3.0f) : 0.0f; }  // halo
      if(v<=0.0f) continue;
      float tex=0.82f+0.18f*sinf(dist*0.7f-ph[4]+2.0f*sinf(ang*2+ph[5]));
      px(x,y, v*tex*255.0f*dim);
    }
  }
}

// ─── OISEAU — silhouette importee, tournee de 90 deg antihoraire ─────────────
static void fxOiseau(uint32_t tf,float dim){
  int f = (int)((tf*0.5f)) % BIRD_FRAMES;
  const unsigned char* fr = BIRD_DATA + (uint32_t)f*BIRD_BYTES_PER_FRAME;
  // L'image etait posee avec une rotation de 90 deg ANTIHORAIRE (x,y)->(y,W-1-x).
  // On la tourne de 90 deg HORAIRE : les deux se compensent, l'oiseau s'affiche
  // donc dans le sens de la source.
  for(int y=0;y<BIRD_H;y++) for(int x=0;x<BIRD_W;x++){
    int i=y*BIRD_W+x;
    if(pgm_read_byte(&fr[i>>3]) & (0x80>>(i&7))) px(x, y, 255.0f*dim);
  }
}

// ─── CARACT (version jeu) — meme tableau de texte, camera DETERMINISTE ───────
//  demoCaract tire sa direction au hasard : parfait en demo, mais les 4 dalles
//  divergeraient. Ici la camera derive en diagonale avec deux oscillations
//  lentes : aussi erratique a l'oeil, mais calculee a partir de tf seul.
static void fxCaract(uint32_t tf,float dim){
  float ex = tf*0.44f + 30.0f*sinf(tf*0.0041f);
  float ey = tf*0.38f + 26.0f*sinf(tf*0.0033f+1.7f);
  int len=(int)strlen(CARACT_TXT), cols=CH_BOARD_COLS;
  int rows=(len+cols-1)/cols; if(rows<8) rows=8;
  int boardW=cols*CH_CW, boardH=rows*CH_CH;
  float camX=wrapf(ex,(float)boardW), camY=wrapf(ey,(float)boardH);
  for(int r=0;r<rows;r++) for(int c=0;c<cols;c++){
    int ti=r*cols+c; char ch=(ti<len)? CARACT_TXT[ti] : ' ';
    if(ch==' ') continue;
    float v=(185 + ((c*7+r*13)%5)*12) * dim;
    int gx0=c*CH_CW, gy0=r*CH_CH;
    for(int wx=0;wx<2;wx++) for(int wy=0;wy<2;wy++){
      int sx=gx0-(int)camX+wx*boardW, sy=gy0-(int)camY+wy*boardH;
      if(sx>-CH_CW && sx<PANEL_W && sy>-CH_CH && sy<PANEL_H) chDraw(sx,sy,ch,v);
    }
  }
}

// ═══════════════════════════════════════════════════════════════════════════
//  EFFETS "DEMO DU JEU" — chaque jeu a SA signature sur les 4 dalles
// ═══════════════════════════════════════════════════════════════════════════
//  Quand un jeu est selectionne ou joue, les 4 panneaux affichent TOUS la demo
//  de CE jeu : on joue a TRON -> c'est TRON qui tourne sur les dalles.
//  Tout est recalcule a chaque image a partir du NUMERO DE FRAME du jeu, sans
//  aucun etat local ni random() : les 4 dalles sont donc identiques, meme si
//  l'une d'elles a rate des trames radio.

// ─── TRON : DEUX motos-lumiere (jamais plus), chacune SA couleur ─────────────
//  Deux joueurs seulement -> deux couleurs de trait (vert J1, cyan J2). Le sillage
//  s'allonge doucement depuis le debut du cycle (peu de trait au depart) et reste
//  court (fluide, pas de fouillis). Trajet recalcule depuis tf : 4 dalles synchro.
#define TR_PERIOD 700          // duree d'un trajet (frames) avant de repartir
#define TR_STEPS  70           // longueur max d'un sillage (raccourci -> plus lisible)
static void fxTron(uint32_t tf,float dim){
  static const uint8_t HUES[2] = { 96, 150 };   // 96 = vert J1, 150 = cyan J2
  uint32_t cyc = tf / TR_PERIOD;
  uint32_t into= tf % TR_PERIOD;
  int shown = (int)(into/4); if(shown>TR_STEPS) shown=TR_STEPS;   // pousse plus doux
  static const int8_t DX[4]={1,0,-1,0}, DY[4]={0,1,0,-1};
  for(int m=0;m<2;m++){                                            // exactement 2 motos
    int x = m? PANEL_W-6 : 5, y = m? 5 : PANEL_H-6;
    int d = m? 2 : 0;
    uint8_t hue = HUES[m];
    for(int k=0;k<shown;k++){
      uint32_t h=hash32(cyc*7919U + (uint32_t)m*104729U + (uint32_t)k);
      if((h&7)==0) d=(d + (((h>>3)&1) ? 1 : 3)) & 3;             // virage a 90 deg
      int nx=x+DX[d]*3, ny=y+DY[d]*3;
      if(nx<2||nx>=PANEL_W-2){ d=(d+2)&3; nx=x+DX[d]*3; }        // rebond aux bords
      if(ny<2||ny>=PANEL_H-2){ d=(d+2)&3; ny=y+DY[d]*3; }
      for(int t=1;t<=3;t++){                                      // 1 px de granularite -> fluide
        int ax=x+(nx-x)*t/3, ay=y+(ny-y)*t/3;
        float age=(float)k/(shown>0?shown:1);                     // queue plus sombre
        pxc(ax,ay,hue,(55.0f+165.0f*age)*dim);
      }
      x=nx; y=ny;
    }
    for(int a=-1;a<=1;a++) for(int b=-1;b<=1;b++) pxc(x+a,y+b,hue,255.0f*dim);  // tete vive
  }
}

// ─── PONG : deux raquettes et une balle qui rebondit ────────────────────────
static void fxPong(uint32_t tf,float dim){
  const int M=4, PDH=14;
  float bx = fabsf(fmodf(tf*0.55f, 2.0f*(PANEL_W-2*M)) - (PANEL_W-2*M)) + M;
  float by = fabsf(fmodf(tf*0.37f, 2.0f*(PANEL_H-4))  - (PANEL_H-4))  + 2;
  for(int s=0;s<2;s++){
    int x = s? PANEL_W-M : M-1;
    int cy= (int)(by + (s?6:-6));
    if(cy<PDH/2) cy=PDH/2; if(cy>PANEL_H-PDH/2) cy=PANEL_H-PDH/2;
    for(int y=cy-PDH/2;y<=cy+PDH/2;y++){ px(x,y,220.0f*dim); px(x+(s?-1:1),y,120.0f*dim); }
  }
  for(int a=-1;a<=1;a++) for(int b=-1;b<=1;b++) px((int)bx+a,(int)by+b,255.0f*dim);
  for(int y=0;y<PANEL_H;y+=4) px(PANEL_W/2,y,45.0f*dim);        // filet
}

// ─── DUEL : deux tours de barres qui avancent l'une vers l'autre ────────────
static void fxDuel(uint32_t tf,float dim){
  uint32_t into = tf % 600;
  int n = (int)(into/26); if(n>10) n=10;
  for(int s=0;s<2;s++){
    for(int k=0;k<n;k++){
      uint32_t h=hash32((tf/600)*31337U + (uint32_t)s*7717U + (uint32_t)k);
      int hgt = 16 + (int)(h%18);
      int x0  = s? PANEL_W-5-k*6 : 1+k*6;
      int y0  = (PANEL_H-hgt)/2;
      float f = 0.45f + 0.55f*(float)k/(n>0?n:1);
      for(int x=x0;x<x0+4;x++) for(int y=y0;y<y0+hgt;y++)
        px(x,y,(x==x0||x==x0+3||y==y0||y==y0+hgt-1)? 235.0f*f*dim : 70.0f*f*dim);
    }
  }
}

// ─── INVADERS : la grille qui descend, et des tirs qui montent ──────────────
static void fxInvaders(uint32_t tf,float dim){
  uint32_t into=tf%900;
  int ox = (int)(fabsf(fmodf(tf*0.22f,16.0f)-8.0f));
  int oy = (int)(into/70);
  bool alt = ((tf/25)&1);
  for(int r=0;r<4;r++) for(int c=0;c<6;c++){
    int x=3+ox+c*10, y=4+oy+r*9;
    if(y>PANEL_H-10) continue;
    float v=(200.0f-r*18.0f)*dim;
    for(int i=0;i<7;i++){ px(x+i,y+1,v); px(x+i,y+3,v); }
    px(x,y,v); px(x+6,y,v); px(x+2,y+2,v); px(x+4,y+2,v);
    px(x+(alt?0:1),y+4,v); px(x+(alt?6:5),y+4,v);
  }
  for(int k=0;k<3;k++){
    uint32_t h=hash32((tf/40)*911U+(uint32_t)k);
    int bx=4+(int)(h%(PANEL_W-8));
    int by=PANEL_H-4-(int)((tf%40)*1.4f);
    if(by>0){ px(bx,by,255.0f*dim); px(bx,by+1,150.0f*dim); }
  }
  for(int x=0;x<PANEL_W;x++) px(x,PANEL_H-2,90.0f*dim);
}

// ─── CIRCUIT : boucle ANGULEUSE (trace oriente, comme les circuits du jeu) ────
//  Dans le jeu, le circuit est une figure faite d'angles droits ; la bille file
//  dessus et on marque quand elle passe sur une porte. On dessine donc un trace
//  ferme orthogonal (segments H/V), une bille avec trainee qui le parcourt, et
//  deux portes (segments epais). Tout est fonction de tf : 4 dalles synchro.
static const uint8_t CIRC_X[] = {  8, 40, 40, 55, 55, 24, 24,  8 };  // sommets du circuit
static const uint8_t CIRC_Y[] = { 10, 10, 22, 22, 54, 54, 40, 40 };  // (angles droits)
#define CIRC_N 8
// Position (x,y) a une distance `s` le long de la boucle. Renvoie aussi la longueur.
static int circLen(){
  int L=0; for(int i=0;i<CIRC_N;i++){ int j=(i+1)%CIRC_N;
    L += abs((int)CIRC_X[j]-CIRC_X[i]) + abs((int)CIRC_Y[j]-CIRC_Y[i]); }
  return L;
}
static void circAt(int s,int &ox,int &oy){
  int L=circLen(); s=((s%L)+L)%L;
  for(int i=0;i<CIRC_N;i++){ int j=(i+1)%CIRC_N;
    int seg=abs((int)CIRC_X[j]-CIRC_X[i]) + abs((int)CIRC_Y[j]-CIRC_Y[i]);
    if(s<=seg){ int dx=(CIRC_X[j]>CIRC_X[i])-(CIRC_X[j]<CIRC_X[i]);
                int dy=(CIRC_Y[j]>CIRC_Y[i])-(CIRC_Y[j]<CIRC_Y[i]);
                ox=CIRC_X[i]+dx*s; oy=CIRC_Y[i]+dy*s; return; }
    s-=seg; }
  ox=CIRC_X[0]; oy=CIRC_Y[0];
}
static void fxCircuit(uint32_t tf,float dim){
  int L=circLen();
  for(int s=0;s<L;s++){ int x,y; circAt(s,x,y); px(x,y,45.0f*dim); }   // trace du circuit
  for(int g=0;g<2;g++){                                                // deux portes epaisses
    int base=(g? L/6 : 2*L/3) + (int)((tf/600)*7);
    for(int k=-3;k<=3;k++){ int x,y; circAt(base+k,x,y); px(x,y,205.0f*dim); }
  }
  int head=(int)(tf*0.9f);                                             // bille + trainee
  for(int k=0;k<12;k++){ int x,y; circAt(head-k,x,y);
    float f=1.0f-(float)k/12.0f; px(x,y,255.0f*f*f*dim); }
}

// ─── PLATEFORME : le sol qui defile et le coureur qui saute ─────────────────
static void fxPlateforme(uint32_t tf,float dim){
  int scroll = (int)(tf*0.8f);
  for(int x=0;x<PANEL_W;x++){
    int cell=(x+scroll)/9;
    if(cell%5==3) continue;                                    // les trous
    uint32_t h=hash32((uint32_t)cell);
    int gy = PANEL_H-12 - (int)(h%3)*5;
    for(int y=gy;y<PANEL_H;y++) px(x,y,(y==gy?210.0f:55.0f)*dim);
  }
  float jump = fabsf(sinf(tf*0.10f));
  int rx=PANEL_W/3, ry=PANEL_H-16-(int)(jump*13);
  for(int y=0;y<6;y++) for(int x=0;x<4;x++) px(rx+x,ry+y,245.0f*dim);
  px(rx+1,ry-2,245.0f*dim); px(rx+2,ry-2,245.0f*dim);
}

// Rendu de l'effet associe au jeu `game`. `boost` (0..1) = renfort a l'appui.
static void fxRenderGame(uint8_t game,uint32_t tf,float boost){
  uint8_t fx = GAME_FX[game & 7];
  float dim = FX_GAIN[fx];
  switch(fx){
    case FX_CARACT:   fxCaract(tf,dim);     break;
    case FX_OISEAU:   fxOiseau(tf,dim);     break;
    case FX_DUEL:     fxDuel(tf,dim);       break;
    case FX_PONG:     fxPong(tf,dim);       break;
    case FX_TRON:     fxTron(tf,dim);       break;
    case FX_CIRCUIT:  fxCircuit(tf,dim);    break;
    case FX_PLATEF:   fxPlateforme(tf,dim); break;
    default:          fxInvaders(tf,dim);   break;
  }
  // FLASH DU BOUTON : l'appui du bouton de CE panneau (et de lui seul) le fait
  // blanchir brievement -> on voit tout de suite quelle dalle repond a quoi.
  if(boost>0.0f){
    uint8_t v=(uint8_t)(235*boost);
    for(int y=0;y<PANEL_H;y++) for(int x=0;x<PANEL_W;x++) px(x,y,v);
  }
}

// ─── VAGUES de reaction (anneaux qui s'etendent depuis le centre) ─────────────
struct Wave { uint32_t born; bool alive; };
Wave waves[WAVE_MAX];
static void spawnWave(uint32_t tf){
  for(int i=0;i<WAVE_MAX;i++) if(!waves[i].alive){ waves[i]={tf,true}; return; }
  // pool plein : on recycle la plus ancienne
  int oldest=0; for(int i=1;i<WAVE_MAX;i++) if(waves[i].born<waves[oldest].born) oldest=i;
  waves[oldest]={tf,true};
}
// Rendu additif des vagues. Renvoie le nombre de vagues encore vivantes.
static int drawWaves(uint32_t tf){
  int live=0; float cx=31.5f, cy=31.5f;
  for(int i=0;i<WAVE_MAX;i++){
    if(!waves[i].alive) continue;
    uint32_t age=tf-waves[i].born;
    if(age>WAVE_LIFE){ waves[i].alive=false; continue; }
    live++;
    float r=age*WAVE_SPEED;                        // rayon courant
    float fade=1.0f-(float)age/WAVE_LIFE;          // s'estompe avec l'age
    for(int y=0;y<PANEL_H;y++) for(int x=0;x<PANEL_W;x++){
      float d=fabsf(hypotf(x-cx,y-cy)-r);
      if(d>WAVE_THICK) continue;
      float v=(1.0f-d/WAVE_THICK)*255.0f*fade;     // anneau net et lumineux
      // additif : on renforce le pixel deja pose (relit via drawPixel non dispo,
      // donc on pose simplement la valeur max entre demo et vague, cote lumineux).
      px(x,y, v);
    }
  }
  return live;
}

// ═══════════════════════════════════════════════════════════════════════════
//  PROTOCOLE H — le panneau devient une CARTE-REPONSE lisible de loin
// ═══════════════════════════════════════════════════════════════════════════
//  NOTE : le texte passe par Adafruit_GFX, qui ignore les #define FLIP_X/FLIP_Y
//  (ceux-ci ne s'appliquent qu'a px()). Si le panneau est monte a l'envers,
//  utiliser matrix->setRotation(2) dans setup() plutot que FLIP_X+FLIP_Y.
static uint16_t hsv565(uint8_t h, uint8_t s, uint8_t v){
  uint8_t region=h/43, rem=(h-region*43)*6;
  uint8_t p=(v*(255-s))>>8, q=(v*(255-((s*rem)>>8)))>>8, t=(v*(255-((s*(255-rem))>>8)))>>8;
  uint8_t r,g,b;
  switch(region){ case 0:r=v;g=t;b=p;break; case 1:r=q;g=v;b=p;break; case 2:r=p;g=v;b=t;break;
                  case 3:r=p;g=q;b=v;break; case 4:r=t;g=p;b=v;break; default:r=v;g=p;b=q;break; }
  return matrix->color565(r,g,b);
}
static void qText(const char* s, int y, uint8_t sz, uint16_t c){
  if(!s||!*s) return;
  int w=(int)strlen(s)*6*sz;
  matrix->setTextSize(sz); matrix->setTextColor(c);
  matrix->setCursor((PANEL_W-w)/2, y); matrix->print(s);
}
// Rendu d'une carte-reponse. tf = compteur de frames (pulsations).
static void drawQuizCard(const QuizPacket &q, uint32_t tf){
  float p = 0.5f + 0.5f*sinf(tf*0.14f);
  uint8_t hue = q.hue, sat = 220, val = 235;
  bool big = (q.mode==PHM_BIG);
  switch(q.mode){
    case PHM_OK:  hue=90;  val=(uint8_t)(200+55*p);  break;   // vert pulsant
    case PHM_KO:  hue=0;   val=225;                  break;   // rouge
    case PHM_DIM: sat=200; val=55;                   break;   // attenue
    default: break;
  }
  uint16_t cBorder = hsv565(hue,sat,(uint8_t)(val*0.85f));
  uint16_t cText   = hsv565(hue,(q.mode==PHM_DIM)?200:35,val);

  // cadre : double trait si la reponse est designee comme juste
  matrix->drawRoundRect(1,1,PANEL_W-2,PANEL_H-2,6,cBorder);
  if(q.mode==PHM_OK||q.mode==PHM_KO) matrix->drawRoundRect(3,3,PANEL_W-6,PANEL_H-6,5,cBorder);
  // halo interieur discret sur la bonne reponse
  if(q.mode==PHM_OK){
    uint16_t glow = hsv565(hue,sat,(uint8_t)(40*p));
    matrix->drawRoundRect(5,5,PANEL_W-10,PANEL_H-10,4,glow);
  }

  bool two = (q.l2[0]!=0);
  if(big){ qText(q.l1, two?16:24, 2, cText); if(two) qText(q.l2, 36, 2, cText); }
  else   { qText(q.l1, two?24:28, 1, cText); if(two) qText(q.l2, 34, 1, cText); }

  // liseret du bas : rappelle a quel joueur / bouton ce panneau appartient
  matrix->fillRect(6,PANEL_H-6,PANEL_W-12,2, hsv565(q.hue,220,(uint8_t)(110+60*p)));
}

// ═══════════════════════════════════════════════════════════════════════════
//  HUSKYLENS — premier rendu des donnees camera relayees par le pad (type=4)
// ═══════════════════════════════════════════════════════════════════════════
//  (x,y) du repere HuskyLens 320x240 -> dalle 64x64. Couleur = ID appris.
//  Trainee = deplacement, boite = taille de l'objet, reticule = position.
//  Sans objet (found=0) : ligne de balayage = "camera active, cherche".
#define HK_TRAIL 18
static int hkTX[HK_TRAIL], hkTY[HK_TRAIL]; static int hkN=0, hkHead=-1;
static void fxHusky(uint32_t tf, uint8_t found, int16_t x,int16_t y,int16_t w,int16_t h, uint8_t id){
  if(!found){
    hkN=0; hkHead=-1;                                   // on oublie la trainee
    int sy=(int)(fabsf(fmodf(tf*0.6f,(float)(2*PANEL_H)) - PANEL_H));   // va-et-vient
    for(int i=0;i<PANEL_W;i++) pxc(i, sy, 32, 70);      // balayage ambre discret
    return;
  }
  int sx=(int)(((int32_t)x*PANEL_W)/320);
  int sy=(int)(((int32_t)y*PANEL_H)/240);
  if(sx<0)sx=0; if(sx>=PANEL_W)sx=PANEL_W-1;
  if(sy<0)sy=0; if(sy>=PANEL_H)sy=PANEL_H-1;
  hkHead=(hkHead+1)%HK_TRAIL; hkTX[hkHead]=sx; hkTY[hkHead]=sy; if(hkN<HK_TRAIL)hkN++;
  uint8_t hue = id? (uint8_t)(id*37+20) : 96;           // couleur par ID (vert par defaut)
  for(int k=hkN-1;k>=1;k--){                            // trainee : vieux -> recent
    int idx=(hkHead-k+HK_TRAIL*2)%HK_TRAIL;
    float f=1.0f-(float)k/HK_TRAIL;
    pxc(hkTX[idx],hkTY[idx], hue, 40.0f+150.0f*f);
  }
  int bw=(int)(((int32_t)w*PANEL_W)/320)/2, bh=(int)(((int32_t)h*PANEL_H)/240)/2;
  if(bw<2)bw=2; if(bw>PANEL_W/2)bw=PANEL_W/2;
  if(bh<2)bh=2; if(bh>PANEL_H/2)bh=PANEL_H/2;
  for(int i=-bw;i<=bw;i++){ pxc(sx+i,sy-bh,hue,150); pxc(sx+i,sy+bh,hue,150); }  // boite
  for(int j=-bh;j<=bh;j++){ pxc(sx-bw,sy+j,hue,150); pxc(sx+bw,sy+j,hue,150); }
  for(int i=-3;i<=3;i++){ pxc(sx+i,sy,hue,255); pxc(sx,sy+i,hue,255); }          // reticule
}

// ═══════════════════════════════════════════════════════════════════════════
void setup(){
  Serial.begin(115200); delay(200);
  Serial.printf("MATRICE CONTROLE v2 - panneau #%d - %dx%d\n", MATRIX_INDEX, PANEL_W, PANEL_H);

  HUB75_I2S_CFG cfg(PANEL_RES_X, PANEL_RES_Y, PANEL_CHAIN);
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
  cfg.i2sspeed    = I2S_FAST ? HUB75_I2S_CFG::HZ_16M : HUB75_I2S_CFG::HZ_8M;
  cfg.double_buff = true;
  cfg.min_refresh_rate = MIN_REFRESH_HZ;
  cfg.setPixelColorDepthBits(COLOR_DEPTH_BITS);

  matrix = new MatrixPanel_I2S_DMA(cfg);
  matrix->begin();
  matrix->setBrightness8(GLOBAL_BRIGHTNESS);
  matrix->clearScreen();

  radioInit();
}

void loop(){
  static uint32_t last=0; const uint32_t FRAME_MS=20;    // ~50 img/s
  uint32_t now=millis();
  if(now-last < FRAME_MS){ delay(1); return; }
  last=now;

  static uint32_t tf=0; tf++;

  // Instantane du pad.
  uint8_t buttons; uint32_t pMs;
  portENTER_CRITICAL(&rmux); buttons=rButtons; pMs=rPadMs; portEXIT_CRITICAL(&rmux);
  bool havePad = (pMs!=0) && (now-pMs < PAD_TIMEOUT_MS);
  uint8_t myBit = (uint8_t)(1u << (MATRIX_INDEX & 3));

  // Front montant de MON bouton -> nouvelle vague + on repousse la veille.
  static uint8_t prevB=0;
  static uint32_t lastPress=0;
  uint8_t curB = havePad? buttons : 0;
  if((curB & myBit) && !(prevB & myBit)){ spawnWave(tf); lastPress=tf; }
  prevB=curB;

  bool reacting = (tf - lastPress) < IDLE_FRAMES;

  // Instantane de la trame PROTOCOLE H.
  QuizPacket q; uint32_t qAt;
  portENTER_CRITICAL(&rmux); q=qCur; qAt=qMs; portEXIT_CRITICAL(&rmux);
  bool quiz = (qAt!=0) && (now-qAt < QUIZ_TIMEOUT_MS) && (q.mode!=PHM_AMBIANCE);

  // Instantane de l'etat du jeu (type=2) : quel jeu tourne, et sur quelle frame.
  uint8_t gGame,gPhase; uint32_t gFrame,gAt;
  portENTER_CRITICAL(&rmux); gGame=sGame; gPhase=sPhase; gFrame=sFrame; gAt=sMs; portEXIT_CRITICAL(&rmux);
  bool inGame = (gAt!=0) && (now-gAt < STATE_TIMEOUT_MS) && (gPhase>=1);

  // Instantane des donnees camera HuskyLens (type=4) relayees par le pad.
  uint8_t hF,hI; int16_t hx,hy,hw,hh; uint32_t hAt;
  portENTER_CRITICAL(&rmux); hF=hkFound; hI=hkId; hx=hkX; hy=hkY; hw=hkW; hh=hkH; hAt=hkMs; portEXIT_CRITICAL(&rmux);
  bool haveHusky = (hAt!=0) && (now-hAt < HUSKY_TIMEOUT_MS);

  matrix->clearScreen();

  if(quiz){
    // PROTOCOLE H : ce panneau affiche une reponse. Une vague reste declenchee
    // a l'appui de SON bouton -> le joueur voit lequel il vient de choisir.
    if(reacting) drawWaves(tf);
    drawQuizCard(q, tf);
    matrix->flipDMABuffer();
    return;
  }

  if(inGame){
    // UN JEU TOURNE : les 4 dalles affichent LE MEME effet, celui du jeu, cale
    // sur SA frame -> parfaitement synchrones. Plus de vague d'onde ici : le
    // renfort a l'appui est un simple gain de luminosite, bref et discret.
    float boost = (tf-lastPress < 12) ? (1.0f-(tf-lastPress)/12.0f) : 0.0f;
    fxRenderGame(gGame, gFrame, boost);
    for(int i=0;i<WAVE_MAX;i++) waves[i].alive=false;
  } else if(haveHusky){
    // PREMIER RENDU CAMERA : la dalle suit l'objet vu par la HuskyLens (via pad).
    fxHusky(tf, hF, hx, hy, hw, hh, hI);
    for(int i=0;i<WAVE_MAX;i++) waves[i].alive=false;
  } else if(reacting){
    // Pas de jeu diffuse (pad seul) : on garde la reaction historique.
    demoRender(0, tf, 0.10f);                 // ONDE en filigrane pendant la reaction
    drawWaves(tf);
  } else {
    // MODE DEMO : effets monochromes qui se succedent, avec fondu de transition.
    uint32_t idx  = tf / DEMO_CYCLE_FRAMES;
    uint32_t into = tf % DEMO_CYCLE_FRAMES;
    float fade=1.0f;
    if(into < 40)                     fade = into/40.0f;                 // fondu d'entree
    else if(into > DEMO_CYCLE_FRAMES-40) fade=(DEMO_CYCLE_FRAMES-into)/40.0f; // fondu de sortie
    demoRender((int)idx, tf, fade);
    // On purge d'eventuelles vagues residuelles.
    for(int i=0;i<WAVE_MAX;i++) waves[i].alive=false;
  }

  matrix->flipDMABuffer();
}
