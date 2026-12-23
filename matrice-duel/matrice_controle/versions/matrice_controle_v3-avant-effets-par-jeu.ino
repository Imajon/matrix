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

portMUX_TYPE rmux = portMUX_INITIALIZER_UNLOCKED;
volatile uint8_t  rButtons=0; volatile uint32_t rPadMs=0;
QuizPacket qCur = {};  volatile uint32_t qMs=0;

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
  if(p.type==3 && len >= (int)sizeof(QuizPacket)){ // PROTOCOLE H
    QuizPacket q; memcpy(&q,d,sizeof(q));
    if(q.slot != (uint8_t)(MATRIX_INDEX & 3)) return;   // pas pour ce panneau
    portENTER_CRITICAL_ISR(&rmux);
    qCur = q; qMs = millis();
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

// ─── Effets DEMO (monochromes, plein cadre) ──────────────────────────────
//  Trois effets seulement, repris de matrice_effets : ONDE, CARACT et CUBE.
//  (BANDES et PLASMA ont ete retires.) Tous dessinent via px() : niveau de gris
//  0..255, `dim` = fondu de transition applique par demoRender().

// 0 : ONDE — anneaux concentriques lents depuis le centre.
static void demoOnde(uint32_t tf,float dim){
  float cx=31.5f, cy=31.5f, ph=tf*0.10f;
  for(int y=0;y<PANEL_H;y++) for(int x=0;x<PANEL_W;x++){
    float r=hypotf(x-cx,y-cy);
    float w=0.5f+0.5f*sinf(r*0.42f - ph); w*=w;
    px(x,y, w*200.0f*dim);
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
    case 0:  demoOnde(tf,dim);   break;
    case 1:  demoCaract(tf,dim); break;
    default: demoCube(tf,dim);   break;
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

  matrix->clearScreen();

  if(quiz){
    // PROTOCOLE H : ce panneau affiche une reponse. Une vague reste declenchee
    // a l'appui de SON bouton -> le joueur voit lequel il vient de choisir.
    if(reacting) drawWaves(tf);
    drawQuizCard(q, tf);
    matrix->flipDMABuffer();
    return;
  }

  if(reacting){
    // Fond tres attenue pour ne pas etre noir entre deux vagues, + vagues nettes.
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
