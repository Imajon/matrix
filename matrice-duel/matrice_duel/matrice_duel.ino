/* ============================================================================
 * MATRICE DUEL — STACKER (dans la longueur)   —  ESP32-S3 + HUB75
 * ----------------------------------------------------------------------------
 * Portage du prototype web (matrice-duel v3) sur 3 dalles 64x64 CHAINEES
 * => afficheur 192 x 64. J1 (gauche) et J2 (droite) se font face.
 *
 * Chaque joueur empile un "pont" de barres verticales qui AVANCE vers le
 * centre (mecanique du OASIS Stacker pivotee de 90 deg). Une barre glisse en
 * hauteur, un bouton la pose devant la precedente ; l'exces de HAUTEUR est
 * coupe. Chaque barre posee TIRE droit devant sur toute sa hauteur : plus on
 * pose haut et aligne, plus on erode l'adversaire. Pointe adverse rongee a
 * zero => elle recule. Atteindre le centre (portee REACH) ou raser la tour
 * d'en face = victoire.
 *
 * Materiel : identique aux jeux OASIS / matrice_effets.
 *   - ESP32-S3 + adaptateur Seengreat (HUB75), FQBN esp32:esp32:esp32s3
 *   - Librairie : ESP32-HUB75-MatrixPanel-I2S-DMA (mrfaptastic / ESP32-HUB75)
 *   - 2 boutons vers GND (un par joueur) : voir PIN_P1 / PIN_P2.
 *
 * Compilation : compiler-matrice_duel.bat  (ou l'IDE Arduino 2).
 * ==========================================================================*/

#include <ESP32-HUB75-MatrixPanel-I2S-DMA.h>
#include <WiFi.h>
#include <esp_now.h>
#include <esp_wifi.h>
#include <string.h>
#include "bird_frames.h"       // 59 frames 64x64 (silhouette 1 bit) pour le jeu OISEAU

// ─── Adaptateur Seengreat : 2 = revision recente (defaut), 1 = ancienne ──────
#define SEENGREAT_VERSION 2

// ─── Panneau : DOUBLE matrice 64x64 chainee => 128 x 64 ──────────────────────
// (Passer PANEL_CHAIN a 3 pour la version 3 dalles = 192x64 ; penser a remonter
//  REACH en consequence.)
#define PANEL_RES_X 64
#define PANEL_RES_Y 64
#define PANEL_CHAIN 2
#define PANEL_W (PANEL_RES_X * PANEL_CHAIN)   // 128
#define PANEL_H PANEL_RES_Y                   // 64
#define GLOBAL_BRIGHTNESS 180                  // 0..255

// ─── PROTOCOLE H : experience guidee (quiz + enigmes + jeux) ─────────────────
//   1 = la machine guide les joueurs (scenario "Preuve d'humanite", voir
//       SCENARIO-A-PROTOCOLE-H.md et protocole_h.h)
//   0 = comportement historique : menu de selection de jeu au bouton SELECT.
//   Impose a la compilation par les deux menus, ne pas editer ici :
//     compiler-JEU-SIMPLE.bat -> -DPROTOCOLE_H=0 (menu de jeux)
//     compiler-JEU-ENIGME.bat -> -DPROTOCOLE_H=1 (experience guidee)
#ifndef PROTOCOLE_H
  #define PROTOCOLE_H 1
#endif

// Intensite (0..1) du DECOR PARALLAX en fond du jeu de PLATEFORME (filigrane).
// 0 = eteint, 1 = plein. A ajuster ici.
static float PL_BG_DIM = 0.35f;

// ─── Boutons (un par joueur, vers GND, INPUT_PULLUP => actif a l'etat BAS) ───
//   PIN_P1 = GPIO0 (bouton BOOT, deja tire au +).  PIN_P2 = GPIO42 (libre).
//   Ces GPIO ne sont pas utilises par le HUB75 Seengreat.
#define PIN_P1  0
#define PIN_P2  42

MatrixPanel_I2S_DMA *matrix = nullptr;

// Declarations anticipees : le pre-processeur Arduino insere les prototypes des
// fonctions EN TETE du fichier, avant les definitions de struct. Sans ces
// forward declarations, les prototypes qui prennent un Player&/Shot* echouent.
struct Player; struct Shot; struct Spark; struct Fall; struct Leaf; struct PlAv; struct ICannon;

// ─── Reglages de jeu (identiques au prototype web) ───────────────────────────
static const int   COL_W       = 3;     // largeur d'une barre (px)
static const int   REACH       = PANEL_W/(2*COL_W) - 2;  // longueur MAX de la tour (14 sur 128, 22 sur 192)
static const int   START_HP    = 90;    // POINTS DE VIE (defaite n2) ; principal reglage de DUREE
static const int   MIN_WIDTH   = 2;     // largeur de plateforme sous laquelle elle S'ECROULE (defaite n1)
static const int   HITS_RED    = 8;     // nb d'impacts pour rougir une barre a fond
static const int   START_H     = 24;    // hauteur de depart d'une barre
static const float BASE_SPEED  = 0.9f;  // glissement (px/frame)
static const float SPEED_STEP  = 0.14f;
static const float SPEED_MAX   = 3.2f;
static const float FIRE_SPEED  = 2.8f;  // vitesse des particules
// Salve = f(precision de la pose). n = nh * (nh/sh) * GAIN  (+ bonus si parfait).
//   nh = surface conservee (alignee avec la barre du dessous) ; sh = surface tentee.
//   -> pose parfaite (nh=sh) = grosse salve ; pose ratee (perte de surface) = quasi rien.
static const float PARTICLE_GAIN = 0.22f;
// Une pose MAL ALIGNEE ne doit pas etre quasi inoffensive : son efficacite est
// bornee par ALIGN_FLOOR (au lieu d'etre proportionnelle a l'alignement) et
// relevee par STACK_GAIN. Empiler reste payant meme quand on rate le calage ;
// la pose parfaite garde son avantage (elle a en plus PERFECT_BONUS + combo).
static const float ALIGN_FLOOR   = 0.55f;   // efficacite plancher d'une pose ratee (0..1)
static const float STACK_GAIN    = 1.45f;   // gain de degats des poses non parfaites
static const int   PERFECT_BONUS = 2;   // particules en plus si aucune perte de surface
static const int   COMBO_CAP     = 4;   // bonus max des poses parfaites consecutives (anti-abus)
static const uint32_t TIMER_FRAMES = 3000;  // chrono ~60 s (a ~50 img/s)

// Decor facon "jeu en T" (T_fx.h) : cometes AMBRE montantes (1/4 rouges) sur
// toute la largeur + feuilles vert->marron qui tombent. ATTENUE pour ne pas
// gener le jeu (DECOR_DIM).
static const int   NP        = 30;      // cometes (pluie jaune/rouge)
static const int   NLEAF     = 18;      // feuilles
static const float DECOR_DIM = 0.75f;   // attenuation globale du decor
static const float MONO_R = 1.00f, MONO_G = 0.60f, MONO_B = 0.18f;  // teinte ambre

static int heightCap(int col){
  if (col >= REACH - 1) return 8;
  if (col >= REACH - 4) return 16;
  return START_H;
}
static float moveSpeed(int col){
  float s = BASE_SPEED + col * SPEED_STEP;
  return s > SPEED_MAX ? SPEED_MAX : s;
}
// x du bord "avant" (face a l'adversaire) de la colonne col
static int frontX(int side, int col){ return side==1 ? (col+1)*COL_W : PANEL_W-(col+1)*COL_W; }
// x du bord gauche (pour dessiner) de la colonne col
static int colX  (int side, int col){ return side==1 ? col*COL_W     : PANEL_W-(col+1)*COL_W; }

// ─── Couleur HSV -> 565 (facon OASIS Stacker) ────────────────────────────────
static uint16_t hsv565(uint8_t h, uint8_t s, uint8_t v){
  uint8_t region = h / 43;
  uint8_t rem    = (h - region*43) * 6;
  uint8_t p = (v * (255 - s)) >> 8;
  uint8_t q = (v * (255 - ((s * rem) >> 8))) >> 8;
  uint8_t t = (v * (255 - ((s * (255 - rem)) >> 8))) >> 8;
  uint8_t r,g,b;
  switch(region){
    case 0: r=v; g=t; b=p; break;   case 1: r=q; g=v; b=p; break;
    case 2: r=p; g=v; b=t; break;   case 3: r=p; g=q; b=v; break;
    case 4: r=t; g=p; b=v; break;   default:r=v; g=p; b=q; break;
  }
  return matrix->color565(r,g,b);
}
// Version RGB, pour melanger la couleur d'une barre vers le rouge selon les impacts.
static void hsvRGB(uint8_t h, uint8_t s, uint8_t v, uint8_t &r, uint8_t &g, uint8_t &b){
  uint8_t region=h/43, rem=(h-region*43)*6;
  uint8_t p=(v*(255-s))>>8, q=(v*(255-((s*rem)>>8)))>>8, t=(v*(255-((s*(255-rem))>>8)))>>8;
  switch(region){ case 0:r=v;g=t;b=p;break; case 1:r=q;g=v;b=p;break; case 2:r=p;g=v;b=t;break;
    case 3:r=p;g=q;b=v;break; case 4:r=t;g=p;b=v;break; default:r=v;g=p;b=q;break; }
}
// Couleur d'une barre "chauffee" : melange vers le rouge (255,45,35) selon d (0..1).
static inline uint16_t heatColor(uint8_t h, uint8_t s, uint8_t v, float d){
  uint8_t r,g,b; hsvRGB(h,s,v,r,g,b);
  if(d<0)d=0; if(d>1)d=1;
  r=(uint8_t)(r*(1-d)+255*d); g=(uint8_t)(g*(1-d)+45*d); b=(uint8_t)(b*(1-d)+35*d);
  return matrix->color565(r,g,b);
}
static const uint8_t HUE1 = 96;    // J1 vert
static const uint8_t HUE2 = 150;   // J2 cyan
static uint16_t COL_SHOT, COL_ERODE, COL_CORE, COL_SEP;

// ─── Etat du jeu ─────────────────────────────────────────────────────────────
struct Player {
  int   side;                 // 1 = gauche, 2 = droite
  uint8_t hueBase;
  int   sy[REACH], sh[REACH]; // barres posees (y, hauteur), index 0 = au mur
  uint8_t shue[REACH];
  int   shits[REACH];         // impacts recus par barre (-> rougissement)
  int   hp;                   // points de vie (0 = perdu)
  int   count;                // nb de barres = portee atteinte
  int   perfectStreak;        // poses parfaites consecutives (bonus combo)
  uint32_t flashUntil;        // frame jusqu'a laquelle la barre sommet flashe (bonus visuel)
  bool  sliderOn;
  float sldY;  int sldH;  int sldDir;  float sldSpeed;
  uint8_t hueShift;
  bool  over, won;
};
Player P1, P2;

struct Shot { float x,y,vx,vy; int owner; int delay; bool alive; };
struct Spark{ float x,y,vx,vy; int life; bool big; bool alive; };
struct Fall { float x,y,vy; int h; uint8_t hue; bool alive; };
struct Comet { int lane; float pos0, spd; int len; float amp; bool red; };
struct Leaf  { float baseX, phase, fallSpd, swayAmp, swayFreq, phase2; };

#define MAX_SHOTS  256
#define MAX_SPARKS 120
#define MAX_FALLS  40
Shot  shots[MAX_SHOTS];
Spark sparks[MAX_SPARKS];
Fall  falls[MAX_FALLS];
Comet CM[NP];
Leaf  LF[NLEAF];

enum Mode { ATTRACT, PLAY, OVER };
Mode  mode = ATTRACT;
int   winner = 0;
uint32_t frame = 0;
uint32_t gameStart = 0;        // frame de debut de partie (pour le chrono)
uint32_t introUntil = 0;       // fin du mode d'emploi (les jeux demarrent apres)
static const int INTRO_FRAMES = 480;   // mode d'emploi : ~9,5 s (un seul ecran, textes defilants)
// FIN DE PARTIE : les entrees sont GELEES le temps de la celebration, pour que
// personne ne relance une partie par un appui reflexe et que chacun ait le
// temps de VOULOIR sortir. Ensuite seulement l'ecran de choix apparait.
static const uint32_t OVER_LOCK_FRAMES = 120;   // ~2,4 s intouchables
uint32_t overUntil = 0;                         // frame de fin de la temporisation

// Etat radio (rempli par la callback ESP-NOW, lu par le jeu et le debug ecran)
portMUX_TYPE      remoteMux     = portMUX_INITIALIZER_UNLOCKED;
volatile uint8_t  remoteButtons = 0;
volatile uint32_t remoteSeq     = 0;
volatile uint32_t remoteAtMs    = 0;

// ─── Helpers pool ────────────────────────────────────────────────────────────
static Shot*  freeShot (){ for(int i=0;i<MAX_SHOTS;i++)  if(!shots[i].alive)  return &shots[i];  return nullptr; }
static Spark* freeSpark(){ for(int i=0;i<MAX_SPARKS;i++) if(!sparks[i].alive) return &sparks[i]; return nullptr; }
static Fall*  freeFall (){ for(int i=0;i<MAX_FALLS;i++)  if(!falls[i].alive)  return &falls[i];  return nullptr; }

static void addSpark(float x,float y,int dir,bool big){
  int n = big ? 9 : 3;
  for(int i=0;i<n;i++){ Spark* s=freeSpark(); if(!s) break;
    s->x = x + (random(0,100)/50.0f - 1.0f);
    s->y = y;
    s->vx = dir * (random(0,100)/100.0f);
    s->vy = (random(0,100)/100.0f - 0.5f) * 1.3f;
    s->life = big ? 16 : 9; s->big = big; s->alive = true; }
}
static void addFall(uint8_t hue,int x,int y,int h){
  Fall* f=freeFall(); if(!f) return;
  f->x=x; f->y=y; f->h=h; f->vy=0.4f; f->hue=hue; f->alive=true;
}

// ─── Initialisation ──────────────────────────────────────────────────────────
static void spawnSlider(Player &pl){
  int col = pl.count;
  int ref = (col >= REACH) ? REACH-1 : col-1;        // au max : on rejoue sur le sommet
  int rc  = (col >= REACH) ? REACH-1 : col;
  int h = (ref >= 0 ? pl.sh[ref] : START_H);
  int cap = heightCap(rc); if(h>cap) h=cap; if(h<2) h=2;
  pl.sliderOn = true; pl.sldY = 0; pl.sldH = h; pl.sldDir = 1; pl.sldSpeed = moveSpeed(rc);
}
static void initPlayer(Player &pl,int side){
  pl.side=side; pl.hueBase = side==1?HUE1:HUE2; pl.count=0;
  pl.over=false; pl.won=false; pl.hueShift=0; pl.hp=START_HP;
  pl.perfectStreak=0; pl.flashUntil=0;
  for(int i=0;i<REACH;i++) pl.shits[i]=0;
  spawnSlider(pl);
}
static void fxSeed(){
  for(int i=0;i<NP;i++){
    CM[i].lane = random(0,PANEL_W);
    CM[i].pos0 = random(0,PANEL_H);
    CM[i].spd  = 0.30f + 0.60f*(random(0,1000)/1000.0f);
    CM[i].len  = 6 + random(0,12);
    CM[i].amp  = 0.5f + 0.5f*(random(0,1000)/1000.0f);
    CM[i].red  = (i % 4 == 0);                       // 1 comete sur 4 = rouge
  }
  for(int i=0;i<NLEAF;i++){
    LF[i].baseX    = random(0,PANEL_W);
    LF[i].phase    = random(0,PANEL_H);
    LF[i].fallSpd  = 0.20f + 0.30f*(random(0,1000)/1000.0f);
    LF[i].swayAmp  = 3 + random(0,6);
    LF[i].swayFreq = 0.03f + 0.05f*(random(0,1000)/1000.0f);
    LF[i].phase2   = random(0,628)/100.0f;
  }
}
// Decor "jeu en T" : cometes ambre/rouge montantes + feuilles vert->marron.
static inline void amberRGB(float I, uint8_t &r,uint8_t &g,uint8_t &b){
  if(I<0)I=0; if(I>1)I=1; r=(uint8_t)(I*MONO_R*255); g=(uint8_t)(I*MONO_G*255); b=(uint8_t)(I*MONO_B*255);
}
static void drawDecor(){
  for(int i=0;i<NP;i++){                             // pluie jaune/rouge (cometes)
    Comet &c=CM[i];
    float hv = fmodf(c.pos0 + c.spd*frame, (float)PANEL_H);   // tete qui monte
    for(int k=0;k<c.len;k++){
      float f = 1.0f - (float)k/c.len;
      float I = c.amp * f*f * DECOR_DIM;
      int y = (PANEL_H-1) - (int)hv + k;                       // trainee vers le bas
      if(y<0||y>=PANEL_H) continue;
      uint8_t r,g,b;
      if(c.red){ float II=I>1?1:I; r=(uint8_t)(II*255); g=(uint8_t)(I*40); b=(uint8_t)(I*25); }
      else amberRGB(I,r,g,b);
      matrix->drawPixel(c.lane, y, matrix->color565(r,g,b));
    }
  }
  for(int i=0;i<NLEAF;i++){                          // feuilles vert->marron
    Leaf &l=LF[i];
    float y = fmodf(l.fallSpd*frame + l.phase, (float)PANEL_H);
    float x = l.baseX + l.swayAmp*sinf(frame*l.swayFreq + l.phase2);
    float prog = y/(float)PANEL_H;                    // en tombant -> brunit
    float tw = (0.55f + 0.45f*sinf(frame*0.18f + i)) * DECOR_DIM;
    uint8_t r=(uint8_t)((70*(1-prog)+120*prog)*tw), g=(uint8_t)((175*(1-prog)+65*prog)*tw), b=(uint8_t)((40*(1-prog)+20*prog)*tw);
    int ix=(int)lroundf(x); if(ix<0)ix+=PANEL_W; if(ix>=PANEL_W)ix-=PANEL_W;
    int iy=(int)y;
    if(iy>=0&&iy<PANEL_H&&ix>=0&&ix<PANEL_W){
      matrix->drawPixel(ix,iy, matrix->color565(r,g,b));
      int dh=(sinf(frame*l.swayFreq+l.phase2)>0)?1:-1, nx=ix+dh;
      if(nx>=0&&nx<PANEL_W) matrix->drawPixel(nx,iy, matrix->color565(r/2,g/2,b/2));
    }
  }
}
static void newGame(){
  for(int i=0;i<MAX_SHOTS;i++)  shots[i].alive=false;
  for(int i=0;i<MAX_SPARKS;i++) sparks[i].alive=false;
  for(int i=0;i<MAX_FALLS;i++)  falls[i].alive=false;
  initPlayer(P1,1); initPlayer(P2,2);
  winner=0; mode=PLAY; gameStart=(frame<introUntil)?introUntil:frame;   // chrono demarre apres l'intro
}
// Surface totale d'une plateforme (somme des hauteurs de barres) -> departage au chrono.
static int platformSurface(Player &pl){ int s=0; for(int c=0;c<pl.count;c++) s+=pl.sh[c]; return s; }
// Fin de partie au chrono : la plus GRANDE plateforme l'emporte (PV en departage).
static void resolveTimeout(){
  int s1=platformSurface(P1), s2=platformSurface(P2);
  int w;
  if(s1!=s2) w = (s1>s2)?1:2;
  else if(P1.hp!=P2.hp) w = (P1.hp>P2.hp)?1:2;
  else w = 1;
  endGame(w);
}
static void endGame(int w){ if(mode!=PLAY) return; winner=w; mode=OVER; startVictory(w); }

// ─── Tir d'une salve vers l'adversaire ───────────────────────────────────────
// sh = surface tentee (hauteur du slider), nh = surface conservee (alignee).
static void fireVolley(Player &pl,int sh,int nh){
  if(nh<=0) return;
  Player &foe = (pl.side==1)?P2:P1;
  float align = (float)nh/(float)sh;                 // 1 = parfait
  bool  perfect = (sh - nh) <= 0;
  // Efficacite de la superposition : plancher ALIGN_FLOOR + bonus STACK_GAIN
  // quand ce n'est pas parfait -> une pose de travers fait mal quand meme.
  float eff = perfect ? 1.0f
                      : (ALIGN_FLOOR + (1.0f-ALIGN_FLOOR)*align) * STACK_GAIN;
  int n = (int)lroundf(nh * eff * PARTICLE_GAIN);
  if(perfect){                                        // pose PARFAITE : bonus + combo (plafonne)
    int combo = pl.perfectStreak - 1; if(combo<0)combo=0; if(combo>COMBO_CAP)combo=COMBO_CAP;
    n += PERFECT_BONUS + combo;
  }
  if(n < 1) n = 1;                                    // toute superposition valide fait des degats
  int col = (pl.count>0? pl.count-1 : 0); if(col>=REACH) col=REACH-1;
  int fx = frontX(pl.side,col);
  float vx = pl.side==1 ? FIRE_SPEED : -FIRE_SPEED;
  int by = pl.sy[col], bh = pl.sh[col];
  int foeCol = foe.count>0 ? foe.count-1 : 0; if(foeCol>=REACH) foeCol=REACH-1;
  int tgtX = frontX(foe.side, foeCol);
  float tgtY = foe.count>0 ? (foe.sy[foeCol] + foe.sh[foeCol]/2.0f) : PANEL_H/2.0f;
  float time = fabs(tgtX - fx)/FIRE_SPEED; if(time<1) time=1;
  for(int i=0;i<n;i++){
    Shot* s=freeShot(); if(!s) break;
    float y0 = by + random(0,100)/100.0f * bh;
    float ty = tgtY + (random(0,100)/100.0f - 0.5f)*6.0f;
    s->x=fx; s->y=y0; s->vx=vx; s->vy=(ty-y0)/time;
    s->owner=pl.side; s->delay=i*3; s->alive=true;
  }
}

// ─── Poser une barre ─────────────────────────────────────────────────────────
static void lockRow(Player &pl){
  if(pl.over || !pl.sliderOn || mode!=PLAY) return;
  int col   = pl.count;
  bool atMax = (col >= REACH);
  int ref   = atMax ? REACH-1 : col-1;              // barre de reference (dessous / sommet)
  int belowY = (ref>=0? pl.sy[ref] : 0);
  int belowH = (ref>=0? pl.sh[ref] : PANEL_H);      // sol/mur du fond = pleine hauteur
  int sy = (int)lroundf(pl.sldY), sh = pl.sldH;
  int nt = max(sy, belowY);
  int nb = min(sy+sh, belowY+belowH);
  int nh = nb - nt;
  int x  = colX(pl.side, atMax ? REACH-1 : col);
  // rognures qui tombent (partie non alignee = surface perdue)
  if(nh>0){ if(sy < nt) addFall(pl.hueBase, x, sy, nt-sy);
            if(sy+sh > nb) addFall(pl.hueBase, x, nb, (sy+sh)-nb); }
  // DEFAITE n1 : plateforme erodee trop vite (mauvais empilage) -> ECROULEMENT.
  if(nh < MIN_WIDTH){
    addFall(pl.hueBase, x, sy, sh);
    pl.over=true; pl.sliderOn=false; endGame(pl.side==1?2:1); return;
  }
  if(!atMax){                                        // pose valide -> la tour avance
    pl.hueShift = (pl.hueShift + 17) % 60;
    pl.sy[col]=nt; pl.sh[col]=nh; pl.shue[col]=pl.hueBase + pl.hueShift - 30; pl.shits[col]=0;
    pl.count++;
  } else {                                           // au max : on rafraichit le sommet
    pl.sy[REACH-1]=nt; pl.sh[REACH-1]=nh;
  }
  // BONUS D'ALIGNEMENT : pose parfaite -> combo (particules) + flash + gerbe blanche
  bool perfect = (sh - nh) <= 0;
  if(perfect){
    pl.perfectStreak++; pl.flashUntil = frame + 8;
    int bx = frontX(pl.side, atMax ? REACH-1 : pl.count-1);
    for(int i=0;i<6;i++) addSpark(bx, nt + nh*(random(0,100)/100.0f), pl.side==1?1:-1, true);
  } else pl.perfectStreak = 0;
  fireVolley(pl, sh, nh);                            // salve proportionnelle a la precision
  spawnSlider(pl);
}

// ─── Erosion de la pointe adverse ────────────────────────────────────────────
static void erode(Player &foe, Shot* p){
  int t = foe.count>0 ? foe.count-1 : 0; if(t>=REACH) t=REACH-1;
  foe.hp-=2;                                   // POINTS DE VIE perdus par impact (particules + destructrices)
  if(foe.count>0) foe.shits[t]++;              // la barre touchee chauffe (rougit)
  addSpark(p->x, p->y, -(p->vx>0?1:-1), false);
  if(foe.hp<=0 && !foe.over){                  // seule condition de defaite : PV a 0
    foe.hp=0; foe.over=true; addSpark(p->x,p->y,-(p->vx>0?1:-1),true);
    endGame(foe.side==1?2:1);
  }
}

// ─── Mise a jour ─────────────────────────────────────────────────────────────
static void updatePlayerSlider(Player &pl){
  if(!pl.sliderOn) return;
  pl.sldY += pl.sldDir * pl.sldSpeed;
  if(pl.sldY <= 0){ pl.sldY=0; pl.sldDir=1; }
  if(pl.sldY + pl.sldH >= PANEL_H){ pl.sldY = PANEL_H - pl.sldH; pl.sldDir=-1; }
}
static void update(){
  if((frame - gameStart) >= TIMER_FRAMES){ resolveTimeout(); return; }  // fin au chrono
  updatePlayerSlider(P1); updatePlayerSlider(P2);
  // particules
  for(int i=0;i<MAX_SHOTS;i++){ Shot* p=&shots[i]; if(!p->alive) continue;
    if(p->delay>0){ p->delay--; continue; }
    p->x += p->vx; p->y += p->vy;
    Player &foe = (p->owner==1)?P2:P1;
    int foeCol = foe.count>0 ? foe.count-1 : 0;
    int tipX = frontX(foe.side, foeCol);
    bool reached = (p->owner==1) ? (p->x >= tipX) : (p->x <= tipX);
    if(reached){ erode(foe,p); p->alive=false; continue; }
    if(p->y<0 || p->y>PANEL_H || p->x<-3 || p->x>PANEL_W+3) p->alive=false;
  }
  // eclats
  for(int i=0;i<MAX_SPARKS;i++){ Spark* s=&sparks[i]; if(!s->alive) continue;
    s->x+=s->vx; s->y+=s->vy; s->vy+=0.05f; if(--s->life<=0) s->alive=false; }
  // chutes
  for(int i=0;i<MAX_FALLS;i++){ Fall* f=&falls[i]; if(!f->alive) continue;
    f->y+=f->vy; f->vy+=0.35f; if(f->y > PANEL_H+6) f->alive=false; }
}

// ─── Rendu ───────────────────────────────────────────────────────────────────
static void drawColBar(int side,int x,int y,int h,uint8_t hue,float dmg){
  uint16_t fill=heatColor(hue,220,235,dmg), lit=heatColor(hue,110,255,dmg), sh=heatColor(hue,235,120,dmg);
  for(int j=0;j<h;j++){
    int yy=y+j; if(yy<0||yy>=PANEL_H) continue;
    for(int i=0;i<COL_W;i++){
      int xx=x+i; if(xx<0||xx>=PANEL_W) continue;
      bool front = side==1 ? (i==COL_W-1) : (i==0);
      bool back  = side==1 ? (i==0)       : (i==COL_W-1);
      matrix->drawPixel(xx,yy, front?lit:(back?sh:fill));
    }
  }
}
// Temoin radio : pixel(0,0) VERT = trames recues < 1 s (lien manette OK), ROUGE
// sinon ; puis 8 pixels = bits du bitmap 'buttons' (jaune = enfonce). Appuyer
// NEXT allume le bit0, PREV le bit1, etc. Permet de voir OU casse la chaine.
static void drawRadioDebug(){
#if RADIO_DEBUG
  bool alive = (remoteAtMs != 0 && (millis() - remoteAtMs) < 1000);
  matrix->drawPixel(0,0, alive ? matrix->color565(0,255,0) : matrix->color565(255,0,0));
  uint8_t b = remoteButtons;
  for(int i=0;i<8;i++)
    matrix->drawPixel(2+i,0, ((b>>i)&1) ? matrix->color565(255,220,0) : matrix->color565(22,22,22));
#endif
}

static void drawScene(){
  matrix->clearScreen();
  // separateurs des 3 dalles + ligne mediane (tres discrets)
  for(int i=1;i<PANEL_CHAIN;i++) matrix->drawFastVLine(i*PANEL_RES_X, 0, PANEL_H, COL_SEP);
  drawDecor();                                       // pluie ambre/rouge + feuilles
  // CHRONO : jauge verticale centrale qui descend (tension de l'attente)
  { uint32_t el = frame - gameStart;
    uint32_t left = (el < TIMER_FRAMES) ? (TIMER_FRAMES - el) : 0;
    int hgt = (int)((uint64_t)left * PANEL_H / TIMER_FRAMES);
    bool low = left < TIMER_FRAMES/5;
    uint16_t tc = low ? matrix->color565(255,60,40) : matrix->color565(200,150,40);
    int cx = PANEL_W/2;
    for(int y=PANEL_H-1; y>PANEL_H-1-hgt && y>=0; y--) matrix->drawPixel(cx, y, tc);
  }
  // tours (chaque barre rougit selon les impacts recus)
  for(int s=0;s<2;s++){ Player &pl = s==0?P1:P2;
    for(int c=0;c<pl.count;c++)
      drawColBar(pl.side, colX(pl.side,c), pl.sy[c], pl.sh[c], pl.shue[c], (float)pl.shits[c]/HITS_RED);
    if(frame < pl.flashUntil && pl.count>0){        // FLASH bonus sur la barre qui vient d'etre posee
      int tc=pl.count-1;
      for(int j=0;j<pl.sh[tc];j++) for(int i=0;i<COL_W;i++){
        int xx=colX(pl.side,tc)+i, yy=pl.sy[tc]+j;
        if(xx>=0&&xx<PANEL_W&&yy>=0&&yy<PANEL_H) matrix->drawPixel(xx,yy,COL_CORE); }
    }
    if(pl.sliderOn){ int c=pl.count;
      drawColBar(pl.side, colX(pl.side,c), (int)lroundf(pl.sldY), pl.sldH, pl.hueBase, 0.0f);
      // liseré clignotant sur le bord avant du slider actif
      if((frame>>2)&1){ int ex = colX(pl.side,c) + (pl.side==1?COL_W-1:0);
        for(int j=0;j<pl.sldH;j++){ int yy=(int)lroundf(pl.sldY)+j;
          if(yy>=0&&yy<PANEL_H) matrix->drawPixel(ex,yy,COL_CORE); } }
    }
  }
  // chutes
  for(int i=0;i<MAX_FALLS;i++){ Fall* f=&falls[i]; if(!f->alive) continue;
    uint16_t c=hsv565(f->hue,180,150);
    for(int j=0;j<f->h;j++) for(int k=0;k<COL_W;k++){
      int xx=(int)f->x+k, yy=(int)f->y+j;
      if(xx>=0&&xx<PANEL_W&&yy>=0&&yy<PANEL_H) matrix->drawPixel(xx,yy,c); }
  }
  // particules
  for(int i=0;i<MAX_SHOTS;i++){ Shot* p=&shots[i]; if(!p->alive||p->delay>0) continue;
    int x=(int)p->x, y=(int)p->y;
    if(x>=0&&x<PANEL_W&&y>=0&&y<PANEL_H) matrix->drawPixel(x,y,COL_SHOT);
  }
  // eclats
  for(int i=0;i<MAX_SPARKS;i++){ Spark* s=&sparks[i]; if(!s->alive) continue;
    int x=(int)s->x, y=(int)s->y;
    if(x>=0&&x<PANEL_W&&y>=0&&y<PANEL_H) matrix->drawPixel(x,y, s->big?COL_CORE:COL_ERODE);
  }
  // POINTS DE VIE (rangee du haut) : J1 depuis la gauche, J2 depuis la droite,
  // se vident vers le centre. La partie perdue vire au rouge sombre.
  {
    int half=PANEL_W/2;
    int w1=(int)lroundf((float)P1.hp/START_HP*(half-1)); if(w1<0)w1=0;
    int w2=(int)lroundf((float)P2.hp/START_HP*(half-1)); if(w2<0)w2=0;
    uint16_t empty=matrix->color565(40,8,8);
    for(int x=0;x<half;x++){
      matrix->drawPixel(x,0,           x<w1 ? hsv565(HUE1,220,255) : empty);
      matrix->drawPixel(PANEL_W-1-x,0, x<w2 ? hsv565(HUE2,220,255) : empty);
    }
  }
  drawRadioDebug();
  /* flip centralise en fin de loop() */
}

// ─── Ecrans attract / over (decor + 1 ou 2 lignes de texte) ──────────────────
static void drawBanner(const char* l1, uint16_t col, const char* l2){
  matrix->clearScreen();
  drawDecor();                                       // meme decor en attente
  matrix->setTextSize(1); matrix->setTextColor(col);
  matrix->setCursor((PANEL_W-(int)strlen(l1)*6)/2, PANEL_H/2-8);
  matrix->print(l1);
  if(l2 && l2[0]){
    matrix->setTextColor(matrix->color565(140,140,160));
    matrix->setCursor((PANEL_W-(int)strlen(l2)*6)/2, PANEL_H/2+3);
    matrix->print(l2);
  }
  drawRadioDebug();
  /* flip centralise en fin de loop() */
}

// ═════════════════════════════════════════════════════════════════════════════
//  MENU MULTI-JEUX + entrees partagees
//  Les 4 boutons JOUEURS de la manette (bits de l'InputPacket) :
//      bit0 = J1-A   bit1 = J1-B   bit2 = J2-A   bit3 = J2-B
//      bit4 = SELECTEUR (bouton du milieu, change de jeu en attente)
//  REGLE DE MAPPAGE (valable pour TOUS les jeux) :
//    - un jeu a UN bouton par joueur    -> J1-A et J2-A ;
//    - un jeu a DEUX boutons par joueur -> J1-A/J1-B et J2-A/J2-B.
//  Chaque joueur reste donc toujours sur SON cote du pad.
// ═════════════════════════════════════════════════════════════════════════════
// Index dans bLevel[]/bEdge[] = numero de bit joueur. A utiliser PARTOUT.
#define B_J1A 0
#define B_J1B 1
#define B_J2A 2
#define B_J2B 3
bool bLevel[4] = {false,false,false,false};   // etat courant (maintenu)
bool bEdge [4] = {false,false,false,false};   // front montant (cette frame)
// Un bouton joueur, n'importe lequel (valider / sortir de veille).
static inline bool anyPlayerEdge(){ return bEdge[0]||bEdge[1]||bEdge[2]||bEdge[3]; }
bool selLevel=false, selEdge=false, selPrev=false;  // bit4 SELECTEUR (changer de jeu)

// Jeux DU MENU : numerotes 0..NGAMES-1, dans l'ordre de defilement du SELECTEUR.
// Les valeurs >= 90 sont les jeux RETIRES du menu : leur code reste compile et
// fonctionnel, ils ne sont simplement plus atteignables par le cycle.
enum Game { G_DUEL=0, G_PONG=1, G_TRON=2,
            G_CIRCUIT=3, G_PLATFORM=4, G_INVADERS=5,
            G_LETTRES=97,                            // LETTRES retire du menu (code conserve)
            G_OISEAU=98,                             // OISEAU  retire du menu (code conserve)
            G_PUISS=99 };                            // PUISSANCE 4 retiree du menu (code conserve)
static const int NGAMES = 6;
int game = G_DUEL;

// Veille decorative : apres IDLE_FRAMES sans appui, les effets reprennent et un
// message d'invitation clignote en filigrane (teinte chaude, pas blanc-sur-noir).
static const uint32_t IDLE_FRAMES = 1000;   // ~20 s a ~50 img/s
uint32_t lastInput = 0;
bool idle = false, idlePrev = false;

// ─── PONG (2 raquettes, 4 boutons) ───────────────────────────────────────────
enum PMode { P_ATTRACT, P_PLAY, P_OVER };
PMode pmode = P_ATTRACT;
static const int   PAD_H=12, PAD_W=3, PAD_X=2, PONG_WIN=3;   // partie en 3 points
static const float PAD_SPD=1.5f, BALL_SPD=1.3f, BALL_MAX=3.1f, BALL_ACC=1.06f;
float pAy, pBy, pbx, pby, pvx, pvy;
int   pscore1, pscore2, pserveTo, pserveCd, pwinner;

static void pongServe(){
  pbx=PANEL_W/2.0f; pby=PANEL_H/2.0f;
  float a=(random(-30,31))/100.0f; int dir=(pserveTo==1)?-1:1;
  pvx=dir*BALL_SPD; pvy=BALL_SPD*tanf(a); pserveCd=50;
}
static void pongNew(){
  pAy=PANEL_H/2.0f-PAD_H/2; pBy=pAy; pscore1=pscore2=0; pwinner=0;
  pserveTo=(random(2)?1:2); pongServe(); pmode=P_PLAY;
}
static void pongBounce(int side){
  float py=(side==1)?pAy:pBy;
  float rel=((pby-py)/PAD_H)-0.5f;
  float sp=fminf(BALL_MAX, hypotf(pvx,pvy)*BALL_ACC);
  float ang=rel*1.1f; int dir=(side==1)?1:-1;
  pvx=dir*sp*cosf(ang); pvy=sp*sinf(ang);
  pbx=(side==1)?(PAD_X+PAD_W+1):(PANEL_W-PAD_X-PAD_W-1);
}
static void pongPoint(int scorer){
  if(pscore1>=PONG_WIN){ pwinner=1; pmode=P_OVER; startVictory(1); return; }
  if(pscore2>=PONG_WIN){ pwinner=2; pmode=P_OVER; startVictory(2); return; }
  pserveTo=(scorer==1)?2:1; pongServe();
}
static void pongUpdate(){
  float d1=(bLevel[B_J1A]?-1:0)+(bLevel[B_J1B]?1:0);   // J1 : J1-A monte / J1-B descend
  float d2=(bLevel[B_J2A]?-1:0)+(bLevel[B_J2B]?1:0);   // J2 : J2-A monte / J2-B descend
  pAy=fmaxf(0,fminf(PANEL_H-PAD_H, pAy+d1*PAD_SPD));
  pBy=fmaxf(0,fminf(PANEL_H-PAD_H, pBy+d2*PAD_SPD));
  if(pserveCd>0){ pserveCd--; return; }
  pbx+=pvx; pby+=pvy;
  if(pby<=0){ pby=0; pvy=fabsf(pvy); }
  if(pby>=PANEL_H-1){ pby=PANEL_H-1; pvy=-fabsf(pvy); }
  if(pvx<0 && pbx<=PAD_X+PAD_W && pbx>PAD_X-2 && pby>=pAy-1 && pby<=pAy+PAD_H) pongBounce(1);
  float p2x=PANEL_W-PAD_X-PAD_W;
  if(pvx>0 && pbx>=p2x && pbx<p2x+PAD_W+2 && pby>=pBy-1 && pby<=pBy+PAD_H) pongBounce(2);
  if(pbx<-1){ pscore2++; pongPoint(2); }
  if(pbx>PANEL_W+1){ pscore1++; pongPoint(1); }
}
static void pongDraw(){
  matrix->clearScreen(); vjOscillo(150, 0.24f);          // filigrane oscillo (egaye le fond)
  for(int y=1;y<PANEL_H;y+=4){ matrix->drawPixel(PANEL_W/2,y,COL_SEP); matrix->drawPixel(PANEL_W/2,y+1,COL_SEP); }
  uint16_t c1=hsv565(HUE1,220,235), c2=hsv565(HUE2,220,235);
  for(int j=0;j<PAD_H;j++) for(int i=0;i<PAD_W;i++){
    matrix->drawPixel(PAD_X+i,(int)pAy+j,c1);
    matrix->drawPixel(PANEL_W-PAD_X-PAD_W+i,(int)pBy+j,c2); }
  for(int dy=0;dy<2;dy++) for(int dx=0;dx<2;dx++){        // balle 2x2 (4 px)
    int x=(int)pbx+dx, y=(int)pby+dy;
    if(x>=0&&x<PANEL_W&&y>=0&&y<PANEL_H) matrix->drawPixel(x,y,COL_SHOT); }
  char b[4];
  matrix->setTextSize(1); matrix->setTextColor(c1);
  snprintf(b,sizeof(b),"%d",pscore1); matrix->setCursor(PANEL_W/2-16,1); matrix->print(b);
  matrix->setTextColor(c2);
  snprintf(b,sizeof(b),"%d",pscore2); matrix->setCursor(PANEL_W/2+11,1); matrix->print(b);
  drawRadioDebug(); /* flip centralise en fin de loop() */
}

// ═════════════════════════════════════════════════════════════════════════════
//  TRON — deux motos-lumiere. J1 : J1-A tourne, J1-B tourne dans l'autre sens.
//         J2 : J2-A tourne, J2-B dans l'autre sens (le sens de A est oppose entre
//         les deux joueurs -> gameplay symetrique). Les BORDS NE TUENT PAS :
//         l'ecran est torique, on ressort de l'autre cote. Seule une trainee
//         (la sienne ou celle de l'autre) est fatale.
// ═════════════════════════════════════════════════════════════════════════════
enum TMode { T_ATTRACT, T_PLAY, T_ROUND, T_OVER }; TMode tmode=T_ATTRACT;
static const int TRON_STEP=2;                         // avance tous les 2 frames
static const int TRON_TOWIN=2;                        // match en 3 manches -> 2 gagnantes
uint8_t tocc[PANEL_W*PANEL_H];                        // 0=vide 1=J1 2=J2
int t1x,t1y,t1d, t2x,t2y,t2d, tronWinner; uint32_t tronCd;
int tWin1=0, tWin2=0;                                 // manches gagnees
uint32_t tRoundUntil=0;                               // fin de l'entre-manches
static const int TDX[4]={1,0,-1,0}, TDY[4]={0,1,0,-1}; // 0=droite 1=bas 2=gauche 3=haut
// Particules de sillage (gerbe coloree derriere chaque tete) -> plus d'effet.
struct TPart { float x,y,vx,vy; int life; uint8_t side; bool alive; };
#define TP_MAX 90
TPart tparts[TP_MAX];
static void tSpawn(int x,int y,uint8_t side){
  for(int k=0;k<3;k++) for(int i=0;i<TP_MAX;i++) if(!tparts[i].alive){
    tparts[i] = { x+0.5f, y+0.5f, (random(-100,101)/220.0f), (random(-100,101)/220.0f),
                  8+(int)random(0,8), side, true };
    break;
  }
}
// (Re)pose le terrain pour UNE manche ; le score du match est conserve.
static void tronRound(){
  memset(tocc,0,sizeof(tocc));
  for(int i=0;i<TP_MAX;i++) tparts[i].alive=false;
  t1x=8; t1y=PANEL_H/2; t1d=0; t2x=PANEL_W-9; t2y=PANEL_H/2; t2d=2;
  tocc[t1y*PANEL_W+t1x]=1; tocc[t2y*PANEL_W+t2x]=2;
  tronWinner=0; tronCd=TRON_STEP; tmode=T_PLAY;
}
static void tronNew(){ tWin1=tWin2=0; tronRound(); }
// Fin d'une manche : on marque, puis soit le match est plie, soit on enchaine
// apres une courte pause (T_ROUND) qui affiche le score.
static void tronEndRound(int w){
  tronWinner=w;
  if(w==1) tWin1++; else if(w==2) tWin2++;
  if(tWin1>=TRON_TOWIN || tWin2>=TRON_TOWIN){
    tmode=T_OVER; startVictory(tWin1>=TRON_TOWIN?1:2);
  } else { tmode=T_ROUND; tRoundUntil=frame+90; }     // ~1,8 s entre deux manches
}
static void tronInput(){
  if(bEdge[B_J1A]) t1d=(t1d+1)&3;   // J1-A : sens horaire (bouton principal de J1)
  if(bEdge[B_J1B]) t1d=(t1d+3)&3;   // J1-B : sens anti-horaire
  if(bEdge[B_J2A]) t2d=(t2d+3)&3;   // J2-A : sens ANTI-horaire (oppose) -> symetrie
  if(bEdge[B_J2B]) t2d=(t2d+1)&3;   // J2-B : sens horaire
}
// Ecran TORIQUE : sortir par un bord fait rentrer par le bord oppose.
static inline int tWrapX(int x){ x%=PANEL_W; return x<0? x+PANEL_W : x; }
static inline int tWrapY(int y){ y%=PANEL_H; return y<0? y+PANEL_H : y; }
static bool tronHit(int x,int y){ return tocc[y*PANEL_W+x]!=0; }   // x,y deja enroules
static void tronUpdate(){
  // particules : maj a chaque frame (fluide), puis avance des tetes tous les TRON_STEP
  for(int i=0;i<TP_MAX;i++){ TPart&p=tparts[i]; if(!p.alive) continue;
    p.x+=p.vx; p.y+=p.vy; p.vx*=0.92f; p.vy*=0.92f; if(--p.life<=0) p.alive=false; }
  if(--tronCd>0) return; tronCd=TRON_STEP;
  int a=tWrapX(t1x+TDX[t1d]), b=tWrapY(t1y+TDY[t1d]);      // enroulement aux bords
  int c=tWrapX(t2x+TDX[t2d]), d=tWrapY(t2y+TDY[t2d]);
  bool c1=tronHit(a,b), c2=tronHit(c,d); if(a==c&&b==d){ c1=c2=true; }
  if(c1&&c2){ tronEndRound(0); return; }              // double crash : manche nulle
  if(c1){ tronEndRound(2); return; }
  if(c2){ tronEndRound(1); return; }
  t1x=a;t1y=b; tocc[b*PANEL_W+a]=1; t2x=c;t2y=d; tocc[d*PANEL_W+c]=2;
  tSpawn(t1x,t1y,1); tSpawn(t2x,t2y,2);        // gerbe derriere chaque tete
}
static void tronDraw(){
  matrix->clearScreen();
  vjTunnel(150, 0.16f);                                 // filigrane tunnel neon (esprit du jeu)
  float pulse = 0.62f + 0.38f*sinf(frame*0.16f);        // PULSATION des traits
  uint16_t c1=hsv565(HUE1,220,(uint8_t)(235*pulse)), c2=hsv565(HUE2,220,(uint8_t)(235*pulse));
  uint16_t g1=hsv565(HUE1,220,(uint8_t)(70*pulse)),  g2=hsv565(HUE2,220,(uint8_t)(70*pulse));   // bloom neon
  // TRAITS style neon : coeur vif + halo faible sur les cases vides adjacentes.
  for(int y=0;y<PANEL_H;y++) for(int x=0;x<PANEL_W;x++){ uint8_t o=tocc[y*PANEL_W+x];
    if(!o) continue; uint16_t core=(o==1)?c1:c2, halo=(o==1)?g1:g2;
    if(x>0          && !tocc[y*PANEL_W+x-1]) matrix->drawPixel(x-1,y,halo);
    if(x<PANEL_W-1  && !tocc[y*PANEL_W+x+1]) matrix->drawPixel(x+1,y,halo);
    if(y>0          && !tocc[(y-1)*PANEL_W+x]) matrix->drawPixel(x,y-1,halo);
    if(y<PANEL_H-1  && !tocc[(y+1)*PANEL_W+x]) matrix->drawPixel(x,y+1,halo);
    matrix->drawPixel(x,y,core);
  }
  // particules de sillage (teinte par joueur, luminosite selon la vie)
  for(int i=0;i<TP_MAX;i++){ TPart&p=tparts[i]; if(!p.alive) continue;
    int x=(int)p.x, y=(int)p.y; if(x<0||x>=PANEL_W||y<0||y>=PANEL_H) continue;
    uint8_t v=(uint8_t)(p.life*14); if(v>200)v=200;
    matrix->drawPixel(x,y, p.side==1?hsv565(HUE1,180,v):hsv565(HUE2,180,v)); }
  // tetes : halo colore + coeur blanc (rendu neon)
  for(int hd=0;hd<2;hd++){ int hx=hd?t2x:t1x, hy=hd?t2y:t1y; uint8_t hue=hd?HUE2:HUE1;
    for(int dy=-1;dy<=1;dy++)for(int dx=-1;dx<=1;dx++){ if(!dx&&!dy)continue;
      int x=hx+dx,y=hy+dy; if(x>=0&&x<PANEL_W&&y>=0&&y<PANEL_H) matrix->drawPixel(x,y,hsv565(hue,180,120)); } }
  matrix->drawPixel(t1x,t1y,COL_CORE); matrix->drawPixel(t2x,t2y,COL_CORE);
  // Score du match (manches gagnees) : J1 a gauche, J2 a droite.
  char tb[4]; matrix->setTextSize(1);
  matrix->setTextColor(hsv565(HUE1,220,255)); snprintf(tb,sizeof(tb),"%d",tWin1);
  matrix->setCursor(2,1); matrix->print(tb);
  matrix->setTextColor(hsv565(HUE2,220,255)); snprintf(tb,sizeof(tb),"%d",tWin2);
  matrix->setCursor(PANEL_W-8,1); matrix->print(tb);
  drawRadioDebug(); /* flip centralise en fin de loop() */
}

// ═════════════════════════════════════════════════════════════════════════════
//  PUISSANCE 4 — tour par tour, chacun sur SON cote du pad : le joueur dont
//  c'est le tour deplace le curseur avec son bouton A et lache le jeton avec son
//  bouton B. J1 : J1-A/J1-B — J2 : J2-A/J2-B. Aligner 4.
//  Theme a part (violet/magenta) : orbes de fond, jetons pulsants, gerbe a la pose.
// ═════════════════════════════════════════════════════════════════════════════
// Entre deux manches : le tableau reste fige, on annonce qui vient de marquer.
static void tronRoundBanner(){
  matrix->fillRect(0,PANEL_H/2-11,PANEL_W,22, matrix->color565(0,0,0));
  matrix->setTextSize(1);
  const char* t = tronWinner==1? "MANCHE POUR J1"
                : tronWinner==2? "MANCHE POUR J2" : "MANCHE NULLE";
  uint16_t c = tronWinner==1? hsv565(HUE1,220,255)
             : tronWinner==2? hsv565(HUE2,220,255) : matrix->color565(160,160,170);
  matrix->setTextColor(c);
  matrix->setCursor((PANEL_W-(int)strlen(t)*6)/2, PANEL_H/2-9); matrix->print(t);
  char b[16]; snprintf(b,sizeof(b),"%d - %d   SUR 3", tWin1, tWin2);
  matrix->setTextColor(matrix->color565(150,150,165));
  matrix->setCursor((PANEL_W-(int)strlen(b)*6)/2, PANEL_H/2+2); matrix->print(b);
}

enum CMode { C_ATTRACT, C_PLAY, C_OVER }; CMode cmode=C_ATTRACT;
static const int P4_COLS=7, P4_ROWS=6, P4_CELL=8;
uint8_t p4[P4_COLS*P4_ROWS]; int p4cur,p4turn,p4winner;
static const int P4_ORBS=14;
struct P4Orb{ float x,y0,spd; uint8_t hue; }; P4Orb p4orbs[P4_ORBS];
struct P4Part{ float x,y,vx,vy; int life; uint8_t side; bool alive; };
#define P4P_MAX 60
P4Part p4parts[P4P_MAX];
static int p4ox(){ return (PANEL_W-P4_COLS*P4_CELL)/2; }
static int p4oy(){ return (PANEL_H-P4_ROWS*P4_CELL)/2 + 2; }
static void puissNew(){
  memset(p4,0,sizeof(p4)); p4cur=P4_COLS/2; p4turn=1; p4winner=0; cmode=C_PLAY;
  for(int i=0;i<P4_ORBS;i++){ p4orbs[i].x=random(0,PANEL_W); p4orbs[i].y0=random(0,PANEL_H);
    p4orbs[i].spd=0.12f+0.20f*(random(0,1000)/1000.0f); p4orbs[i].hue=random(188,236); } // violet->magenta
  for(int i=0;i<P4P_MAX;i++) p4parts[i].alive=false;
}
static int p4Drop(int col){ for(int r=P4_ROWS-1;r>=0;r--) if(!p4[r*P4_COLS+col]) return r; return -1; }
static bool p4Win(int col,int row,int who){
  const int dd[4][2]={{1,0},{0,1},{1,1},{1,-1}};
  for(int k=0;k<4;k++){ int cnt=1;
    for(int s=-1;s<=1;s+=2){ int c=col+dd[k][0]*s, r=row+dd[k][1]*s;
      while(c>=0&&c<P4_COLS&&r>=0&&r<P4_ROWS && p4[r*P4_COLS+c]==who){ cnt++; c+=dd[k][0]*s; r+=dd[k][1]*s; } }
    if(cnt>=4) return true; }
  return false;
}
static void p4Spawn(float x,float y,uint8_t side){
  for(int k=0;k<10;k++) for(int i=0;i<P4P_MAX;i++) if(!p4parts[i].alive){
    p4parts[i]={ x, y, (random(-100,101)/120.0f), (random(-170,20)/120.0f),
                 12+(int)random(0,10), side, true }; break; }
}
static void puissUpdate(){
  for(int i=0;i<P4P_MAX;i++){ P4Part&p=p4parts[i]; if(!p.alive) continue;
    p.x+=p.vx; p.y+=p.vy; p.vy+=0.06f; p.vx*=0.96f; if(--p.life<=0) p.alive=false; }
}
static void puissInput(){                              // seul le joueur au trait agit
  bool bMove = (p4turn==1)? bEdge[B_J1A] : bEdge[B_J2A];
  bool bDrop = (p4turn==1)? bEdge[B_J1B] : bEdge[B_J2B];
  if(bMove) p4cur=(p4cur+1)%P4_COLS;                   // bouton A = deplacer
  if(bDrop){ int r=p4Drop(p4cur); if(r>=0){            // bouton B = lacher
    p4[r*P4_COLS+p4cur]=p4turn;
    int ox=p4ox(),oy=p4oy(); p4Spawn(ox+p4cur*P4_CELL+P4_CELL/2, oy+r*P4_CELL+P4_CELL/2, p4turn);
    if(p4Win(p4cur,r,p4turn)){ p4winner=p4turn; cmode=C_OVER; startVictory(p4turn); }
    else p4turn=(p4turn==1)?2:1; } }
}
static void puissDraw(){
  matrix->clearScreen();
  vjPointsHV(200, 0.5f);                                // fond = design de la demo (points violets H/V)
  int ox=p4ox(), oy=p4oy();
  float pulse=0.68f+0.32f*sinf(frame*0.11f);           // PULSATION des jetons
  for(int c=0;c<P4_COLS;c++) for(int r=0;r<P4_ROWS;r++){
    int x=ox+c*P4_CELL, y=oy+r*P4_CELL; uint8_t v=p4[r*P4_COLS+c];
    uint16_t col = v==1?hsv565(HUE1,220,(uint8_t)(235*pulse))
                 : v==2?hsv565(HUE2,220,(uint8_t)(235*pulse))
                 : matrix->color565(16,8,26);          // cellule vide teintee violet
    for(int dy=1;dy<P4_CELL-1;dy++) for(int dx=1;dx<P4_CELL-1;dx++) matrix->drawPixel(x+dx,y+dy,col);
  }
  uint16_t cc = p4turn==1?hsv565(HUE1,220,(uint8_t)(255*pulse)):hsv565(HUE2,220,(uint8_t)(255*pulse));
  int cx=ox+p4cur*P4_CELL+P4_CELL/2;
  matrix->drawPixel(cx,oy-2,cc); matrix->drawPixel(cx-1,oy-3,cc); matrix->drawPixel(cx+1,oy-3,cc);
  for(int i=0;i<P4P_MAX;i++){ P4Part&p=p4parts[i]; if(!p.alive) continue;
    int x=(int)p.x,y=(int)p.y; if(x<0||x>=PANEL_W||y<0||y>=PANEL_H) continue;
    uint8_t v=(uint8_t)(p.life*16); if(v>235)v=235;
    matrix->drawPixel(x,y,p.side==1?hsv565(HUE1,160,v):hsv565(HUE2,160,v)); }
  drawRadioDebug(); /* flip centralise en fin de loop() */
}


// ═════════════════════════════════════════════════════════════════════════════
//  CIRCUIT (effet FORME) — une particule file sur un circuit orthogonal ferme.
//  Chaque joueur a une PORTE de son cote ; appuyer PILE quand la particule la
//  franchit = +1. Appui hors fenetre = petit flash rouge. Premier a CIRC_WIN.
//  J1 : ses DEUX boutons (J1-A ou J1-B) pour la porte gauche.
//  J2 : ses DEUX boutons (J2-A ou J2-B) pour la porte droite.
// ═════════════════════════════════════════════════════════════════════════════
enum FMode { F_ATTRACT, F_PLAY, F_OVER }; FMode fmode=F_ATTRACT;
static const int CIRC_N=12, CIRC_WIN=5, CIRC_WINDOW=5;
int   circVX[CIRC_N], circVY[CIRC_N];
float circSeg[CIRC_N], circCum[CIRC_N], circLen=0;
float circS, circSpd, circGate1, circGate2;
int   fs1, fs2, fwinner; bool fCons1, fCons2; uint32_t fFlash1, fFlash2, fBad1, fBad2;
int   circVar=0;                                         // tracé courant (change entre 2 parties)
static void circBuild(int v){
  int M=8, W=PANEL_W, H=PANEL_H;
  // 4 tracés : position/largeur/profondeur des encoches haut & bas.
  static const float VA[4]={0.42f,0.28f,0.54f,0.40f};
  static const float VB[4]={0.58f,0.46f,0.72f,0.60f};
  static const int   YN[4]={24,   18,   28,   14};
  v&=3;
  int xa=(int)(W*VA[v]), xb=(int)(W*VB[v]), yn=YN[v], ys=H-YN[v];
  int P[CIRC_N][2]={ {M,M},{xa,M},{xa,yn},{xb,yn},{xb,M},{W-M,M},
                     {W-M,H-M},{xb,H-M},{xb,ys},{xa,ys},{xa,H-M},{M,H-M} };
  for(int i=0;i<CIRC_N;i++){ circVX[i]=P[i][0]; circVY[i]=P[i][1]; }
  circLen=0;
  for(int i=0;i<CIRC_N;i++){ int j=(i+1)%CIRC_N;
    float d=fabsf((float)(circVX[j]-circVX[i]))+fabsf((float)(circVY[j]-circVY[i]));
    circCum[i]=circLen; circSeg[i]=d; circLen+=d; }
  circGate1=circCum[11]+circSeg[11]*0.5f;               // milieu arete gauche
  circGate2=circCum[5] +circSeg[5]*0.5f;                // milieu arete droite
}
static void circPos(float s,int&x,int&y){
  s=fmodf(s,circLen); if(s<0)s+=circLen;
  for(int i=0;i<CIRC_N;i++){ if(s<=circCum[i]+circSeg[i]){
    float f= circSeg[i]>0 ? (s-circCum[i])/circSeg[i] : 0; int j=(i+1)%CIRC_N;
    x=(int)lroundf(circVX[i]+(circVX[j]-circVX[i])*f);
    y=(int)lroundf(circVY[i]+(circVY[j]-circVY[i])*f); return; } }
  x=circVX[0]; y=circVY[0];
}
static float circWrap(float a,float b){ float d=fabsf(a-b); if(d>circLen*0.5f)d=circLen-d; return d; }
static float circGateDist(float gs){ return circWrap(circS,gs); }
// La porte qu'on vient de franchir reapparait APRES celle de l'adversaire, dans
// le sens de marche de la bille (circS croissant) : l'autre joueur a donc
// forcement son passage avant le notre -> les tours s'alternent vraiment.
static float circGateAfter(float other){
  float gap = circLen*0.12f + (float)random(0,(int)(circLen*0.20f));
  float s   = fmodf(other + gap, circLen);
  if(circWrap(s,circS) < circLen*0.10f)            // pas collee a la bille
    s = fmodf(s + circLen*0.12f, circLen);
  return s;
}
// Nouvelle position de porte : aleatoire, loin de l'autre porte et de la particule.
static float circNewGatePos(float avoid){
  for(int t=0;t<24;t++){ float s=(float)random(0,(int)circLen);
    if(circWrap(s,avoid)>circLen*0.16f && circWrap(s,circS)>circLen*0.12f) return s; }
  return (float)random(0,(int)circLen);
}
static void circNew(){ circVar=(circVar+1)&3; circBuild(circVar);   // tracé different a chaque partie
  circS=0; circSpd=0.9f; fs1=fs2=0; fwinner=0;
  fCons1=fCons2=false; fFlash1=fFlash2=fBad1=fBad2=0; fmode=F_PLAY; }
static void circScore(int who){
  if(who==1){ fs1++; fFlash1=frame+10; circGate1=circGateAfter(circGate2); fCons1=false; }  // apres celle de l'autre
  else      { fs2++; fFlash2=frame+10; circGate2=circGateAfter(circGate1); fCons2=false; }
  circSpd=fminf(2.4f, circSpd+0.12f);
  if(fs1>=CIRC_WIN){fwinner=1;fmode=F_OVER;startVictory(1);}
  else if(fs2>=CIRC_WIN){fwinner=2;fmode=F_OVER;startVictory(2);} }
static void circInput(){
  bool h1=circGateDist(circGate1)<CIRC_WINDOW, h2=circGateDist(circGate2)<CIRC_WINDOW;
  bool p1=bEdge[B_J1A]||bEdge[B_J1B];                 // les 2 boutons marchent
  bool p2=bEdge[B_J2A]||bEdge[B_J2B];
  if(p1){ if(h1&&!fCons1){ fCons1=true; circScore(1);} else if(!h1){ fBad1=frame+8; } }
  if(p2){ if(h2&&!fCons2){ fCons2=true; circScore(2);} else if(!h2){ fBad2=frame+8; } }
}
static void circUpdate(){
  circS+=circSpd; if(circS>=circLen) circS-=circLen;
  if(circGateDist(circGate1)>CIRC_WINDOW*2) fCons1=false;   // reamorce a chaque passage
  if(circGateDist(circGate2)>CIRC_WINDOW*2) fCons2=false;
}
static void circDrawLoop(uint8_t val){
  uint16_t c=hsv565(40,60,val);
  for(int i=0;i<CIRC_N;i++){ int j=(i+1)%CIRC_N;
    int x0=circVX[i],y0=circVY[i],x1=circVX[j],y1=circVY[j];
    if(x0==x1){ int a=min(y0,y1),b=max(y0,y1); for(int y=a;y<=b;y++) matrix->drawPixel(x0,y,c); }
    else      { int a=min(x0,x1),b=max(x0,x1); for(int x=a;x<=b;x++) matrix->drawPixel(x,y0,c); } }
}
// Zone de declenchement : un TRONCON du circuit, LE LONG du trace (pas perpendiculaire).
static void circDrawGate(float gs,uint8_t hue,bool hot,bool bad){
  uint16_t c= bad?COL_ERODE : hsv565(hue,220,hot?255:160);
  for(float d=-CIRC_WINDOW; d<=CIRC_WINDOW; d+=0.5f){        // suit la piste
    int x,y; circPos(gs+d,x,y); matrix->drawPixel(x,y,c); }
  if(hot){ int x,y; circPos(gs,x,y); matrix->drawPixel(x,y,COL_CORE); }
}
static void circParticle(float s,float spd){
  for(int k=6;k>=0;k--){ int x,y; circPos(s-k*spd,x,y);
    matrix->drawPixel(x,y,hsv565(45,80,(uint8_t)(230*(1.0f-(float)k/7.0f)))); }
  int px,py; circPos(s,px,py); matrix->drawPixel(px,py,COL_CORE);
}
static void circDraw(){
  matrix->clearScreen();
  circDrawLoop(38);
  bool h1=circGateDist(circGate1)<CIRC_WINDOW, h2=circGateDist(circGate2)<CIRC_WINDOW;
  circDrawGate(circGate1,HUE1,h1,frame<fBad1);
  circDrawGate(circGate2,HUE2,h2,frame<fBad2);
  circParticle(circS,circSpd);
  char b[4]; matrix->setTextSize(1);
  matrix->setTextColor(frame<fFlash1?COL_CORE:hsv565(HUE1,220,255)); snprintf(b,4,"%d",fs1); matrix->setCursor(4,1); matrix->print(b);
  matrix->setTextColor(frame<fFlash2?COL_CORE:hsv565(HUE2,220,255)); snprintf(b,4,"%d",fs2); matrix->setCursor(PANEL_W-10,1); matrix->print(b);
  drawRadioDebug();
}

// ═════════════════════════════════════════════════════════════════════════════
//  LETTRES — une GRANDE lettre au centre change lentement (~1 s). En haut, une
//  LETTRE CIBLE. Quand la lettre centrale DEVIENT la cible (elle passe en blanc
//  + halo), le 1er a appuyer marque. Appui a tort = petit malus. Premier a LET_WIN.
// ═════════════════════════════════════════════════════════════════════════════
enum LMode { L_ATTRACT, L_PLAY, L_OVER }; LMode lmode=L_ATTRACT;
static const char LET_POOL[]="ABCDEFGHJKLMNPRSTUVWXYZ";  // sans I/O/Q ambigus
static const int LET_WIN=5, LET_STEP=48;                 // 48 frames ~1 s par lettre
char  letBig, letTarget; uint32_t letNext; bool letHot;
int   ls1, ls2, lwinner; uint32_t lFlash1, lFlash2, lBad1, lBad2;
static char letRand(){ return LET_POOL[random((int)strlen(LET_POOL))]; }
static void letNewTarget(){ letTarget=letRand(); }
static void letNextLetter(){                             // 1 fois sur 4 : la cible (pour qu'elle revienne)
  letBig = (random(4)==0) ? letTarget : letRand();
  letHot = (letBig==letTarget);
  uint32_t base=(frame<introUntil)?introUntil:frame; letNext=base+LET_STEP;
}
static void letNew(){ ls1=ls2=0; lwinner=0; lFlash1=lFlash2=lBad1=lBad2=0;
  letNewTarget(); letNextLetter(); lmode=L_PLAY; }
static void letScoreOK(int who){ if(who==1){ls1++;lFlash1=frame+12;} else {ls2++;lFlash2=frame+12;}
  letNewTarget(); letNextLetter();
  if(ls1>=LET_WIN){lwinner=1;lmode=L_OVER;startVictory(1);}
  else if(ls2>=LET_WIN){lwinner=2;lmode=L_OVER;startVictory(2);} }
static void letInput(){
  if(bEdge[B_J1A]){ if(letHot) letScoreOK(1); else lBad1=frame+8; }
  if(bEdge[B_J2A]){ if(letHot) letScoreOK(2); else lBad2=frame+8; }
}
static void letUpdate(){ if(frame>=letNext) letNextLetter(); }
// Grande lettre centrale (taille 3) : blanche + halo si == cible, sinon vert doux.
static void letBigGlyph(char c, bool hot){
  matrix->setTextSize(3);
  int gx=(PANEL_W-18)/2, gy=(PANEL_H-24)/2-1; char s[2]={c,0};
  if(hot){ matrix->setTextColor(hsv565(85,220,110)); matrix->setCursor(gx+1,gy+1); matrix->print(s); } // halo
  matrix->setTextColor(hot?COL_CORE:hsv565(70,180,150)); matrix->setCursor(gx,gy); matrix->print(s);
  matrix->setTextSize(1);
}
// ─── Effet CARACT (porte a l'identique de matrice_controle) : police 5x7 + grand
//     TABLEAU de texte FIXE survole par une camera erratique diagonale (torique).
static const uint8_t FONT5x7[59][7] PROGMEM = {
  {0,0,0,0,0,0,0},{0x04,0x04,0x04,0x04,0x04,0x00,0x04},{0,0,0,0,0,0,0},
  {0x0A,0x0A,0x1F,0x0A,0x1F,0x0A,0x0A},{0,0,0,0,0,0,0},{0,0,0,0,0,0,0},{0,0,0,0,0,0,0},
  {0,0,0,0,0,0,0},{0,0,0,0,0,0,0},{0,0,0,0,0,0,0},{0x00,0x04,0x15,0x0E,0x15,0x04,0x00},
  {0x00,0x04,0x04,0x1F,0x04,0x04,0x00},{0,0,0,0,0,0,0},{0x00,0x00,0x00,0x1F,0x00,0x00,0x00},
  {0x00,0x00,0x00,0x00,0x00,0x06,0x06},{0x01,0x02,0x02,0x04,0x08,0x08,0x10},
  {0x0E,0x11,0x13,0x15,0x19,0x11,0x0E},{0x04,0x0C,0x04,0x04,0x04,0x04,0x0E},
  {0x0E,0x11,0x01,0x02,0x04,0x08,0x1F},{0x1F,0x02,0x04,0x02,0x01,0x11,0x0E},
  {0x02,0x06,0x0A,0x12,0x1F,0x02,0x02},{0x1F,0x10,0x1E,0x01,0x01,0x11,0x0E},
  {0x06,0x08,0x10,0x1E,0x11,0x11,0x0E},{0x1F,0x01,0x02,0x04,0x08,0x08,0x08},
  {0x0E,0x11,0x11,0x0E,0x11,0x11,0x0E},{0x0E,0x11,0x11,0x0F,0x01,0x02,0x0C},
  {0,0,0,0,0,0,0},{0,0,0,0,0,0,0},{0x02,0x04,0x08,0x10,0x08,0x04,0x02},
  {0x00,0x00,0x1F,0x00,0x1F,0x00,0x00},{0x08,0x04,0x02,0x01,0x02,0x04,0x08},
  {0x0E,0x11,0x01,0x02,0x04,0x00,0x04},{0,0,0,0,0,0,0},
  {0x0E,0x11,0x11,0x1F,0x11,0x11,0x11},{0x1E,0x11,0x11,0x1E,0x11,0x11,0x1E},
  {0x0E,0x11,0x10,0x10,0x10,0x11,0x0E},{0x1E,0x11,0x11,0x11,0x11,0x11,0x1E},
  {0x1F,0x10,0x10,0x1E,0x10,0x10,0x1F},{0x1F,0x10,0x10,0x1E,0x10,0x10,0x10},
  {0x0E,0x11,0x10,0x17,0x11,0x11,0x0F},{0x11,0x11,0x11,0x1F,0x11,0x11,0x11},
  {0x0E,0x04,0x04,0x04,0x04,0x04,0x0E},{0x07,0x02,0x02,0x02,0x02,0x12,0x0C},
  {0x11,0x12,0x14,0x18,0x14,0x12,0x11},{0x10,0x10,0x10,0x10,0x10,0x10,0x1F},
  {0x11,0x1B,0x15,0x15,0x11,0x11,0x11},{0x11,0x11,0x19,0x15,0x13,0x11,0x11},
  {0x0E,0x11,0x11,0x11,0x11,0x11,0x0E},{0x1E,0x11,0x11,0x1E,0x10,0x10,0x10},
  {0x0E,0x11,0x11,0x11,0x15,0x12,0x0D},{0x1E,0x11,0x11,0x1E,0x14,0x12,0x11},
  {0x0F,0x10,0x10,0x0E,0x01,0x01,0x1E},{0x1F,0x04,0x04,0x04,0x04,0x04,0x04},
  {0x11,0x11,0x11,0x11,0x11,0x11,0x0E},{0x11,0x11,0x11,0x11,0x11,0x0A,0x04},
  {0x11,0x11,0x11,0x15,0x15,0x1B,0x11},{0x11,0x11,0x0A,0x04,0x0A,0x11,0x11},
  {0x11,0x11,0x0A,0x04,0x04,0x04,0x04},{0x1F,0x01,0x02,0x04,0x08,0x10,0x1F},
};
static void caractChar(int x,int y,char c,uint8_t v){
  if(c>='a'&&c<='z') c-=32;
  if(c<32||c>90) return;
  const uint8_t* g=FONT5x7[(uint8_t)c-32];
  for(int row=0;row<7;row++){ uint8_t bits=pgm_read_byte(&g[row]);
    for(int col=0;col<5;col++) if(bits&(0x10>>col)){ int px=x+col,py=y+row;
      if(px>=0&&px<PANEL_W&&py>=0&&py<PANEL_H) matrix->drawPixel(px,py,matrix->color565(v,v,v)); } }
}
static const char CARACT_TXT[] =
  "Le passe n'est pas, mais il peut se peindre,"
  "Et dans un vivant souvenir se voir ;"
  "L'avenir n'est pas, mais il peut se feindre"
  "Sous les traits brillants d'un credule espoir !";
#define CH_CW 6
#define CH_CH 8
#define CH_BOARD_COLS 16
float chEX=0, chEY=0, chVX=0.7f, chVY=0.6f; uint32_t chDirNext=0;
static float frand(float a,float b){ return a+(b-a)*(random(0,1001)/1000.0f); }
static float wrapf(float v,float m){ v=fmodf(v,m); if(v<0)v+=m; return v; }
// amp (0..1) : 1.0 = demo pleine ; ~0.35 = fond in-game discret.
static void renderCaract(float amp){
  uint32_t now=millis();
  if(now>=chDirNext){ int sx=random(2)?1:-1, sy=random(2)?1:-1;
    chVX=sx*frand(0.5f,1.0f); chVY=sy*frand(0.5f,1.0f); chDirNext=now+random(400,1100); }
  float camSp=0.9f;                                    // vitesse camera (pot fixe)
  chEX+=chVX*camSp; chEY+=chVY*camSp;
  int len=(int)strlen(CARACT_TXT), cols=CH_BOARD_COLS;
  int rows=(len+cols-1)/cols; if(rows<8)rows=8;
  int boardW=cols*CH_CW, boardH=rows*CH_CH;
  float camX=wrapf(chEX,(float)boardW), camY=wrapf(chEY,(float)boardH);
  for(int r=0;r<rows;r++) for(int c=0;c<cols;c++){
    int ti=r*cols+c; char ch=(ti<len)?CARACT_TXT[ti]:' '; if(ch==' ')continue;
    bool hot=(((c*3+r*5+(int)(frame/25))%19)==0);          // lettres en SURBRILLANCE (animees)
    uint8_t base=185+(uint8_t)(((c*7+r*13)%5)*12);
    // Contraste fort + fond sombre : lettres normales tres attenuees, surbrillance qui ressort.
    uint8_t v = hot ? (uint8_t)fminf(230.0f, base*amp + 120.0f) : (uint8_t)(base*amp*0.45f);
    int gx0=c*CH_CW, gy0=r*CH_CH;
    for(int wx=0;wx<2;wx++) for(int wy=0;wy<2;wy++){
      int sx=gx0-(int)camX+wx*boardW, sy=gy0-(int)camY+wy*boardH;
      if(sx>-CH_CW&&sx<PANEL_W&&sy>-CH_CH&&sy<PANEL_H) caractChar(sx,sy,ch,v); }
  }
}
static void letDraw(){
  matrix->clearScreen();
  renderCaract(0.20f);                                 // fond CARACT tres discret (20%)
  letBigGlyph(letBig, letHot);
  matrix->setTextColor(matrix->color565(150,150,60)); matrix->setCursor(PANEL_W/2-21,1); matrix->print("CIBLE");
  char t[2]={letTarget,0}; matrix->setTextColor(hsv565(70,120,220)); matrix->setCursor(PANEL_W/2+15,1); matrix->print(t);
  char b[4];
  matrix->setTextColor(frame<lFlash1?COL_CORE:hsv565(HUE1,220,255)); snprintf(b,4,"%d",ls1); matrix->setCursor(2,PANEL_H-9); matrix->print(b);
  matrix->setTextColor(frame<lFlash2?COL_CORE:hsv565(HUE2,220,255)); snprintf(b,4,"%d",ls2); matrix->setCursor(PANEL_W-9,PANEL_H-9); matrix->print(b);
  if(frame<lBad1) for(int y=0;y<PANEL_H;y+=3) matrix->drawPixel(1,y,COL_ERODE);
  if(frame<lBad2) for(int y=0;y<PANEL_H;y+=3) matrix->drawPixel(PANEL_W-2,y,COL_ERODE);
  drawRadioDebug();
}

// ═════════════════════════════════════════════════════════════════════════════
//  OISEAU — REACTION avec l'oiseau anime comme forme centrale (au lieu du carre).
//  ROUGE/bleu calme = attends ; l'oiseau vire au VERT vif = GO. 1er a appuyer
//  apres le GO marque ; appuyer AVANT = faux depart (l'autre marque). Premier a 3.
// ═════════════════════════════════════════════════════════════════════════════
enum OMode { O_ATTRACT, O_PLAY, O_OVER }; OMode omode=O_ATTRACT;
int os1,os2,owinner,ostate,oRoundWinner; uint32_t oTimer,oFlash; float birdFrame=0;
static const int OIS_WIN=3;

// ── GLITCH FURTIF (deux effets, timers INDEPENDANTS -> jamais au meme instant) :
//   (A) carres de couleur ajoutes par a-coups ;  (B) decalage de bandes en X.
//   Chaque effet = une rafale courte (~60-220 ms) qui ne s'affiche qu'un flash
//   sur deux (scintillement). Bandes tirees au debut de chaque rafale de shift.
uint32_t glSqNext=2500, glSqUntil=0;                 // carres  : 1re rafale ~2.5 s
uint32_t glShNext=6000, glShUntil=0;                 // shift X : 1re rafale ~6 s (decalee)
struct GBand{ int y0,h,dx; }; GBand glBands[3]; int glBandN=0;
static void glitchUpdate(){
  uint32_t now=millis();
  if(now>=glSqNext){ glSqUntil=now+70+random(180); glSqNext=now+5000+random(3000); }
  if(now>=glShNext){ glShUntil=now+140+random(200); glShNext=now+4500+random(3000);   // rafale + longue, + frequente
    glBandN=2+random(3); for(int i=0;i<glBandN;i++){
      glBands[i].y0=random(PANEL_H); glBands[i].h=2+random(6);
      glBands[i].dx=(random(2)?1:-1)*(5+random(7)); } }                                // decalage FRANC ±5..11
}
static int glShiftX(int sy,bool on){
  if(!on) return 0;
  for(int i=0;i<glBandN;i++) if(sy>=glBands[i].y0 && sy<glBands[i].y0+glBands[i].h) return glBands[i].dx;
  return 0;
}
static void glitchSquares(bool on){                  // (A) carres de couleur furtifs
  if(!on) return;
  int n=1+random(3);
  for(int i=0;i<n;i++){ int ss=2+random(3), sx=random(PANEL_W-ss), sy=random(PANEL_H-ss);
    uint16_t c=hsv565(random(256),255,255);
    for(int yy=sy;yy<sy+ss;yy++) for(int xx=sx;xx<sx+ss;xx++) matrix->drawPixel(xx,yy,c); }
}
// Declenche immediatement une rafale de decalage X (utilisee au "GO" de l'oiseau).
static void glitchShiftNow(){
  glShUntil=millis()+180; glBandN=2+random(3);
  for(int i=0;i<glBandN;i++){ glBands[i].y0=random(PANEL_H); glBands[i].h=2+random(6);
    glBands[i].dx=(random(2)?1:-1)*(5+random(7)); }
}
// Orientation de l'oiseau via BIRD_ROT : 0=0°, 1=90° horaire, 2=180°, 3=90° anti-horaire.
// Chaque demande "tourne de 90° horaire/anti" = +1 / -1 (mod 4) sur cette valeur.
#define BIRD_ROT 0
static void drawBird(int f, uint8_t hue, uint8_t sat, uint8_t val, bool shiftOn){
  if(f<0||f>=BIRD_FRAMES) f=0;
  const unsigned char* fr = BIRD_DATA + (uint32_t)f*BIRD_BYTES_PER_FRAME;
  int ox=(PANEL_W-64)/2;
  for(int y=0;y<64;y++) for(int x=0;x<64;x++){
    int i=y*64+x; uint8_t byte=pgm_read_byte(&fr[i>>3]);
    if(!(byte&(0x80>>(i&7)))) continue;
    int sx0,sy0;
    switch(BIRD_ROT){
      case 1: sx0=63-y; sy0=x;    break;    // 90° horaire
      case 2: sx0=63-x; sy0=63-y; break;    // 180°
      case 3: sx0=y;    sy0=63-x; break;    // 90° anti-horaire
      default:sx0=x;    sy0=y;    break;    // 0°
    }
    int sy=sy0, sx=ox+sx0+glShiftX(sy,shiftOn);
    if(sx>=0&&sx<PANEL_W&&sy>=0&&sy<PANEL_H) matrix->drawPixel(sx,sy,hsv565(hue,sat,val));
  }
}
static void oisRoundStart(){ ostate=0; uint32_t base=(frame<introUntil)?introUntil:frame; oTimer=base+50+random(0,140); oRoundWinner=0; }
static void oisNew(){ os1=os2=0; owinner=0; birdFrame=0; omode=O_PLAY; oisRoundStart(); }
static void oisInput(){
  bool p1=bEdge[B_J1A], p2=bEdge[B_J2A];
  if(ostate==0){ if(p1&&!p2){oRoundWinner=2;ostate=2;oFlash=frame+22;} else if(p2&&!p1){oRoundWinner=1;ostate=2;oFlash=frame+22;} }
  else if(ostate==1){ if(p1&&!p2){oRoundWinner=1;ostate=2;oFlash=frame+22;} else if(p2&&!p1){oRoundWinner=2;ostate=2;oFlash=frame+22;} }
}
static void oisUpdate(){
  birdFrame+=0.5f; if(birdFrame>=BIRD_FRAMES) birdFrame-=BIRD_FRAMES;
  if(ostate==0 && frame>=oTimer){ ostate=1; glitchShiftNow(); }  // GO : couleur + glitch X
  if(ostate==2 && frame>=oFlash){
    if(oRoundWinner==1)os1++; else if(oRoundWinner==2)os2++;
    if(os1>=OIS_WIN){owinner=1;omode=O_OVER;startVictory(1);}
    else if(os2>=OIS_WIN){owinner=2;omode=O_OVER;startVictory(2);}
    else oisRoundStart();
  }
}
static void oisDraw(){
  matrix->clearScreen();
  bool shOn=(millis()<glShUntil)&&(random(100)<80);              // glitch X (declenche au GO)
  uint8_t hue, sat=220, val=255;
  if(ostate==0){ hue=150; sat=150; val=110; }                    // attente : oiseau bleu, sombre
  else if(ostate==1){ hue=85; val=255; }                         // GO : oiseau vert vif (FOND INCHANGE)
  else hue = oRoundWinner==1?HUE1:HUE2;                          // gagnant colore
  drawBird((int)birdFrame, hue, sat, val, shOn);
  char b[4]; matrix->setTextSize(1);
  matrix->setTextColor(hsv565(HUE1,220,255)); snprintf(b,4,"%d",os1); matrix->setCursor(4,1); matrix->print(b);
  matrix->setTextColor(hsv565(HUE2,220,255)); snprintf(b,4,"%d",os2); matrix->setCursor(PANEL_W-10,1); matrix->print(b);
  drawRadioDebug();
}

// ═════════════════════════════════════════════════════════════════════════════
//  PLATEFORME — runner 1 bouton (modele OASIS Platformer), jouable a 1 ou 2.
//  Avatar a CAPE qui avance seul ; appui = saut. Items (+1, l'avatar EVOLUE).
//  SCORE PAR JOUEUR : chacun compte SES items (affiches a gauche / a droite) ;
//  a la chute, celui qui en a ramasse le plus gagne. plScore = total commun,
//  il ne sert qu'a declencher le passage au niveau 2.
//  J1-A = avatar 1 ; J2-A fait APPARAITRE puis saute l'avatar 2.
//  NIVEAU 2 : puits a WALL-JUMP — appui = saut vers le mur oppose, on grimpe.
// ═════════════════════════════════════════════════════════════════════════════
enum PLMode { PL_ATTRACT, PL_PLAY, PL_OVER }; PLMode plmode=PL_ATTRACT;
static const int   PL_GY=PANEL_H-7;              // y du haut du sol
static const int   PL_AVW=5, PL_AVH=6;
static const int   PL_AVX1=18, PL_AVX2=30;       // x ecran des 2 avatars
static const float PL_GRAV=0.40f, PL_JUMP=4.5f;   // saut ample des le depart
static const int   PL_SAFE=260;                  // phase d'apprentissage (rien ne tue)
static const int   PL_LVL_ITEMS=6;               // items pour passer au niveau 2
static const int   PL_XL=52, PL_XR=76;           // murs du puits (niveau 2)
static const int   PL_SHAFT_H=170;               // hauteur totale du puits (monte avec camera)
float plCamY=0;                                  // camera verticale (niveau 2)
static bool plGrab(int side,int wy){ if(wy<0)wy=0; return (((wy/14)+(side?2:0))%3)!=0; }  // zones AGRIPPABLES
struct PlAv { bool active, alive; float y,vy; bool grounded; int items; int side; };
PlAv plA, plB;
struct PlOb { float x; int w; int top; bool hole; bool plat; bool used; };  // mur / trou / plateforme flottante
#define PL_OBMAX 10
PlOb plOb[PL_OBMAX];
struct PlIt { float x; int y; bool on; };
#define PL_ITMAX 8
PlIt plIt[PL_ITMAX];
float plScroll, plSpd, plObAt, plItAt; int plScore, plWinner, plLevel;

static void plResetAv(PlAv&a,int id){ a.active=(id==1); a.alive=true; a.y=PL_GY-PL_AVH; a.vy=0; a.grounded=true; a.items=0; a.side=(id==1?0:1); }
static void plSpawnOb(){ for(int i=0;i<PL_OBMAX;i++) if(!plOb[i].used){
    plOb[i].used=true; plOb[i].x=PANEL_W+2; plOb[i].hole=false; plOb[i].plat=false;
    int rr=random(100);
    if(rr<35){ plOb[i].hole=true; plOb[i].w=8+random(6); plOb[i].top=PL_GY; }                 // trou
    else if(rr<62){ plOb[i].w=4+random(4); plOb[i].top=PL_GY-(6+random(9)); }                 // mur (mortel de face)
    else { plOb[i].plat=true; plOb[i].w=9+random(9); plOb[i].top=PL_GY-(12+random(22)); }      // plateforme flottante
    return; } }
static void plSpawnItem(){ for(int i=0;i<PL_ITMAX;i++) if(!plIt[i].on){
    plIt[i].on=true; plIt[i].x=PANEL_W+2; plIt[i].y=PL_GY-(8+random(16)); return; } }
static void plNew(){
  for(int i=0;i<PL_OBMAX;i++) plOb[i].used=false;
  for(int i=0;i<PL_ITMAX;i++) plIt[i].on=false;
  plResetAv(plA,1); plResetAv(plB,2);
  plScroll=0; plSpd=1.0f; plScore=0; plWinner=0; plLevel=1;
  plObAt=24; plItAt=34; plmode=PL_PLAY;
}
static void plJump(PlAv&a){ if(a.active&&a.alive&&a.grounded){ a.vy=-PL_JUMP; a.grounded=false; } }
static void plInput(){
  if(plLevel==2){                                   // wall-jump : possible SEULEMENT depuis une zone agrippable
    if(bEdge[B_J1A] && plA.active&&plA.alive && plGrab(plA.side,(int)plA.y)){ plA.side^=1; plA.vy=-PL_JUMP; }
    if(bEdge[B_J2A]){ if(!plB.active){ plB.active=true; plB.alive=true; plB.y=plA.y; plB.vy=0; plB.side=plA.side^1; }
                  else if(plB.alive && plGrab(plB.side,(int)plB.y)){ plB.side^=1; plB.vy=-PL_JUMP; } }
    return;
  }
  if(bEdge[B_J1A]) plJump(plA);
  if(bEdge[B_J2A]){ if(!plB.active){ plB.active=true; plB.alive=true; plB.y=PL_GY-PL_AVH; plB.vy=0; plB.grounded=true; }
                else plJump(plB); }
}
static float plSurface(float avx, PlAv&a, bool& hitWall, bool& overHole){
  float surf=PL_GY; hitWall=false; overHole=false;
  for(int i=0;i<PL_OBMAX;i++){ if(!plOb[i].used) continue;
    float ox=plOb[i].x; int ow=plOb[i].w;
    if(avx+PL_AVW>ox && avx<ox+ow){
      if(plOb[i].hole){ overHole=true; }
      else if(plOb[i].plat){ if(a.vy>=0 && a.y+PL_AVH<=plOb[i].top+3 && plOb[i].top<surf) surf=plOb[i].top; } // pose par le haut, pas mortel
      else { if(a.y+PL_AVH > plOb[i].top+1) hitWall=true; else if(plOb[i].top<surf) surf=plOb[i].top; }
    } }
  return surf;
}
static void plStepAv(PlAv&a, float avx){
  if(!a.active||!a.alive) return;
  bool hitWall, overHole; float surf=plSurface(avx,a,hitWall,overHole);
  bool safe=(plScroll<PL_SAFE);
  if(hitWall && !safe){ a.alive=false; return; }
  if(overHole && surf==PL_GY) surf=9999;            // trou sans mur -> pas de sol
  a.vy+=PL_GRAV; a.y+=a.vy;
  if(a.y+PL_AVH>=surf){ a.y=surf-PL_AVH; a.vy=0; a.grounded=true; } else a.grounded=false;
  if(a.y>PANEL_H+4){ if(safe){ a.y=PL_GY-PL_AVH; a.vy=0; a.grounded=true; } else a.alive=false; }
  for(int i=0;i<PL_ITMAX;i++) if(plIt[i].on)
    if(avx+PL_AVW>plIt[i].x && avx<plIt[i].x+3 && a.y+PL_AVH>plIt[i].y && a.y<plIt[i].y+3){
      plIt[i].on=false; a.items++; plScore++; }
}
static void plStep2(PlAv&a){                        // niveau 2 : puits vertical, agrippage
  if(!a.active||!a.alive) return;
  bool grab=plGrab(a.side,(int)a.y);
  a.vy+=PL_GRAV*0.6f;
  if(grab && a.vy>0.6f) a.vy=0.6f;                  // zone agrippable : glisse lentement (on peut re-sauter)
  a.y+=a.vy;                                        // sinon : chute libre (zone lisse)
  if(a.y>PL_SHAFT_H-PL_AVH){ a.y=PL_SHAFT_H-PL_AVH; a.vy=0; }   // bas du puits (pas mortel)
  if(a.y<0) a.y=0;
}
static void plUpdate(){
  if(plLevel==2){
    plStep2(plA); plStep2(plB);
    float lead=PL_SHAFT_H;                          // camera suit le meneur (le plus haut)
    if(plA.active&&plA.alive) lead=fminf(lead,plA.y);
    if(plB.active&&plB.alive) lead=fminf(lead,plB.y);
    plCamY=lead-38; if(plCamY<0)plCamY=0; if(plCamY>PL_SHAFT_H-PANEL_H)plCamY=PL_SHAFT_H-PANEL_H;
    bool a1=!(plA.active&&plA.alive)||plA.y<=2, a2=!(plB.active&&plB.alive)||plB.y<=2;
    if(a1&&a2){ plLevel=1; plSpd=1.5f; plObAt=plScroll+22; plItAt=plScroll+34;   // sommet atteint -> retour N1 (plus rapide)
      plA.y=plB.y=PL_GY-PL_AVH; plA.vy=plB.vy=0; plA.grounded=plB.grounded=true; }
    return;
  }
  plScroll+=plSpd; plSpd=fminf(2.2f, 1.0f+plScroll*0.0006f);
  for(int i=0;i<PL_OBMAX;i++) if(plOb[i].used){ plOb[i].x-=plSpd; if(plOb[i].x+plOb[i].w<0) plOb[i].used=false; }
  for(int i=0;i<PL_ITMAX;i++) if(plIt[i].on){ plIt[i].x-=plSpd; if(plIt[i].x+3<0) plIt[i].on=false; }
  if(plScroll>=plObAt){ plSpawnOb(); plObAt=plScroll+22+random(26); }
  if(plScroll>=plItAt){ plSpawnItem(); plItAt=plScroll+30+random(40); }
  plStepAv(plA,PL_AVX1); plStepAv(plB,PL_AVX2);
  if(plScore>=PL_LVL_ITEMS){ plLevel=2;             // -> niveau 2 (puits haut, bas du puits)
    plA.y=plB.y=PL_SHAFT_H-PL_AVH; plA.vy=plB.vy=0; plA.side=0; plB.side=1;
    plCamY=PL_SHAFT_H-PANEL_H; plScore=0; }
  bool anyAlive=(plA.active&&plA.alive)||(plB.active&&plB.alive);
  if(!anyAlive){ plmode=PL_OVER;                     // le meilleur ramasseur gagne
    plWinner = (plA.items>plB.items)?1:((plB.items>plA.items)?2:0);
    startVictory(plWinner); }
}
static void plDrawAv(int x,float yf,uint8_t hue,int items,bool alive,float vy){
  if(!alive) return; int y=(int)lroundf(yf);
  uint8_t hueE=(uint8_t)(hue+items*6);
  uint16_t body=hsv565(hueE,220,235), capeC=hsv565(hueE,220,120);
  // AURA / super-pouvoir : halo autour qui grandit et brille avec les items
  uint8_t glow=(uint8_t)(items*16); if(glow>190)glow=190;
  if(glow>12){ uint8_t gv=(uint8_t)(glow*(0.6f+0.4f*fsin(frame*0.3f)));
    for(int dy=-2;dy<PL_AVH+2;dy++)for(int dx=-2;dx<PL_AVW+2;dx++){
      if(dx>=0&&dx<PL_AVW&&dy>=0&&dy<PL_AVH) continue;             // pas sur le corps
      int px=x+dx,py=y+dy; if(px>=0&&px<PANEL_W&&py>=0&&py<PANEL_H) matrix->drawPixel(px,py,hsv565(hueE,170,gv)); } }
  // CAPE : DERRIERE l'avatar (a gauche), ondule selon sa vitesse verticale
  for(int i=1;i<=4;i++){ int cx=x-i;
    int off=(int)lroundf(vy*0.5f*i + sinf(frame*0.4f+i)*1.2f);
    for(int dy=0;dy<PL_AVH-1;dy++){ int py=y+1+dy+off/2;
      if(cx>=0&&cx<PANEL_W&&py>=0&&py<PANEL_H) matrix->drawPixel(cx,py,capeC); } }
  // corps
  for(int dy=0;dy<PL_AVH;dy++) for(int dx=0;dx<PL_AVW;dx++){ int px=x+dx,py=y+dy;
    if(px>=0&&px<PANEL_W&&py>=0&&py<PANEL_H) matrix->drawPixel(px,py,body); }
  if(x+2<PANEL_W&&y>=0&&y<PANEL_H) matrix->drawPixel(x+2,y,COL_CORE);
  int stage=items/10;                               // evolue : couronne/cornes
  if(stage>=1 && y-1>=0) matrix->drawPixel(x+2,y-1,hsv565(40,220,255));
  if(stage>=2 && y-1>=0){ if(x>=0)matrix->drawPixel(x,y-1,body); if(x+4<PANEL_W)matrix->drawPixel(x+4,y-1,body); }
}
// Decor PARALLAX en filigrane (niveau 1) : 3 couches a vitesses differentes.
static void plParallax(){
  if(PL_BG_DIM<=0.02f) return;
  uint8_t dim=(uint8_t)(255*PL_BG_DIM);
  for(int i=0;i<20;i++){                             // LOINTAIN : etoiles, derive 0.15x
    float sx=fmodf(i*29 - plScroll*0.15f,(float)PANEL_W); if(sx<0)sx+=PANEL_W;
    int sy=3+(i*17)%26; matrix->drawPixel((int)sx,sy, hsv565(150,90,(uint8_t)(0.5f*dim))); }
  for(int x=0;x<PANEL_W;x++){                         // MEDIAN : crete lointaine (1px), 0.35x
    float wx=x+plScroll*0.35f; int y=PL_GY-(12+(int)(9*sinf(wx*0.03f)));
    if(y>=0&&y<PANEL_H) matrix->drawPixel(x,y, hsv565(150,130,(uint8_t)(0.55f*dim))); }
  for(int x=0;x<PANEL_W;x++){                         // PROCHE : collines pleines, 0.6x
    float wx=x+plScroll*0.6f; int h=6+(int)(5*sinf(wx*0.07f)+2*sinf(wx*0.15f));
    for(int y=PL_GY-h;y<PL_GY;y++) if(y>=0) matrix->drawPixel(x,y, hsv565(96,140,(uint8_t)(0.35f*dim))); }
}
// Les DEUX scores : J1 a gauche (sa teinte), J2 a droite (la sienne). Le joueur
// en tete est souligne d'un trait -> la competition se lit d'un coup d'oeil.
static void plDrawScores(){
  char b[6]; matrix->setTextSize(1);
  matrix->setTextColor(hsv565(HUE1,220,255));
  snprintf(b,sizeof(b),"%d",plA.items); matrix->setCursor(2,1); matrix->print(b);
  int w2=(int)strlen(b);
  matrix->setTextColor(plB.active? hsv565(HUE2,220,255) : matrix->color565(60,60,70));
  snprintf(b,sizeof(b),"%d",plB.items);
  matrix->setCursor(PANEL_W-2-(int)strlen(b)*6,1); matrix->print(b);
  if(plB.active && plA.items!=plB.items){            // trait sous le meneur
    bool lead1 = plA.items>plB.items;
    int lx = lead1? 2 : PANEL_W-2-(int)strlen(b)*6;
    int lw = (lead1? w2 : (int)strlen(b))*6-1;
    uint16_t lc = lead1? hsv565(HUE1,220,160) : hsv565(HUE2,220,160);
    for(int i=0;i<lw;i++){ int x=lx+i; if(x>=0&&x<PANEL_W) matrix->drawPixel(x,9,lc); }
  }
}
static void plDraw(){
  matrix->clearScreen();
  if(plLevel==2){                                   // ── NIVEAU 2 : puits vertical + camera ──
    for(int y=0;y<PANEL_H;y++){ int wy=y+(int)plCamY;
      bool gl=plGrab(0,wy), gr=plGrab(1,wy);
      // agrippable = trait neon plein ; lisse = pointille sombre (non agrippable)
      if(gl || (wy&1)==0) matrix->drawPixel(PL_XL,y, gl?hsv565(150,220,200):hsv565(150,120,45));
      if(gr || (wy&1)==0) matrix->drawPixel(PL_XR,y, gr?hsv565(150,220,200):hsv565(150,120,45)); }
    if((int)plCamY<=3){ int gy=0-(int)plCamY;        // palier haut (but) quand visible
      for(int y=gy;y<gy+4&&y<PANEL_H;y++) if(y>=0) for(int x=PL_XL;x<=PL_XR;x++) matrix->drawPixel(x,y,hsv565(96,200,120)); }
    int ax=plA.side? PL_XR-PL_AVW-1 : PL_XL+2;
    int bx=plB.side? PL_XR-PL_AVW-1 : PL_XL+2;
    plDrawAv(ax,plA.y-plCamY,HUE1,plA.items,plA.active&&plA.alive,plA.vy);
    plDrawAv(bx,plB.y-plCamY,HUE2,plB.items,plB.active&&plB.alive,plB.vy);
    // jauge de progression (hauteur restante) a droite
    int prog=(int)((1.0f-(plCamY/(float)(PL_SHAFT_H-PANEL_H)))*PANEL_H);
    for(int y=PANEL_H-prog;y<PANEL_H;y++) if(y>=0) matrix->drawPixel(PANEL_W-1,y,hsv565(96,200,120));
    matrix->setTextSize(1); matrix->setTextColor(matrix->color565(150,150,60));
    matrix->setCursor(2,1); matrix->print("GRIMPE!");
    plDrawScores();
    drawRadioDebug(); return;
  }
  // ── NIVEAU 1 : sol / trous / murs / items ──
  plParallax();                                     // decor de fond (filigrane)
  for(int i=0;i<PL_OBMAX;i++) if(plOb[i].used){ int ox=(int)plOb[i].x;
    if(plOb[i].hole){ /* trou : rien (le sol est absent la) */ }
    else if(plOb[i].plat){ for(int x=ox;x<ox+plOb[i].w;x++) for(int y=plOb[i].top;y<plOb[i].top+2;y++)
        if(x>=0&&x<PANEL_W&&y>=0&&y<PANEL_H) matrix->drawPixel(x,y,hsv565(140,170,190)); }   // plateforme flottante
    else for(int x=ox;x<ox+plOb[i].w;x++) for(int y=plOb[i].top;y<PL_GY;y++)
      if(x>=0&&x<PANEL_W&&y>=0&&y<PANEL_H) matrix->drawPixel(x,y,hsv565(20,180,150)); }
  // sol (interrompu par les trous)
  for(int x=0;x<PANEL_W;x++){ bool hole=false;
    for(int i=0;i<PL_OBMAX;i++) if(plOb[i].used&&plOb[i].hole && x>=plOb[i].x && x<plOb[i].x+plOb[i].w){ hole=true; break; }
    if(!hole) for(int y=PL_GY;y<PANEL_H;y++) matrix->drawPixel(x,y,hsv565(30,150,60)); }
  for(int i=0;i<PL_ITMAX;i++) if(plIt[i].on){ int ix=(int)plIt[i].x;
    for(int dy=0;dy<3;dy++)for(int dx=0;dx<3;dx++){ int px=ix+dx,py=plIt[i].y+dy;
      if(px>=0&&px<PANEL_W&&py>=0&&py<PANEL_H) matrix->drawPixel(px,py,hsv565(45,60,(uint8_t)(200+40*fsin(frame*0.3f)))); } }
  plDrawAv(PL_AVX1,plA.y,HUE1,plA.items,plA.active&&plA.alive,plA.vy);
  plDrawAv(PL_AVX2,plB.y,HUE2,plB.items,plB.active&&plB.alive,plB.vy);
  if(plScroll<PL_SAFE && ((frame>>4)&1)){ matrix->setTextSize(1); matrix->setTextColor(matrix->color565(120,120,60));
    matrix->setCursor(30,PANEL_H/2-3); matrix->print("APPRENTISSAGE"); }
  plDrawScores();
  drawRadioDebug();
}
static void attractPlatform(){
  matrix->clearScreen();
  for(int x=0;x<PANEL_W;x++) for(int y=PL_GY;y<PANEL_H;y++) matrix->drawPixel(x,y,hsv565(30,150,50));
  static float ph=0; ph+=0.08f;
  float yf=PL_GY-PL_AVH-(fabsf(sinf(ph))*10.0f);     // avatar qui saute en boucle
  plDrawAv(46,yf,HUE1,(int)(frame/40)%20,true,-cosf(ph)*3.0f);
  drawCornerTitle("PLATEFORME", 96);
}

// ═════════════════════════════════════════════════════════════════════════════
//  SPACE INVADERS — canon(s) qui balaient en bas, appui = tir. Vague d'aliens
//  qui glisse et descend ; tout descendre = defaite, tout detruire = vague +1
//  (plus rapide). J1-A = canon 1 ; J2-A fait apparaitre puis tire le canon 2.
//  SCORES SEPARES : chaque joueur marque ses propres points (a gauche / a
//  droite) -> on sait qui tire le mieux ; a la fin, le meilleur score gagne.
//  ENCHAINEMENT : toucher sans rater fait monter un MULTIPLICATEUR (x2, x3...)
//  qui multiplie les points de chaque alien ; un tir perdu le remet a x1.
//  FORMES : la silhouette des aliens change a chaque vague des la 2e.
// ═════════════════════════════════════════════════════════════════════════════
enum IMode { I_ATTRACT, I_PLAY, I_OVER }; IMode imode=I_ATTRACT;
static const int INV_COLS=8, INV_ROWS=3, INV_SX=13, INV_SY=9, INV_CANY=PANEL_H-4;
static const int INV_MUL_STEP = 3;    // touches d'affilee pour gagner +1 au multiplicateur
static const int INV_MUL_MAX  = 5;    // multiplicateur maximum
bool  invAlive[INV_COLS*INV_ROWS]; int invCount;
float invGX, invGY, invSpd; int invDir, invWave, invWinner;
int   invS1, invS2;                   // SCORES separes (J1 / J2)
int   invStreak1, invStreak2;         // touches enchainees sans rater
uint32_t invCombo1=0, invCombo2=0;    // frame du dernier PALIER de combo atteint
int      invComboM1=1, invComboM2=1;  // multiplicateur affiche par le flash
uint32_t invPop1, invPop2;            // frame jusqu'a laquelle le score clignote
struct ICannon{ bool active; float x; int dir; uint32_t cd; };
ICannon icA, icB;
struct IBul{ float x,y; bool on; int owner; };
#define INV_BUL 12
IBul iBul[INV_BUL];
static void invReset(int wave){
  invCount=INV_COLS*INV_ROWS; for(int i=0;i<INV_COLS*INV_ROWS;i++) invAlive[i]=true;
  invGX=8; invGY=8; invDir=1; invWave=wave;
  invSpd = 0.11f + wave*0.05f;
  if(wave>=2) invSpd += 0.12f + 0.06f*(wave-2);   // DES LA 3e VAGUE : ca s'emballe
}
// Multiplicateur courant d'un joueur, d'apres sa serie de touches.
static int invMul(int streak){ int m=1+streak/INV_MUL_STEP; return m>INV_MUL_MAX?INV_MUL_MAX:m; }
static void invNew(){
  invReset(0); invS1=invS2=0; invStreak1=invStreak2=0; invPop1=invPop2=0; invWinner=0;
  icA.active=true;  icA.x=PANEL_W*0.35f; icA.dir=1;  icA.cd=0;
  icB.active=false; icB.x=PANEL_W*0.65f; icB.dir=-1; icB.cd=0;
  for(int i=0;i<INV_BUL;i++) iBul[i].on=false;
  imode=I_PLAY;
}
static void invFire(ICannon&c,int owner){ if(c.cd>0) return;
  for(int i=0;i<INV_BUL;i++) if(!iBul[i].on){ iBul[i]={c.x,(float)(INV_CANY-2),true,owner}; c.cd=10; return; } }
static void invInput(){
  if(bEdge[B_J1A]) invFire(icA,1);
  if(bEdge[B_J2A]){ if(!icB.active) icB.active=true; else invFire(icB,2); }
}
static void invSweep(ICannon&c){ if(!c.active)return; const float CS=1.2f;
  c.x+=c.dir*CS; if(c.x<3){c.x=3;c.dir=1;} if(c.x>PANEL_W-4){c.x=PANEL_W-4;c.dir=-1;} if(c.cd>0)c.cd--; }
static void invUpdate(){
  invSweep(icA); invSweep(icB);
  float sp=invSpd*(1.0f+(INV_COLS*INV_ROWS-invCount)*0.018f);   // acceleration plus douce
  invGX+=invDir*sp;
  int minC=INV_COLS, maxC=-1;
  for(int r=0;r<INV_ROWS;r++)for(int c=0;c<INV_COLS;c++) if(invAlive[r*INV_COLS+c]){ if(c<minC)minC=c; if(c>maxC)maxC=c; }
  if(maxC<0){ invReset(invWave+1); return; }                    // vague suivante
  float leftX=invGX+minC*INV_SX, rightX=invGX+maxC*INV_SX+6;
  if(rightX>=PANEL_W-1 && invDir>0){ invDir=-1; invGY+=3; }    // descente plus faible
  else if(leftX<=1 && invDir<0){ invDir=1; invGY+=3; }
  if(invGY+(INV_ROWS-1)*INV_SY+5 >= INV_CANY){     // les aliens sont en bas : fin de partie
    imode=I_OVER;
    invWinner = (invS1>invS2)?1:((invS2>invS1)?2:0);  // le meilleur score l'emporte
    startVictory(invWinner); return; }
  for(int i=0;i<INV_BUL;i++){ if(!iBul[i].on) continue;
    iBul[i].y-=3.0f;
    if(iBul[i].y<0){                                   // TIR PERDU -> l'enchainement retombe
      iBul[i].on=false;
      if(iBul[i].owner==1) invStreak1=0; else invStreak2=0;
      continue; }
    bool hit=false;
    for(int r=0;r<INV_ROWS&&!hit;r++)for(int c=0;c<INV_COLS;c++){ int id=r*INV_COLS+c; if(!invAlive[id])continue;
      int ix=(int)(invGX+c*INV_SX), iy=(int)(invGY+r*INV_SY);
      if(iBul[i].x>=ix-1&&iBul[i].x<=ix+6&&iBul[i].y>=iy&&iBul[i].y<=iy+5){
        invAlive[id]=false; invCount--; iBul[i].on=false; hit=true;
        // TOUCHE : la serie monte, et les points valent le multiplicateur ATTEINT.
        if(iBul[i].owner==1){ int m0=invMul(invStreak1); invStreak1++; invS1+=invMul(invStreak1); invPop1=frame+10;
                              if(invMul(invStreak1)>m0){ invCombo1=frame; invComboM1=invMul(invStreak1); } }
        else                { int m0=invMul(invStreak2); invStreak2++; invS2+=invMul(invStreak2); invPop2=frame+10;
                              if(invMul(invStreak2)>m0){ invCombo2=frame; invComboM2=invMul(invStreak2); } }
        break; } }
  }
}
// 4 silhouettes d'alien (6 px de large, 5 de haut). La vague 1 garde la forme
// historique ; des la vague 2 on tourne sur les suivantes.
static const uint8_t INV_SHAPE[4][5] = {
  { 0x1E, 0x2D, 0x3F, 0x12, 0x2D },   // vague 1 : le classique
  { 0x1E, 0x3F, 0x33, 0x1E, 0x0C },   // vague 2 : soucoupe
  { 0x12, 0x3F, 0x33, 0x3F, 0x21 },   // vague 3 : pieuvre
  { 0x0C, 0x1E, 0x3F, 0x1E, 0x21 },   // vague 4 : losange a pattes
};
static void invDrawShape(int x,int y,uint8_t hue,int shape){
  const uint8_t* A = INV_SHAPE[shape & 3];
  uint16_t c=hsv565(hue,220,235);
  for(int r=0;r<5;r++)for(int b=0;b<6;b++) if(A[r]&(1<<(5-b))){ int px=x+b,py=y+r;
    if(px>=0&&px<PANEL_W&&py>=0&&py<PANEL_H) matrix->drawPixel(px,py,c); }
}
static void invDrawAlien(int x,int y,uint8_t hue){ invDrawShape(x,y,hue,invWave); }
static void invDrawCannon(ICannon&c,uint8_t hue){ if(!c.active)return; int x=(int)c.x;
  for(int dx=-2;dx<=2;dx++){ int px=x+dx; if(px>=0&&px<PANEL_W) matrix->drawPixel(px,INV_CANY,hsv565(hue,220,235)); }
  if(x>=0&&x<PANEL_W) matrix->drawPixel(x,INV_CANY-1,hsv565(hue,220,235)); }
// Flash de COMBO : quand un joueur franchit un palier d'enchainement, sa MOITIE
// d'ecran s'embrase et le mot COMBO apparait en GROSSISSANT (taille 1 -> 2 -> 3)
// avant de s'effacer. Impossible a rater, y compris de loin.
#define INV_COMBO_LEN 46
static void invComboFx(int side, uint32_t at, int mul){
  if(at==0 || frame >= at+INV_COMBO_LEN) return;
  float t = (float)(frame-at)/INV_COMBO_LEN;            // 0 -> 1
  float fade = 1.0f-t;
  uint8_t hue = (side==1)?HUE1:HUE2;
  // Embrasement du bord exterieur de SA moitie (degrade vers le centre).
  const int GW = PANEL_W/3;
  for(int i=0;i<GW;i++){
    float f = (1.0f-(float)i/GW); f=f*f*fade;
    uint8_t v=(uint8_t)(210*f); if(v<4) continue;
    int x = (side==1)? i : PANEL_W-1-i;
    matrix->drawFastVLine(x,0,PANEL_H, hsv565(hue,200,v));
  }
  // COMBO xN qui grossit par paliers, cale dans la moitie du joueur.
  uint8_t sz = (t<0.18f)?1:((t<0.45f)?2:3);
  char b[12]; snprintf(b,sizeof(b),"COMBO x%d",mul);
  const char* txt = (sz==3)? "COMBO" : b;               // en taille 3, COMBO seul tient
  int w=(int)strlen(txt)*6*sz;
  int cx = (side==1)? PANEL_W/4 : (PANEL_W*3)/4;
  int x = cx-w/2; if(x<1) x=1; if(x+w>PANEL_W-1) x=PANEL_W-1-w;
  matrix->setTextSize(sz);
  matrix->setTextColor(hsv565(hue,90,(uint8_t)(255*(0.35f+0.65f*fade))));
  matrix->setCursor(x, PANEL_H/2-4*sz); matrix->print(txt);
  matrix->setTextSize(1);
}
static void invDraw(){
  matrix->clearScreen();
  for(int r=0;r<INV_ROWS;r++)for(int c=0;c<INV_COLS;c++) if(invAlive[r*INV_COLS+c])
    invDrawAlien((int)(invGX+c*INV_SX),(int)(invGY+r*INV_SY),(uint8_t)(150-r*22));
  invDrawCannon(icA,HUE1); invDrawCannon(icB,HUE2);
  for(int i=0;i<INV_BUL;i++) if(iBul[i].on) matrix->drawPixel((int)iBul[i].x,(int)iBul[i].y,
    iBul[i].owner==1?hsv565(HUE1,120,255):hsv565(HUE2,120,255));
  // ── FLASH DE COMBO : du cote du joueur concerne, texte qui GROSSIT ────────
  invComboFx(1, invCombo1, invComboM1);
  invComboFx(2, invCombo2, invComboM2);
  // ── Tableau de bord : score de chacun + son multiplicateur d'enchainement ──
  char b[10]; matrix->setTextSize(1);
  int m1=invMul(invStreak1), m2=invMul(invStreak2);
  matrix->setTextColor(frame<invPop1? COL_CORE : hsv565(HUE1,220,255));
  snprintf(b,sizeof(b),"%d",invS1); matrix->setCursor(2,1); matrix->print(b);
  if(m1>1){ snprintf(b,sizeof(b),"x%d",m1);
    matrix->setTextColor(hsv565(HUE1,140,(uint8_t)(180+60*fsin(frame*0.3f))));
    matrix->setCursor(2,9); matrix->print(b); }
  matrix->setTextColor(frame<invPop2? COL_CORE
                     : (icB.active? hsv565(HUE2,220,255) : matrix->color565(60,60,70)));
  snprintf(b,sizeof(b),"%d",invS2);
  matrix->setCursor(PANEL_W-2-(int)strlen(b)*6,1); matrix->print(b);
  if(m2>1){ snprintf(b,sizeof(b),"x%d",m2);
    matrix->setTextColor(hsv565(HUE2,140,(uint8_t)(180+60*fsin(frame*0.3f))));
    matrix->setCursor(PANEL_W-2-(int)strlen(b)*6,9); matrix->print(b); }
  // numero de vague, discret, au centre
  snprintf(b,sizeof(b),"V%d",invWave+1);
  matrix->setTextColor(matrix->color565(90,90,105));
  matrix->setCursor(PANEL_W/2-(int)strlen(b)*3,1); matrix->print(b);
  drawRadioDebug();
}
static void attractInvaders(){
  matrix->clearScreen();
  for(int r=0;r<3;r++)for(int c=0;c<8;c++){ int x=8+c*14+(int)(6*sinf(frame*0.03f+r)); int y=8+r*10;
    invDrawShape(x,y,(uint8_t)(150-r*22),(int)(frame/180)); }   // la demo montre les 4 formes
  int cx=PANEL_W/2+(int)(30*sinf(frame*0.05f));
  for(int dx=-2;dx<=2;dx++){ int px=cx+dx; if(px>=0&&px<PANEL_W) matrix->drawPixel(px,INV_CANY,hsv565(HUE1,220,235)); }
  drawCornerTitle("INVADERS", 150);
}

#if 0   // ── LE DON : desactive "pour le moment" (garde le code pour re-activer) ──
// ═════════════════════════════════════════════════════════════════════════════
//  LE DON — jeu-MESSAGE (choix conscient). Chaque "requete" demande un choix :
//  J1 = ENVOYER a l'entite centrale (gratifiant, mais elle grossit et le
//  compteur DON monte) ; J2 = GARDER LOCAL (plus sobre). Montre le cout cache
//  du confort : "utiliser un produit, c'est faire le don d'elements precieux".
// ═════════════════════════════════════════════════════════════════════════════
enum DMode { D_ATTRACT, D_PLAY, D_OVER }; DMode dmode=D_ATTRACT;
static const int D_ROUNDS=12;
int dGiven, dKept, dRound, dPhase; uint32_t dPhaseUntil, dFlash; bool dLastSend;
static void dNew(){ dGiven=dKept=dRound=0; dPhase=0; dFlash=0; dmode=D_PLAY; }
static void dChoose(bool send){
  if(dPhase!=0) return;
  if(send){ dGiven++; dFlash=frame+18; } else { dKept++; }
  dLastSend=send; dPhase=1; dPhaseUntil=frame+50; dRound++;
}
static void dInput(){ if(bEdge[B_J1A]) dChoose(true); if(bEdge[B_J2A]) dChoose(false); }
static void dUpdate(){
  if(dPhase==1 && frame>=dPhaseUntil){ if(dRound>=D_ROUNDS) dmode=D_OVER; else dPhase=0; }
}
static void dBlob(int cx,int cy,int rad,uint8_t hue,uint8_t sat,uint8_t val){
  for(int dy=-rad;dy<=rad;dy++)for(int dx=-rad;dx<=rad;dx++) if(dx*dx+dy*dy<=rad*rad){
    int x=cx+dx,y=cy+dy; if(x>=0&&x<PANEL_W&&y>=0&&y<PANEL_H) matrix->drawPixel(x,y,hsv565(hue,sat,val)); } }
static void dDraw(){
  matrix->clearScreen();
  int cr=4+dGiven; if(cr>18)cr=18;                                       // entite centrale (cloud), grossit
  uint8_t cb=(uint8_t)(150+80*(0.5f+0.5f*fsin(frame*0.2f)));
  dBlob(PANEL_W-20,22,cr,210,220,cb);
  int lr=3+dKept/2; if(lr>10)lr=10;                                      // noyau LOCAL, sobre
  dBlob(18,42,lr,HUE1,200,150);
  if(dmode==D_OVER){                                                     // BILAN
    matrix->setTextSize(1); char b[20];
    matrix->setTextColor(hsv565(210,220,255)); snprintf(b,sizeof(b),"DONNE %d",dGiven); matrix->setCursor(PANEL_W/2-24,18); matrix->print(b);
    matrix->setTextColor(hsv565(HUE1,220,255)); snprintf(b,sizeof(b),"GARDE %d",dKept);  matrix->setCursor(PANEL_W/2-24,29); matrix->print(b);
    matrix->setTextColor(matrix->color565(160,150,90)); matrix->setCursor(8,44); matrix->print("UTILISER = DONNER");
    drawRadioDebug(); return;
  }
  if(dPhase==0){                                                        // choix : requete + options
    uint8_t a=(uint8_t)(120+120*(0.5f+0.5f*fsin(frame*0.25f)));
    dBlob(PANEL_W/2,32,3,50,80,a);
    matrix->setTextSize(1);
    matrix->setTextColor(hsv565(210,200,220)); matrix->setCursor(2,2);            matrix->print("J1 ENVOYER");
    matrix->setTextColor(hsv565(HUE1,200,220)); matrix->setCursor(PANEL_W-60,PANEL_H-9); matrix->print("J2 GARDER");
  } else {                                                              // resolution : mote qui file
    float t=1.0f-(float)((int32_t)(dPhaseUntil-frame))/50.0f; if(t<0)t=0; if(t>1)t=1;
    int sx=PANEL_W/2, sy=32, tx=dLastSend?PANEL_W-20:18, ty=dLastSend?22:42;
    int mx=(int)(sx+(tx-sx)*t), my=(int)(sy+(ty-sy)*t);
    matrix->drawPixel(mx,my,COL_CORE); matrix->drawPixel(mx-1,my,COL_CORE);
    if(frame<dFlash) dBlob(PANEL_W-20,22,cr+2,210,120,255);
  }
  char b[12]; matrix->setTextSize(1);
  matrix->setTextColor(hsv565(210,220,220)); snprintf(b,sizeof(b),"DON %d",dGiven); matrix->setCursor(PANEL_W-40,1); matrix->print(b);
  matrix->setTextColor(hsv565(HUE1,220,220)); snprintf(b,sizeof(b),"LOC %d",dKept); matrix->setCursor(2,PANEL_H-8); matrix->print(b);
  const char* m=0;
  if(dGiven>=9) m="OU VONT TES DATA?"; else if(dGiven>=6) m="LE CONFORT A UN COUT"; else if(dGiven>=3) m="CHAQUE USAGE=UN DON";
  if(m){ matrix->setTextColor(matrix->color565(150,140,80)); int w=(int)strlen(m)*6; matrix->setCursor((PANEL_W-w)/2,PANEL_H-16); matrix->print(m); }
  drawRadioDebug();
}
static void attractDon(){
  matrix->clearScreen();
  int cr=8+(int)(6*(0.5f+0.5f*fsin(frame*0.15f)));
  dBlob(PANEL_W-20,24,cr,210,220,220); dBlob(20,40,5,HUE1,200,150);
  for(int i=0;i<5;i++){ float t=fmodf(frame*0.02f+i*0.2f,1.0f);
    int mx=(int)(PANEL_W/2+(PANEL_W-20-PANEL_W/2)*t), my=(int)(32+(24-32)*t); matrix->drawPixel(mx,my,COL_CORE); }
  drawCornerTitle("LE DON", 210);
}
#endif  // ── fin LE DON desactive ──

// ─── Ecrans d'accueil / demo des 3 nouveaux jeux (memes que in-game) ─────────
static void attractCircuit(){
  matrix->clearScreen();
  if(circLen<=0) circBuild(circVar);
  static float ds=0; ds+=1.1f; if(ds>=circLen)ds-=circLen;
  circDrawLoop((uint8_t)(28+18*(0.5f+0.5f*fsin(frame*0.1f))));
  bool gp=((frame/25)&1);
  circDrawGate(circGate1,HUE1,gp,false);
  circDrawGate(circGate2,HUE2,gp,false);
  circParticle(ds,1.1f);
  drawCornerTitle("CIRCUIT", 40);
}
static void attractLettres(){
  matrix->clearScreen();
  renderCaract(0.4f);                                  // demo = effet CARACT (sombre + contraste)
  drawCornerTitle("LETTRES", 70);
}
static void attractOiseau(){
  matrix->clearScreen();
  static float bf=0; bf+=0.5f; if(bf>=BIRD_FRAMES)bf-=BIRD_FRAMES;
  glitchUpdate();
  bool sqOn=(millis()<glSqUntil)&&(random(100)<60), shOn=(millis()<glShUntil)&&(random(100)<80);
  float br=0.5f+0.5f*fsin(frame*0.08f);
  drawBird((int)bf, 150, 200, (uint8_t)(195+55*br), shOn);   // oiseau sur fond noir (pas de halo)
  glitchSquares(sqOn);
  drawCornerTitle("OISEAU", 150);
}

// ─── Selecteur de jeux ────────────────────────────────────────────────────────
static void startGame(int g){
  game=g;
  switch(g){ case G_DUEL: mode=ATTRACT; break; case G_PONG: pmode=P_ATTRACT; break;
    case G_TRON: tmode=T_ATTRACT; break; case G_PUISS: cmode=C_ATTRACT; break;
    case G_CIRCUIT: fmode=F_ATTRACT; break;
    case G_LETTRES: lmode=L_ATTRACT; break; case G_OISEAU: omode=O_ATTRACT; break;
    case G_PLATFORM: plmode=PL_ATTRACT; break; case G_INVADERS: imode=I_ATTRACT; break; }
}
static void switchGame(){ startGame((game+1)%NGAMES); }
// Lance directement (valide) le jeu g : arme le mode d'emploi puis cree la partie.
static void startPlay(int g){
  game=g; introUntil=frame+INTRO_FRAMES;
  switch(g){ case G_DUEL: newGame(); break; case G_PONG: pongNew(); break; case G_TRON: tronNew(); break;
    case G_PUISS: puissNew(); break; case G_CIRCUIT: circNew(); break; case G_LETTRES: letNew(); break;
    case G_OISEAU: oisNew(); break; case G_PLATFORM: plNew(); break;
    default: invNew(); break; }
}

// ─── Aiguillage des entrees selon le jeu / l'ecran ───────────────────────────
// Mode d'emploi : au lancement d'un jeu, on affiche ~3 s le schema du pad ; les
// entrees de jeu sont gelees pendant ce temps (introActive).
static bool introActive(){ return frame<introUntil; }
// Menu : le SELECTEUR (bit4) defile les jeux ; n'importe quel bouton joueur valide.
// On arme introUntil AVANT de creer le jeu -> ses timers (GO oiseau, chrono...) partent apres l'intro.
static bool overLocked(){ return frame < overUntil; }
// Le jeu courant est-il en FIN DE PARTIE ?
static bool curIsOver(){
  switch(game){
    case G_DUEL:     return mode ==OVER;
    case G_PONG:     return pmode==P_OVER;
    case G_TRON:     return tmode==T_OVER;
    case G_PUISS:    return cmode==C_OVER;
    case G_CIRCUIT:  return fmode==F_OVER;
    case G_LETTRES:  return lmode==L_OVER;
    case G_OISEAU:   return omode==O_OVER;
    case G_PLATFORM: return plmode==PL_OVER;
    case G_INVADERS: return imode==I_OVER;
  }
  return false;
}
// Ecran d'accueil : bouton joueur = jouer, SELECTEUR = jeu suivant.
// FIN DE PARTIE : rien n'est pris pendant la temporisation, puis bouton joueur
// = REJOUER et SELECTEUR = SORTIR vers l'ecran de selection du jeu.
static void attractPick(void(*startFn)()){
  if(curIsOver()){
    if(overLocked()) return;
    if(anyPlayerEdge()){ introUntil=frame+INTRO_FRAMES; startFn(); }
    else if(selEdge) startGame(game);
    return;
  }
  if(anyPlayerEdge()){ introUntil=frame+INTRO_FRAMES; startFn(); }
  if(selEdge) switchGame();
}
static void routeInput(){
  switch(game){
    case G_DUEL:
      if(mode==PLAY){ if(!introActive()){ if(bEdge[B_J1A]) lockRow(P1); if(bEdge[B_J2A]) lockRow(P2); } }
      else attractPick(newGame); break;
    case G_PONG:  if(pmode!=P_PLAY) attractPick(pongNew); break;   // raquettes lues dans pongUpdate (gelees par l'intro)
    case G_TRON:  if(tmode==T_PLAY){ if(!introActive()) tronInput(); }
                  else if(tmode!=T_ROUND) attractPick(tronNew);  break;   // entre-manches : pas d'entree
    case G_PUISS: if(cmode==C_PLAY){ if(!introActive()) puissInput(); } else attractPick(puissNew); break;
    case G_CIRCUIT: if(fmode==F_PLAY){ if(!introActive()) circInput(); } else attractPick(circNew); break;
    case G_LETTRES: if(lmode==L_PLAY){ if(!introActive()) letInput(); }  else attractPick(letNew);  break;
    case G_OISEAU:  if(omode==O_PLAY){ if(!introActive()) oisInput(); }  else attractPick(oisNew);  break;
    case G_PLATFORM: if(plmode==PL_PLAY){ if(!introActive()) plInput(); } else attractPick(plNew); break;
    case G_INVADERS: if(imode==I_PLAY){ if(!introActive()) invInput(); } else attractPick(invNew); break;
  }
}

// ─── Logo 40 ANS / eps / 1986-2026 : OVERLAY en fondu (alpha a), integre par
//     dessus les effets. Reproduction pixel/texte fidele a la mise en page.
static void drawLogoOverlay(float a){
  if(a<=0.02f) return;
  uint8_t w=(uint8_t)(235*a); uint16_t c=matrix->color565(w,w,w);
  matrix->setTextColor(c);
  // Bloc gauche : "40" (gros) au-dessus de "ANS"
  matrix->setTextSize(3); matrix->setCursor(3,8);   matrix->print("40");
  matrix->setTextSize(2); matrix->setCursor(4,34);  matrix->print("ANS");
  // Bloc droit : "eps" + swoosh/fleche par-dessus
  matrix->setTextSize(2); matrix->setCursor(78,17); matrix->print("eps");
  for(int x=72;x<=118;x++){ float t=(x-72)/46.0f;                       // arc au-dessus de eps
    int y=14-(int)lroundf(8.0f*sinf(t*3.14159f)); matrix->drawPixel(x,y,c); }
  matrix->drawPixel(118,12,c); matrix->drawPixel(118,16,c); matrix->drawPixel(116,15,c);   // pointe fleche (descend a droite)
  // Bas : "1986-2026" centre
  matrix->setTextSize(1); matrix->setCursor(37,55); matrix->print("1986-2026");
}
// ─── Veille / mode demo : effets qui defilent + LOGO en FONDU par-dessus ──────
int gDemoGame=0;                                       // jeu actuellement montre en demo
static void drawScreensaver(){
  const int PER=1150;                                 // ~23 s par jeu
  gDemoGame=(int)((frame/PER)%NGAMES);
  switch(gDemoGame){
    case G_DUEL:    attractDuel();    break;
    case G_PONG:    attractPong();    break;
    case G_TRON:    attractTron();    break;
    case G_PUISS:   attractPuiss();   break;
    case G_CIRCUIT: attractCircuit(); break;
    case G_LETTRES: attractLettres(); break;
    case G_OISEAU:  attractOiseau();  break;
    case G_PLATFORM: attractPlatform(); break;
    default:        attractInvaders(); break;
  }
  // Logo en fondu (fade in / maintien / fade out) ~toutes les 30 s, integre aux effets.
  const uint32_t PERIOD=1500, FIN=90, HOLD=150; uint32_t ph=frame%PERIOD; float a=0;
  if(ph<FIN) a=ph/(float)FIN;
  else if(ph<FIN+HOLD) a=1.0f;
  else if(ph<2*FIN+HOLD) a=1.0f-(float)(ph-FIN-HOLD)/FIN;
  drawLogoOverlay(a*0.55f);                            // pic ~55% -> reste "derriere" les effets
  // Invite permanente qui defile en bas : appel a jouer a deux.
  { const char* inv="SELECTIONNEZ UN JEU AVEC LE BOUTON DU MILIEU, ET CHAQUE JOUEUR PEUT JOUER "
                    "AVEC LES BOUTONS DE SON COTE DU PAD.  -  APPUYEZ SUR LE BOUTON DU MILIEU "
                    "POUR SELECTIONNER VOTRE JEU.  -  ";
    int iw=(int)strlen(inv)*6, span=iw+PANEL_W;
    int sx=PANEL_W-(int)((frame*0.6f))% span;
    matrix->setTextSize(1); matrix->setTextColor(matrix->color565(95,85,45));
    matrix->setCursor(sx,PANEL_H-8); matrix->print(inv);
    matrix->setCursor(sx-span,PANEL_H-8); matrix->print(inv); }   // 2e copie -> defilement continu
  drawRadioDebug();
  /* flip centralise en fin de loop() */
}

// ─── MODE D'EMPLOI : schema du pad affiche au debut de chaque jeu ─────────────
//  Pad : 3 boutons en haut (milieu = SELECT) + 2 boutons aux extremites.
//  Groupe GAUCHE (haut-gauche + extremite gauche) = J1 (vert).
//  Groupe DROITE (haut-droite + extremite droite) = J2 (cyan). Milieu = SELECT.
static const char* gameName(){
  switch(game){ case G_DUEL:return "DUEL"; case G_PONG:return "PONG"; case G_TRON:return "TRON";
    case G_PUISS:return "PUISSANCE 4"; case G_CIRCUIT:return "CIRCUIT"; case G_LETTRES:return "LETTRES";
    case G_OISEAU:return "OISEAU"; case G_PLATFORM:return "PLATEFORME";
    default:return "INVADERS"; }
}
// LE BUT DU JEU, en lignes courtes (20 caracteres max, sans accent : la police
// Adafruit ne connait que l'ASCII). Renvoie nullptr apres la derniere ligne.
static const char* gameRule(int g,int line){
  switch(g){
    case G_DUEL: switch(line){
      case 0: return "EMPILEZ BIEN VOS";
      case 1: return "PLATEFORMES POUR";
      case 2: return "GAGNER. MAIS PAS";
      case 3: return "TROP VITE : LAISSEZ";
      case 4: return "L AUTRE SE TROMPER."; } break;
    case G_PONG: switch(line){
      case 0: return "RENVOYEZ LA BALLE.";
      case 1: return "LE PREMIER A TROIS";
      case 2: return "POINTS GAGNE."; } break;
    case G_TRON: switch(line){           // deux phrases suffisent
      case 0: return "COUPEZ LA ROUTE DE";
      case 1: return "VOTRE ADVERSAIRE."; } break;
    case G_CIRCUIT: switch(line){
      case 0: return "APPUYEZ PILE QUAND";
      case 1: return "LA BILLE PASSE SUR";
      case 2: return "VOTRE PORTE.";
      case 3: return "PREMIER A CINQ."; } break;
    case G_PLATFORM: switch(line){
      case 0: return "COUREZ, SAUTEZ LES";
      case 1: return "PIEGES. LE PLUS";
      case 2: return "D OBJETS RAMASSES";
      case 3: return "GAGNE."; } break;
    case G_INVADERS: switch(line){
      case 0: return "DEFENDEZ LA TERRE.";
      case 1: return "ENCHAINEZ LES TIRS";
      case 2: return "REUSSIS POUR";
      case 3: return "MULTIPLIER VOS PTS."; } break;
    case G_LETTRES: switch(line){
      case 0: return "APPUYEZ QUAND LA";
      case 1: return "LETTRE CIBLE";
      case 2: return "APPARAIT."; } break;
    case G_OISEAU: switch(line){
      case 0: return "AU SIGNAL, LE PLUS";
      case 1: return "RAPIDE MARQUE."; } break;
    case G_PUISS: switch(line){
      case 0: return "ALIGNEZ QUATRE";
      case 1: return "PIONS, CHACUN SUR";
      case 2: return "SON COTE DU PAD."; } break;
  }
  return nullptr;
}
// Role des DEUX boutons de chaque joueur dans CE jeu (A = bouton principal).
static const char* gameBtnA(int g){
  switch(g){ case G_DUEL:return "POSER LA BARRE"; case G_PONG:return "MONTER";
    case G_TRON:return "TOURNER"; case G_CIRCUIT:return "MARQUER";
    case G_PLATFORM:return "SAUTER"; case G_INVADERS:return "TIRER";
    case G_LETTRES:return "MARQUER"; case G_OISEAU:return "REAGIR";
    case G_PUISS:return "DEPLACER"; }
  return "JOUER";
}
static const char* gameBtnB(int g){
  switch(g){ case G_PONG:return "DESCENDRE"; case G_TRON:return "AUTRE SENS";
    case G_CIRCUIT:return "MARQUER AUSSI"; case G_PUISS:return "LACHER"; }
  return nullptr;                                     // un seul bouton suffit
}
// MODE D'EMPLOI en DEUX ecrans successifs : d'abord le BUT du jeu, puis le pad
// et ce que fait chaque bouton. Les entrees de jeu sont gelees pendant ce temps.
// ─── Texte sur UNE ligne, qui DEFILE s'il ne tient pas ──────────────────────
//  Regle generale de l'affichage : on ne coupe plus les phrases sur plusieurs
//  lignes (illisible, et souvent tronque). Si le texte tient, il est centre ;
//  sinon il defile en boucle. Une seule ligne, jamais coupee.
static void drawMarquee(int y, const char* s, uint16_t col, float speed){
  if(!s || !*s) return;
  int w=(int)strlen(s)*6;
  matrix->setTextSize(1); matrix->setTextColor(col);
  if(w <= PANEL_W-4){                                  // ca tient : centre, fixe
    matrix->setCursor((PANEL_W-w)/2, y); matrix->print(s); return;
  }
  int span=w+PANEL_W/2;                                // blanc entre deux passages
  int sx=PANEL_W-(int)(frame*speed)%span;
  matrix->setCursor(sx,y);        matrix->print(s);
  matrix->setCursor(sx-span,y);   matrix->print(s);    // 2e copie -> boucle continue
}

// ─── MODE D'EMPLOI : un SEUL ecran — le pad, et ce qu'on doit faire ──────────
//  Le pad est dessine petit (corps blanc ATTENUE, boutons qui PULSENT avec la
//  lettre de leur action), et l'explication defile en dessous sur UNE SEULE
//  ligne : le but du jeu, puis le role des boutons, a la suite.
static void drawPadHelp(){
  matrix->clearScreen();
  matrix->setTextSize(1);

  // Titre du jeu
  int nw=(int)strlen(gameName())*6; matrix->setTextColor(hsv565(40,160,230));
  matrix->setCursor((PANEL_W-nw)/2,0); matrix->print(gameName());

  // Pulsation des boutons : DOUCE (amplitude reduite, rythme plus lent) —
  // elle doit attirer l'oeil, pas clignoter.
  float p  = 0.78f + 0.22f*fsin(frame*0.10f);
  uint16_t cJ1 = hsv565(HUE1,220,(uint8_t)(255*p));
  uint16_t cJ2 = hsv565(HUE2,220,(uint8_t)(255*p));
  uint16_t bodyFill = matrix->color565(58,58,68);      // blanc ATTENUE, pas noir
  uint16_t bodyEdge = matrix->color565(190,190,205);

  // Pad LEGEREMENT PLUS PETIT et REMONTE, pour degager le bas ou l'explication
  // s'affiche en TEXTE FIXE (le ruban defilant se dedoublait a l'oeil).
  const int bw=58, bh=12, r=6;
  const int bx=(PANEL_W-bw)/2, by=14;

  // Lettres portees par les boutons = initiale de l'action de ce jeu.
  const char* ba=gameBtnA(game); const char* bb=gameBtnB(game);
  char la = ba&&*ba ? ba[0] : 'A';
  char lb = bb&&*bb ? bb[0] : la;                      // pas de bouton B -> meme role

  // Boutons dessines AVANT le corps : le corps recouvre leur base, ils s'y
  // raccordent. 2 sur le dessus (J1-A / J2-A), 2 sur les cotes (B).
  // SELECT n'est PAS montre : il ne sert a rien pendant une partie, l'afficher
  // ne faisait qu'inviter a appuyer dessus.
  matrix->fillRoundRect(bx+8,    by-6, 10,9, 2, cJ1);
  matrix->fillRoundRect(bx+bw-18,by-6, 10,9, 2, cJ2);
  matrix->fillRoundRect(bx-6,    by+bh/2-5, 8,10, 2, cJ1);
  matrix->fillRoundRect(bx+bw-2, by+bh/2-5, 8,10, 2, cJ2);

  // Corps du pad : rempli blanc attenue + liseret clair
  matrix->fillRoundRect(bx,by,bw,bh,r, bodyFill);
  matrix->drawRoundRect(bx,by,bw,bh,r, bodyEdge);

  // Lettres DANS les boutons (glyphe 5x7 centre), en sombre pour ressortir
  uint16_t ink = matrix->color565(8,8,12);
  matrix->setTextColor(ink);
  char t[2]={0,0};
  t[0]=la; matrix->setCursor(bx+10,   by-5); matrix->print(t);
  t[0]=la; matrix->setCursor(bx+bw-16,by-5); matrix->print(t);
  t[0]=lb; matrix->setCursor(bx-4,    by+bh/2-3); matrix->print(t);
  t[0]=lb; matrix->setCursor(bx+bw+1, by+bh/2-3); matrix->print(t);

  // Reperes J1 / J2 aux extremites de la ligne du pad
  matrix->setTextColor(cJ1); matrix->setCursor(1,          by+bh/2-3); matrix->print("J1");
  matrix->setTextColor(cJ2); matrix->setCursor(PANEL_W-13, by+bh/2-3); matrix->print("J2");

  // ── L'explication : LE BUT DU JEU, en TEXTE FIXE ─────────────────────────
  //  Lignes courtes de gameRule (deja calibrees <=20 car.), centrees et
  //  EMPILEES sous le pad. Aucun defilement -> plus de dedoublement a l'oeil.
  //  Le role des boutons n'est plus ecrit (les LETTRES du pad le montrent).
  int nl=0; for(int i=0;i<5;i++){ if(!gameRule(game,i)) break; nl++; }
  int gy0 = 28 + (nl<5 ? (35-nl*7)/2 : 0);             // bloc centre dans le bas
  matrix->setTextColor(matrix->color565(215,210,185));
  for(int i=0;i<nl;i++){ const char* l=gameRule(game,i);
    int w=(int)strlen(l)*6; matrix->setCursor((PANEL_W-w)/2, gy0+i*7); matrix->print(l); }

  drawRadioDebug();
}

// ═════════════════════════════════════════════════════════════════════════════
//  ECRANS D'ACCUEIL / DEMO — style VJ (inspire de matrix-controle) : un effet
//  pulse plein ecran par jeu, epure, teinte par le jeu. Titre en bas a DROITE +
//  "2 JOUEURS" en petit dessous, cale a droite. Affiches en ATTRACT et en veille.
//  Bouton joueur = jouer, SELECTEUR = jeu suivant. Flip centralise en fin de loop().
// ═════════════════════════════════════════════════════════════════════════════

// Table de sinus (comme matrice_effets) : sinf indexe -> rapide en plein ecran.
static float SINT[256];
static void initSinTable(){ for(int i=0;i<256;i++) SINT[i]=sinf(i*(6.2831853f/256.0f)); }
static inline float fsin(float x){ int i=(int)(x*(256.0f/6.2831853f)); i&=255; return SINT[i]; }

// Mini police 3x5 pour "2 JOUEURS" (glyphes : espace 2 J O U E R S). bit2 = col gauche.
static uint8_t miniGlyph(char c,int row){
  switch(c){
    case '2':{static const uint8_t g[5]={0b111,0b001,0b111,0b100,0b111};return g[row];}
    case 'J':{static const uint8_t g[5]={0b011,0b001,0b001,0b101,0b010};return g[row];}
    case 'O':{static const uint8_t g[5]={0b111,0b101,0b101,0b101,0b111};return g[row];}
    case 'U':{static const uint8_t g[5]={0b101,0b101,0b101,0b101,0b111};return g[row];}
    case 'E':{static const uint8_t g[5]={0b111,0b100,0b110,0b100,0b111};return g[row];}
    case 'R':{static const uint8_t g[5]={0b110,0b101,0b110,0b101,0b101};return g[row];}
    case 'S':{static const uint8_t g[5]={0b111,0b100,0b111,0b001,0b111};return g[row];}
    default: return 0;                                   // espace
  }
}
// Ecrit s en mini 3x5, cale a DROITE : le dernier pixel touche rightX.
static void drawMiniRight(const char* s,int rightX,int topY,uint16_t col){
  int n=(int)strlen(s), w=n*4-1, x=rightX-w+1;
  for(const char* p=s; *p; ++p){
    for(int r=0;r<5;r++){ uint8_t b=miniGlyph(*p,r);
      for(int c=0;c<3;c++) if(b&(1<<(2-c))){ int px=x+c,py=topY+r;
        if(px>=0&&px<PANEL_W&&py>=0&&py<PANEL_H) matrix->drawPixel(px,py,col); } }
    x+=4;
  }
}
// Titre pulsant en bas a droite + "2 JOUEURS" en petit dessous (cale a droite).
// Courte accroche par jeu (donne envie de jouer), affichee avec le titre.
static const char* titleDesc(const char* t){
  if(!strcmp(t,"DUEL"))         return "EMPILE ET ECRASE";
  if(!strcmp(t,"MATRICE PONG")) return "LE CLASSIQUE A 2";
  if(!strcmp(t,"TRON"))         return "PIEGE L'ADVERSAIRE";
  if(!strcmp(t,"PUISSANCE 4"))  return "ALIGNE 4 PIONS";
  if(!strcmp(t,"CIRCUIT"))      return "VISE LA PORTE!";
  if(!strcmp(t,"LETTRES"))      return "CHOPPE LA CIBLE";
  if(!strcmp(t,"OISEAU"))       return "AU SIGNAL, VITE!";
  if(!strcmp(t,"PLATEFORME"))   return "COURS SAUTE GRIMPE";
  if(!strcmp(t,"INVADERS"))     return "DEFENDS LA TERRE";
  if(!strcmp(t,"LE DON"))       return "TES DONNEES: A QUI?";
  return "";
}
static void drawCornerTitle(const char* title, uint8_t hue){
  // Titre + accroche affiches ~3 s a l'arrivee sur un ecran, puis s'effacent
  // pour laisser l'effet seul. Minuteur rearme quand le titre change.
  static const char* prev=nullptr; static uint32_t since=0;
  if(title!=prev){ prev=title; since=millis(); }
  if(millis()-since >= 3000) return;
  matrix->setTextSize(1);
  float pl=0.6f+0.4f*fsin(frame*0.13f);
  // accroche en haut, centree, teinte du jeu (pulsee)
  const char* d=titleDesc(title);
  if(d[0]){ int dw=(int)strlen(d)*6, dx=(PANEL_W-dw)/2; if(dx<0)dx=0;
    matrix->setTextColor(matrix->color565(0,0,0)); matrix->setCursor(dx+1,2); matrix->print(d);
    matrix->setTextColor(hsv565(hue,180,(uint8_t)(210*pl))); matrix->setCursor(dx,1); matrix->print(d); }
  // titre en bas a droite + "2 JOUEURS"
  int tw=(int)strlen(title)*6, tx=PANEL_W-tw, ty=PANEL_H-14; if(tx<0)tx=0;
  matrix->setTextColor(matrix->color565(0,0,0));                matrix->setCursor(tx+1,ty+1); matrix->print(title);
  matrix->setTextColor(hsv565(hue,210,(uint8_t)(255*pl*0.5f)));  matrix->setCursor(tx,ty);     matrix->print(title);
  drawMiniRight("2 JOUEURS", PANEL_W-1, PANEL_H-6, matrix->color565(48,48,60));
}

// ── Effets VJ (un par jeu), plein ecran, epures, teintes par le jeu ──────────
// amp (0..1) : intensite globale. 1.0 = ecran d'accueil ; ~0.2 = filigrane in-game.
// DUEL : PLUIE MONOCHROME — gouttes qui tombent avec trainee (une seule teinte).
static void vjRain(uint8_t hue){
  static const int N=48;
  static bool init=false; static uint8_t rx[N], rl[N]; static float ry[N], rs[N];
  if(!init){ init=true; for(int i=0;i<N;i++){ rx[i]=random(PANEL_W); ry[i]=random(PANEL_H);
    rs[i]=0.5f+random(0,120)/100.0f; rl[i]=5+random(10); } }
  for(int i=0;i<N;i++){
    ry[i]+=rs[i];
    if(ry[i]-rl[i] > PANEL_H){ ry[i]=-(float)random(0,20); rx[i]=random(PANEL_W);
      rs[i]=0.5f+random(0,120)/100.0f; rl[i]=5+random(10); }
    for(int k=0;k<rl[i];k++){ int y=(int)ry[i]-k; if(y<0||y>=PANEL_H) continue;
      float f=1.0f-(float)k/rl[i]; matrix->drawPixel(rx[i], y, hsv565(hue,200,(uint8_t)(235*f*f))); }
  }
}
// PONG : oscilloscope — une onde horizontale nette + reflet faible.
static void vjOscillo(uint8_t hue, float amp){
  float t=frame*0.10f;
  for(int x=0;x<PANEL_W;x++){
    float w=fsin(x*0.20f + t)*0.6f + fsin(x*0.07f - t*0.5f)*0.4f;
    int yc=PANEL_H/2 + (int)(w*(PANEL_H*0.36f));
    for(int dy=-1;dy<=1;dy++){ int y=yc+dy; if(y>=0&&y<PANEL_H)
      matrix->drawPixel(x,y,hsv565(hue,200,(uint8_t)((dy==0?235:80)*amp))); }
    int yr=PANEL_H-1-yc; if(yr>=0&&yr<PANEL_H) matrix->drawPixel(x,yr,hsv565(hue,170,(uint8_t)(36*amp)));
  }
}
// TRON : tunnel — anneaux neon qui filent depuis le centre.
static void vjTunnel(uint8_t hue, float amp){
  float t=frame*0.12f; float cx=(PANEL_W-1)*0.5f, cy=(PANEL_H-1)*0.5f;
  for(int y=0;y<PANEL_H;y++) for(int x=0;x<PANEL_W;x++){
    float dx=x-cx, dy=y-cy; float d=sqrtf(dx*dx+dy*dy);
    float v=fsin(d*0.5f - t); float n=(v+1.0f)*0.5f; uint8_t val=(uint8_t)(n*n*205);
    if(val>12) matrix->drawPixel(x,y,hsv565(hue,220,(uint8_t)(val*amp)));
  }
}
// TRON (demo proche du jeu) : DEUX motos-lumiere (jamais plus, comme la partie),
// chacune SA couleur (vert J1, cyan J2). Elles avancent en laissant une trainee
// neon qui fond ; chaque tete est une PARTICULE vive sur son trait. Boucle.
static void vjTronDemo(){
  static const int MAXC=2, DX[4]={1,0,-1,0}, DY[4]={0,1,0,-1};
  static bool init=false; static float cX[MAXC],cY[MAXC]; static int cD[MAXC]; static uint8_t cHue[MAXC];
  static int nAct=0; static uint8_t glow[PANEL_W*PANEL_H], ghue[PANEL_W*PANEL_H];
  static uint32_t cycleStart=0;
  uint32_t now=millis();
  if(!init){ init=true; memset(glow,0,sizeof(glow)); nAct=0; cycleStart=0; }
  if(nAct==0 || now-cycleStart>28000){                 // (re)depart : 2 motos, trainees effacees
    memset(glow,0,sizeof(glow)); nAct=2; cycleStart=now;
    for(int i=0;i<MAXC;i++){ cX[i]=random(8,PANEL_W-8); cY[i]=random(8,PANEL_H-8);
      cD[i]=random(4); cHue[i]= (i==0)?HUE1 : HUE2; }
  }
  for(int i=0;i<PANEL_W*PANEL_H;i++){ if(glow[i]>3) glow[i]-=3; else glow[i]=0; }  // fondu neon
  for(int i=0;i<nAct;i++){
    if(random(100)<6) cD[i]=(cD[i]+(random(2)?1:3))&3;       // virage occasionnel
    int nx=(int)cX[i]+DX[cD[i]], ny=(int)cY[i]+DY[cD[i]];
    if(nx<0||nx>=PANEL_W){ cD[i]=(cD[i]+2)&3; nx=(int)cX[i]+DX[cD[i]]; }
    if(ny<0||ny>=PANEL_H){ cD[i]=(cD[i]+2)&3; ny=(int)cY[i]+DY[cD[i]]; }
    cX[i]=nx; cY[i]=ny; int idx=ny*PANEL_W+nx; glow[idx]=255; ghue[idx]=cHue[i];
  }
  for(int y=0;y<PANEL_H;y++) for(int x=0;x<PANEL_W;x++){ int idx=y*PANEL_W+x; uint8_t g=glow[idx];
    if(g) matrix->drawPixel(x,y,hsv565(ghue[idx],200,g)); }               // trainees
  for(int i=0;i<nAct;i++){ int x=(int)cX[i],y=(int)cY[i];                 // tetes = particules vives
    for(int dy=-1;dy<=1;dy++)for(int dx=-1;dx<=1;dx++){ if(!dx&&!dy)continue; int xx=x+dx,yy=y+dy;
      if(xx>=0&&xx<PANEL_W&&yy>=0&&yy<PANEL_H) matrix->drawPixel(xx,yy,hsv565(cHue[i],180,110)); }
    if(x>=0&&x<PANEL_W&&y>=0&&y<PANEL_H) matrix->drawPixel(x,y,COL_CORE); }
}
// PUISSANCE 4 : POINTS en circulation H/V avec ALLER-RETOUR — des points vifs a
// trainee vont-et-viennent le long de RANGEES (gauche-droite) et de COLONNES
// (haut-bas), au-dessus d'un semis fixe discret. Teinte violette.
// amp (0..1) : 1.0 = ecran d'accueil ; ~0.5 = fond in-game (meme design, plus discret).
static void vjPointsHV(uint8_t hue, float amp){
  float t=frame*0.05f;
  uint16_t core = amp>=0.99f ? COL_CORE : hsv565(hue,120,(uint8_t)(255*amp));
  for(int y=6;y<PANEL_H;y+=10) for(int x=6;x<PANEL_W;x+=12) matrix->drawPixel(x,y,hsv565(hue,150,(uint8_t)(28*amp)));
  static const int hrow[4]={10,26,40,54};                    // rangees : aller-retour gauche-droite
  for(int i=0;i<4;i++){ int y=hrow[i]; if(y>=PANEL_H) continue;
    float ph=t*(0.8f+0.15f*i)+i*1.3f; float xf=(PANEL_W-2)*(0.5f+0.5f*sinf(ph));
    int dir=(cosf(ph)>=0)?1:-1;
    for(int k=6;k>=0;k--){ int x=(int)xf-dir*k; if(x<0||x>=PANEL_W)continue;
      matrix->drawPixel(x,y,hsv565(hue,210,(uint8_t)(230*(1.0f-(float)k/7.0f)*amp))); }
    matrix->drawPixel((int)xf,y,core); }
  static const int vcol[5]={12,40,64,88,112};                // colonnes : aller-retour haut-bas
  for(int i=0;i<5;i++){ int x=vcol[i]; if(x>=PANEL_W) continue;
    float ph=t*(0.7f+0.15f*i)+i*0.9f+2.0f; float yf=(PANEL_H-2)*(0.5f+0.5f*sinf(ph));
    int dir=(cosf(ph)>=0)?1:-1;
    for(int k=6;k>=0;k--){ int y=(int)yf-dir*k; if(y<0||y>=PANEL_H)continue;
      matrix->drawPixel(x,y,hsv565(hue,210,(uint8_t)(230*(1.0f-(float)k/7.0f)*amp))); }
    matrix->drawPixel(x,(int)yf,core); }
}

// DUEL (demo proche du jeu) : deux JOUEURS empilent leurs plateformes (barres)
// qui avancent l'une vers l'autre depuis leur bord, chacun dans SA couleur. Le
// tas grandit puis repart, en boucle -> on lit tout de suite le principe du jeu.
static void vjDuelDemo(){
  const int CW=6;                                       // largeur d'une barre
  uint32_t cyc=frame/640, into=frame%640;
  int n=(int)(into/30); if(n>9) n=9;                    // barres posees jusqu'ici (0..9)
  float fade=1.0f;
  if(into<30) fade=into/30.0f; else if(into>600) fade=(640-into)/40.0f;
  for(int s=0;s<2;s++){
    uint8_t hue = s? HUE2 : HUE1;
    for(int k=0;k<n;k++){
      int hgt = 16 + (int)(((cyc*131u + (uint32_t)s*53u + (uint32_t)k*29u)*2654435761u) >> 28) % 20;
      int x0  = s? PANEL_W-1-(k+1)*CW : k*CW+1;
      int y0  = (PANEL_H-hgt)/2;
      float f = (0.5f + 0.5f*(float)k/(n>0?n:1)) * fade;
      for(int x=x0;x<x0+CW-1;x++) for(int y=y0;y<y0+hgt;y++){
        if(x<0||x>=PANEL_W) continue;
        bool edge = (x==x0||x==x0+CW-2||y==y0||y==y0+hgt-1);
        matrix->drawPixel(x,y, hsv565(hue,220,(uint8_t)((edge?235.0f:70.0f)*f)));
      }
    }
  }
}
static void attractDuel(){  matrix->clearScreen(); vjDuelDemo();        drawCornerTitle("DUEL", 30);          }  // demo empilage
static void attractPong(){  matrix->clearScreen(); vjOscillo(150,1.0f); drawCornerTitle("MATRICE PONG", 150); }  // cyan
static void attractTron(){  matrix->clearScreen(); vjTronDemo();        drawCornerTitle("TRON", 150);         }  // motos-lumiere
static void attractPuiss(){ matrix->clearScreen(); vjPointsHV(200,1.0f); drawCornerTitle("PUISSANCE 4", 200);  }  // violet

// ─── Manette sans fil ESP-NOW (protocole T_manette, pins 14/25/27/26) ────────
// Meme protocole que ESP-matrix-T/T_manette : InputPacket, MAGIC "TG", canal 1.
//   bitmap 'buttons' : bit0=J1-A  bit1=J1-B  bit2=J2-A  bit3=J2-B  bit4=SELECTEUR.
// Chaque joueur joue sur SON cote : J1-A/J1-B a gauche, J2-A/J2-B a droite.
// (Les ecrans de selection sont desormais les attract animes par jeu, plus haut.)

// ─── Celebration de fin : on GARDE la derniere image du jeu et on souligne le
//     gagnant (feux d'artifice dans sa couleur + nom souligne, pulsant). ───────
struct VPart{ float x,y,vx,vy; int life; uint8_t side; bool alive; };
#define VP_MAX 90
VPart vparts[VP_MAX];
int victSide=0; uint32_t victStart=0;
volatile uint8_t stateEvent=0;                         // ++ a chaque victoire -> flash cote matrice controle
static void startVictory(int side){                    // appele a chaque passage en fin de jeu
  victSide=side; victStart=frame;
  overUntil=frame+OVER_LOCK_FRAMES;                    // entrees gelees : on celebre d'abord
  stateEvent++;                                        // signale l'evenement aux panneaux de controle
  for(int i=0;i<VP_MAX;i++) vparts[i].alive=false;
}
static void vSpawn(float x,float y,uint8_t side){
  for(int k=0;k<12;k++) for(int i=0;i<VP_MAX;i++) if(!vparts[i].alive){
    float a=random(0,628)/100.0f, sp=0.4f+random(0,140)/100.0f;
    vparts[i]={ x, y, cosf(a)*sp, sinf(a)*sp, 16+(int)random(0,16), side, true }; break; }
}
// Logo "40 ANS / eps" repris de drawLogoOverlay, SANS la ligne 1986-2026 : elle
// laisse la place a la ligne de choix, tout en bas de l'ecran de fin.
static void drawLogoEnd(float a){
  if(a<=0.02f) return;
  uint8_t w=(uint8_t)(235*a); uint16_t c=matrix->color565(w,w,w);
  matrix->setTextColor(c);
  matrix->setTextSize(3); matrix->setCursor(3,10);  matrix->print("40");
  matrix->setTextSize(2); matrix->setCursor(4,36);  matrix->print("ANS");
  matrix->setTextSize(2); matrix->setCursor(78,19); matrix->print("eps");
  for(int x=72;x<=118;x++){ float t=(x-72)/46.0f;
    int y=16-(int)lroundf(8.0f*sinf(t*3.14159f)); matrix->drawPixel(x,y,c); }
  matrix->drawPixel(118,14,c); matrix->drawPixel(118,18,c); matrix->drawPixel(116,17,c);
}
// ECRAN DE FIN (apres la temporisation) : le LOGO au centre, le gagnant rappele
// en haut, et EN BAS le choix qui alterne -- rejouer ou sortir. Tant qu'il n'est
// pas affiche, aucun appui n'est pris : on ne relance pas une partie par reflexe.
static void drawEndScreen(){
  matrix->clearScreen();
  uint32_t t = frame - overUntil;                      // 0 au deverrouillage
  float a = (t<30)? t/30.0f : 1.0f;                    // apparition en fondu
  drawLogoEnd(a*0.55f);                                // LOGO au centre
  matrix->setTextSize(1);
  const char* w = (victSide==1)?"J1 GAGNE":((victSide==2)?"J2 GAGNE":"EGALITE");
  uint16_t wc = victSide==1? hsv565(HUE1,220,(uint8_t)(235*a))
              : victSide==2? hsv565(HUE2,220,(uint8_t)(235*a))
                           : matrix->color565((uint8_t)(165*a),(uint8_t)(165*a),(uint8_t)(175*a));
  matrix->setTextColor(wc);
  matrix->setCursor((PANEL_W-(int)strlen(w)*6)/2,0); matrix->print(w);
  // Une seule ligne en bas, qui alterne toutes les ~1,6 s entre les deux choix.
  bool second = ((t/80) & 1);
  const char* c = second? "MILIEU : SORTIR" : "JOUEUR : REJOUER";
  float pl = 0.60f+0.40f*fsin(frame*0.16f);
  matrix->setTextColor(second? hsv565(40,200,(uint8_t)(235*a*pl))
                             : hsv565(96,190,(uint8_t)(235*a*pl)));
  matrix->setCursor((PANEL_W-(int)strlen(c)*6)/2, PANEL_H-8); matrix->print(c);
  drawRadioDebug();
}
static void drawVictory(){
  // Temporisation ecoulee -> on remplace la celebration par l'ecran de choix.
  if(!overLocked()){ drawEndScreen(); return; }
  // gerbes periodiques dans la couleur du gagnant
  if(victSide!=0 && ((frame-victStart)%16==0))
    vSpawn(8+random(0,PANEL_W-16), 5+random(0,PANEL_H/2), (uint8_t)victSide);
  for(int i=0;i<VP_MAX;i++){ VPart&p=vparts[i]; if(!p.alive) continue;
    p.x+=p.vx; p.y+=p.vy; p.vy+=0.05f; if(--p.life<=0){ p.alive=false; continue; }
    int x=(int)p.x,y=(int)p.y; if(x<0||x>=PANEL_W||y<0||y>=PANEL_H) continue;
    uint8_t v=(uint8_t)(p.life*8); if(v>240)v=240;
    matrix->drawPixel(x,y, p.side==1?hsv565(HUE1,200,v):hsv565(HUE2,200,v)); }
  // ── LE GAGNANT, IDENTIFIABLE D'UN COUP D'OEIL ────────────────────────────
  //  Sa MOITIE d'ecran s'allume dans sa couleur (degrade depuis SON bord), des
  //  chevrons pointent vers lui, et son nom est ecrit en GRAND. Meme de loin et
  //  sans connaitre le jeu, on voit tout de suite quel cote a gagne.
  if(victSide!=0){
    float pl=0.55f+0.45f*sinf(frame*0.26f);
    uint8_t hue = (victSide==1)?HUE1:HUE2;
    uint16_t col = hsv565(hue,220,(uint8_t)(255*pl));
    const int GW=PANEL_W/3;
    for(int i=0;i<GW;i++){                                        // embrasement de son cote
      float f=(1.0f-(float)i/GW); f=f*f;
      uint8_t v=(uint8_t)(120*f*pl); if(v<4) continue;
      int x=(victSide==1)? i : PANEL_W-1-i;
      matrix->drawFastVLine(x,0,PANEL_H, hsv565(hue,200,v));
    }
    for(int k=0;k<3;k++){                                         // chevrons vers le gagnant
      int bx = (victSide==1)? (6+k*5) : (PANEL_W-7-k*5);
      int dir= (victSide==1)? -1 : 1;
      uint8_t v=(uint8_t)(255*pl*(1.0f-k*0.25f));
      for(int j=0;j<5;j++){
        matrix->drawPixel(bx+dir*j, PANEL_H/2-j, hsv565(hue,180,v));
        matrix->drawPixel(bx+dir*j, PANEL_H/2+j, hsv565(hue,180,v));
      }
    }
    const char* t = (victSide==1)?"J1":"J2";                      // nom en GRAND
    matrix->setTextSize(3);
    int w=(int)strlen(t)*18, x=(PANEL_W-w)/2;
    matrix->setTextColor(col); matrix->setCursor(x, PANEL_H/2-16); matrix->print(t);
    matrix->setTextSize(1);
    const char* g="GAGNE"; int gw=(int)strlen(g)*6;
    matrix->setCursor((PANEL_W-gw)/2, PANEL_H/2+10); matrix->print(g);
    for(int i=0;i<gw;i++) matrix->drawPixel((PANEL_W-gw)/2+i, PANEL_H/2+19, col);
  } else {
    matrix->setTextSize(1);
    matrix->setTextColor(matrix->color565(160,160,170));
    const char* t="EGALITE"; int w=(int)strlen(t)*6;
    matrix->setCursor((PANEL_W-w)/2, PANEL_H/2-4); matrix->print(t);
  }
}

#define PROTO_MAGIC   0x5447    // "TG" (T Game)
#define PROTO_VER     3
#define RADIO_CHANNEL 1         // DOIT etre identique a T_manette.ino
#define REMOTE_BIT_P1 2         // bouton GAUCHE (GPIO27) -> Joueur 1
#define REMOTE_BIT_P2 3         // bouton DROITE (GPIO26) -> Joueur 2
#define RADIO_DEBUG   0         // 1 = temoin radio en haut de l'ecran (diagnostic manette)

typedef struct __attribute__((packed)) {
  uint16_t magic; uint8_t ver; uint8_t type; uint32_t seq; uint8_t buttons;
} CtrlPacket;

// ─── ETAT DE JEU diffuse (type=2) -> matrice controle (ESP-matrix-controle) ───
//  Meme famille "TG" (magic 0x5447, canal 1). On diffuse ~25 fois/s l'ETAT du
//  jeu (jeu courant, phase, teintes joueurs, gagnant, un compteur d'evenements
//  pour les flashs de victoire, et le numero de frame pour synchroniser la
//  respiration des 4 panneaux). Emission SEULE : les autres duels/manettes
//  filtrent type!=1 et l'ignorent.
typedef struct __attribute__((packed)) {
  uint16_t magic;    // 0x5447
  uint8_t  ver;      // PROTO_VER
  uint8_t  type;     // 2 = etat de jeu
  uint32_t frame;    // compteur de frame (respiration synchronisee)
  uint8_t  game;     // index de jeu (G_DUEL..G_INVADERS)
  uint8_t  phase;    // 0 veille, 1 attract/intro, 2 jeu, 3 fin
  uint8_t  hue1;     // teinte joueur 1
  uint8_t  hue2;     // teinte joueur 2
  uint8_t  winner;   // 0 aucun / 1 J1 / 2 J2
  uint8_t  event;    // compteur d'evenements (victoire) -> declenche un flash
} StatePacket;
static uint8_t  BCAST_ADDR[6] = { 0xFF,0xFF,0xFF,0xFF,0xFF,0xFF };

#if ESP_ARDUINO_VERSION_MAJOR >= 3
void onRemoteRecv(const esp_now_recv_info_t*, const uint8_t* data, int len){
#else
void onRemoteRecv(const uint8_t*, const uint8_t* data, int len){
#endif
  if(len < (int)sizeof(CtrlPacket)) return;
  CtrlPacket p; memcpy(&p, data, sizeof(p));
  if(p.magic!=PROTO_MAGIC || p.ver!=PROTO_VER || p.type!=1) return;
  portENTER_CRITICAL(&remoteMux);
  if(p.seq > remoteSeq || (remoteSeq - p.seq) > 1000){
    remoteSeq = p.seq; remoteButtons = p.buttons; remoteAtMs = millis();
  }
  portEXIT_CRITICAL(&remoteMux);
}
void remoteInit(){
  WiFi.mode(WIFI_STA); WiFi.disconnect();
  esp_wifi_set_ps(WIFI_PS_NONE);
  esp_wifi_set_channel(RADIO_CHANNEL, WIFI_SECOND_CHAN_NONE);
  if(esp_now_init()!=ESP_OK){ Serial.println("[RADIO] ESP-NOW init KO - boutons cables seuls"); return; }
  esp_now_register_recv_cb(onRemoteRecv);
  // Peer broadcast pour DIFFUSER l'etat de jeu (type=2) aux matrices de controle.
  esp_now_peer_info_t peer = {};
  memcpy(peer.peer_addr, BCAST_ADDR, 6);
  peer.channel = RADIO_CHANNEL; peer.encrypt = false;
  esp_now_add_peer(&peer);
  Serial.printf("[RADIO] a l'ecoute canal %d, MAC %s (etat diffuse type=2)\n", RADIO_CHANNEL, WiFi.macAddress().c_str());
}

// Phase du jeu courant : 0 veille, 1 attract/intro, 2 jeu, 3 fin.
static uint8_t curPhase(){
  if(idle) return 0;
  if(introActive()) return 1;
  switch(game){
    case G_DUEL:     return mode  ==PLAY   ?2:(mode  ==OVER  ?3:1);
    case G_PONG:     return pmode ==P_PLAY ?2:(pmode ==P_OVER?3:1);
    case G_TRON:     return tmode ==T_PLAY ?2:(tmode ==T_OVER?3:1);
    case G_PUISS:    return cmode ==C_PLAY ?2:(cmode ==C_OVER?3:1);
    case G_CIRCUIT:  return fmode ==F_PLAY ?2:(fmode ==F_OVER?3:1);
    case G_LETTRES:  return lmode ==L_PLAY ?2:(lmode ==L_OVER?3:1);
    case G_OISEAU:   return omode ==O_PLAY ?2:(omode ==O_OVER?3:1);
    case G_PLATFORM: return plmode==PL_PLAY?2:(plmode==PL_OVER?3:1);
    case G_INVADERS: return imode ==I_PLAY ?2:(imode ==I_OVER?3:1);
  }
  return 1;
}
// Gagnant du jeu courant (0/1/2). Utile pour teinter le flash de fin.
static uint8_t curWinner(){
  switch(game){
    case G_DUEL:     return winner;
    case G_PONG:     return pwinner;
    case G_TRON:     return tronWinner;
    case G_PUISS:    return p4winner;
    case G_CIRCUIT:  return fwinner;
    case G_LETTRES:  return lwinner;
    case G_OISEAU:   return owinner;
    case G_PLATFORM: return plWinner;
    case G_INVADERS: return invWinner;
  }
  return 0;
}
// Diffuse l'etat courant. Appele ~1 frame sur 2 (25 Hz) depuis loop().
static void sendState(){
  StatePacket s;
  s.magic=PROTO_MAGIC; s.ver=PROTO_VER; s.type=2;
  s.frame=frame; s.game=(uint8_t)game; s.phase=curPhase();
  s.hue1=HUE1; s.hue2=HUE2; s.winner=curWinner(); s.event=stateEvent;
  esp_now_send(BCAST_ADDR, (uint8_t*)&s, sizeof(s));
}
static bool remoteBit(uint8_t bit){
  uint8_t b; portENTER_CRITICAL(&remoteMux); b=remoteButtons; portEXIT_CRITICAL(&remoteMux);
  return (b>>bit)&1;
}

// ─── PROTOCOLE H : sequenceur de l'experience guidee ─────────────────────────
//  Inclus ICI (et pas en tete) pour disposer de matrix/hsv565/fsin/startPlay/
//  curPhase/curWinner/bEdge/BCAST_ADDR : tout est defini au-dessus.
#if PROTOCOLE_H
#include "protocole_h.h"
#endif

// ─── Boutons : lit les 4 bits joueurs + le bit4 SELECTEUR, niveaux + fronts ───
//   J1-A/J2-A acceptent aussi les boutons cables PIN_P1/PIN_P2 en secours.
//   bit4 = bouton du MILIEU du pad = SELECTEUR (changer de jeu en attente).
bool bPrev[4] = {false,false,false,false};
static void pollButtons(){
  uint8_t rb; portENTER_CRITICAL(&remoteMux); rb=remoteButtons; portEXIT_CRITICAL(&remoteMux);
  bLevel[B_J1A] = ((rb>>0)&1) || (digitalRead(PIN_P1)==LOW);   // secours cable J1
  bLevel[B_J1B] =  (rb>>1)&1;
  bLevel[B_J2A] = ((rb>>2)&1) || (digitalRead(PIN_P2)==LOW);   // secours cable J2
  bLevel[B_J2B] =  (rb>>3)&1;
  for(int i=0;i<4;i++){ bEdge[i] = bLevel[i] && !bPrev[i]; bPrev[i]=bLevel[i]; }
  selLevel = (rb>>4)&1; selEdge = selLevel && !selPrev; selPrev = selLevel;

  bool any = anyPlayerEdge()||selEdge;
  bool wasIdle = idlePrev;
  if(any) lastInput = frame;

#if PROTOCOLE_H
  // La veille, le menu et l'enchainement sont geres par le PROTOCOLE H.
  idle = idlePrev = false;                      // curPhase() ne doit plus voir "veille"
  phInput();
  // Pendant un test moteur, les entrees vont AUSSI au jeu (sauf une fois fini :
  // sinon attractPick() relancerait une partie sur le meme appui).
  if(phStep==PH_GAME && curPhase()!=3) routeInput();
  return;
#endif

  bool nowIdle = (frame - lastInput) > IDLE_FRAMES;
  if(nowIdle && !idle) startGame(game);         // en entrant en veille : prepare l'attract
  idle = nowIdle; idlePrev = nowIdle;
  if(idle) return;                              // en veille : aucune action de jeu
  if(wasIdle && any){                           // 1er appui : on agit sur le jeu MONTRE en demo
    if(anyPlayerEdge()) startPlay(gDemoGame);  // bouton joueur -> lance le jeu affiche
    else startGame(gDemoGame);                  // selecteur -> ecran d'accueil du jeu affiche (re-affiche l'accroche)
    return;
  }
  routeInput();
}

// ═════════════════════════════════════════════════════════════════════════════
void setup(){
  Serial.begin(115200); delay(200);
  Serial.printf("MATRICE DUEL - %dx%d (%d dalles)\n", PANEL_W, PANEL_H, PANEL_CHAIN);

  pinMode(PIN_P1, INPUT_PULLUP);
  pinMode(PIN_P2, INPUT_PULLUP);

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
  cfg.double_buff = true;
  matrix = new MatrixPanel_I2S_DMA(cfg);
  matrix->begin();
  matrix->setBrightness8(GLOBAL_BRIGHTNESS);
  matrix->clearScreen();

  COL_SHOT  = matrix->color565(255,242,168);   // jaune pale (particule)
  COL_ERODE = matrix->color565(255, 77, 94);    // rouge (erosion)
  COL_CORE  = matrix->color565(255,255,255);
  COL_SEP   = matrix->color565( 12, 12, 22);

  randomSeed(esp_random());
  fxSeed();
  initSinTable();                              // table sinus pour les ecrans VJ

  // Radio en dernier : elle s'ajoute a un affichage deja stable.
  remoteInit();

#if PROTOCOLE_H
  phSetup();                                   // charge la LISTE DE SURVEILLANCE (NVS)
  Serial.println("[PROTOCOLE H] actif - experience guidee");
#endif
}

// Rendu d'UNE frame du jeu courant. Extrait de loop() pour etre appelable aussi
// par le PROTOCOLE H, qui dessine tout le reste (questions, verdict...) lui-meme.
static void drawGameFrame(){
  switch(game){
    // En fin de jeu (OVER) : on RE-DESSINE la derniere image du jeu (figee) puis
    // on superpose la celebration du gagnant (drawVictory).
    case G_DUEL:
      if(mode==PLAY){ update(); drawScene(); }
      else if(mode==ATTRACT) attractDuel();
      else { drawScene(); drawVictory(); }
      break;
    case G_PONG:
      if(pmode==P_PLAY){ pongUpdate(); pongDraw(); }
      else if(pmode==P_ATTRACT) attractPong();
      else { pongDraw(); drawVictory(); }
      break;
    case G_TRON:
      if(tmode==T_PLAY){ tronUpdate(); tronDraw(); }
      else if(tmode==T_ATTRACT) attractTron();
      else if(tmode==T_ROUND){ tronDraw(); tronRoundBanner();
                               if(frame>=tRoundUntil) tronRound(); }
      else { tronDraw(); drawVictory(); }
      break;
    case G_PUISS:
      if(cmode==C_PLAY){ puissUpdate(); puissDraw(); }
      else if(cmode==C_ATTRACT) attractPuiss();
      else { puissDraw(); drawVictory(); }
      break;
    case G_CIRCUIT:
      if(fmode==F_PLAY){ circUpdate(); circDraw(); }
      else if(fmode==F_ATTRACT) attractCircuit();
      else { circDraw(); drawVictory(); }
      break;
    case G_LETTRES:
      if(lmode==L_PLAY){ letUpdate(); letDraw(); }
      else if(lmode==L_ATTRACT) attractLettres();
      else { letDraw(); drawVictory(); }
      break;
    case G_OISEAU:
      if(omode==O_PLAY){ oisUpdate(); oisDraw(); }
      else if(omode==O_ATTRACT) attractOiseau();
      else { oisDraw(); drawVictory(); }
      break;
    case G_PLATFORM:
      if(plmode==PL_PLAY){ plUpdate(); plDraw(); }
      else if(plmode==PL_ATTRACT) attractPlatform();
      else { plDraw(); drawVictory(); }
      break;
    case G_INVADERS:
      if(imode==I_PLAY){ invUpdate(); invDraw(); }
      else if(imode==I_ATTRACT) attractInvaders();
      else { invDraw(); drawVictory(); }
      break;
  }
}

void loop(){
  static uint32_t last=0;
  const uint32_t FRAME_MS = 20;               // ~50 img/s
  uint32_t now = millis();
  pollButtons();
  if(now - last < FRAME_MS){ delay(1); return; }
  last = now; frame++;

#if PROTOCOLE_H
  // phDraw() rend tous les blocs SAUF le test moteur, ou il rend false : c'est
  // alors le jeu qui dessine, et phAfterGame() ajoute l'overlay + detecte la fin.
  if(phDraw()){ /* le protocole a dessine la frame */ }
  else if(introActive()){ drawPadHelp(); }             // mode d'emploi avant le jeu
  else { drawGameFrame(); phAfterGame(); }
#else
  if(idle){ drawScreensaver(); }                       // veille decorative
  else if(introActive()){ drawPadHelp(); }             // mode d'emploi au debut de chaque jeu
  else drawGameFrame();
#endif

  matrix->flipDMABuffer();                             // flip unique par frame
  if((frame & 1)==0) sendState();                      // ~25 Hz : etat -> matrices de controle
#if PROTOCOLE_H
  phSendSlots();                                       // texte des satellites + LED du pad
#endif
}
