/*
 * MATRICE SHOOTER — 64x128 LED Matrix (ESP32-S3 + HUB75, 2x panneaux 64x64 empilés)
 * Portage du prototype web (matrice-shooter). Cœur du jeu :
 *   - Avatar "effectif" (= vie ET puissance de feu) piloté au POTENTIOMÈTRE (gauche/droite)
 *   - Tir automatique soutenu ; la VITESSE puis le NOMBRE de tirs se gagnent en cassant des bonus
 *   - Ennemis : fantassins, brutes, MURS (barres) et CUBES (blocs) à PV partagé, qui bloquent les tirs
 *   - Enchaînement : paquet derrière une barre, puis paquet / barre / paquet / plus grosse barre...
 *   - Ligne de défense : franchie, l'ennemi quitte sa colonne et vient au contact = -1 effectif
 *   - Bonus = barrières à casser (vert +vie, or +vitesse, cyan +nombre de tirs)
 *   - Flux d'ennemis INDEXÉ sur la puissance prise, progressif
 *
 * Librairie : ESP32-HUB75-MatrixPanel-I2S-DMA (comme les autres sketches matrice du repo)
 *
 * CÂBLAGE
 *   - Potentiomètre : broche centrale -> POT_PIN (doit être une entrée ADC1 = GPIO1..10 LIBRE,
 *     non utilisée par le panneau ni par E=GPIO1). Ajustez POT_PIN si l'axe ne réagit pas.
 *     Les deux autres pattes du pot -> 3V3 et GND.
 *   - Bouton START/REJOUER : une patte sur GND, l'autre sur BTN_START (INPUT_PULLUP).
 */

#include <Arduino.h>
#include <ESP32-HUB75-MatrixPanel-I2S-DMA.h>
#include <ESP32-HUB75-VirtualMatrixPanel_T.hpp>

// ─── Affichage 64x128 (2 panneaux 64x64 EMPILÉS verticalement) ───────────────
#define PANEL_RES_X 64
#define PANEL_RES_Y 64
#define VDISP_ROWS  2                    // 2 panneaux en hauteur
#define VDISP_COLS  1                    // 1 panneau en largeur
#define PANEL_CHAIN (VDISP_ROWS*VDISP_COLS)
#define CHAIN_T     CHAIN_TOP_RIGHT_DOWN // si l'image est coupée/inversée : essayez CHAIN_TOP_LEFT_DOWN, etc.
#define VW 64                            // largeur virtuelle
#define VH 128                           // hauteur virtuelle

// ─── Broches d'entrée (à adapter à votre câblage) ────────────────────────────
#define POT_PIN    8     // potentiomètre : ADC1 (GPIO1..10) LIBRE. Essayez 8, 9, 10, 3...
#define BTN_START  32    // bouton start/rejouer (INPUT_PULLUP)

// ─── Grille logique (cellules de CELL px) ────────────────────────────────────
#define CELL   4
#define COLS   16                 // 16*4 = 64 (largeur)
#define ROWS   32                 // 32*4 = 128 (hauteur)
#define LANES  4
#define LANEW  (COLS/LANES)       // 4 colonnes par allée
#define BREACH (ROWS-5)           // ligne de défense basse
#define HDR_Y  0                  // rangée 0 = afficheurs cumulés ; les cibles démarrent à y=1

// ─── Cadences (frames, ~30 fps) ──────────────────────────────────────────────
#define FRAME_MS   33
#define FREED_FALL 8
#define TRANS_FR   0

// ─── Pools ───────────────────────────────────────────────────────────────────
#define MAXE   160
#define MAXBAR 28
#define MAXBUL 60
#define MAXEB  40

enum { T_NONE=0, T_ENEMY, T_BONUS };
enum { K_GRUNT=0, K_BRUTE, K_WALL, K_CUBE, K_TROOP, K_SPEED, K_SIZE };

struct Ent { uint8_t type, kind; int8_t x, y; int16_t hp, val, amt; int8_t bar; bool freed; uint8_t hit, dying; };
struct Bar { bool active; int16_t hp, maxhp; uint8_t kind; };
struct Bul { bool active; int8_t x, y; bool pierce; };
struct EB  { bool active; int8_t x, y; };

Ent E[MAXE];
Bar B[MAXBAR];
Bul BUL[MAXBUL];
EB  EBUL[MAXEB];

MatrixPanel_I2S_DMA *dma = nullptr;
VirtualMatrixPanel_T<CHAIN_T> *matrix = nullptr;   // canevas 64x128 : on dessine dessus

// Couleurs (après begin())
uint16_t C_BLACK, C_WHITE, C_ENEMY, C_STEEL, C_CUBE, C_TROOP, C_SPEED, C_SIZE, C_BULLET, C_EBUL, C_LASER, C_BREACH, C_AVA[4];

// ─── État ────────────────────────────────────────────────────────────────────
enum GState { MENU, PLAYING, OVER };
GState gstate = MENU;

int force, fireLevel, shotLevel, cannonX;
long score, best = 0;
int fireCd, fallCd, fall, bFallCd, bFall, ebFallCd, ebFall, freedCd, spawnCd, spawnEvery;
int level, enemyStep, breachFlash, grow, hurt;
unsigned long tick = 0, lastStart = 0, lastFrame = 0;
int potSmooth = 2048;

// staged fire : cadence par niveau de vitesse, motif par niveau de taille
const uint8_t FIRE_RATES[6] = {8, 7, 6, 5, 4, 3};
const uint8_t FIRE_MAX = 5, SHOT_MAX = 3;
inline int fireRate()   { return FIRE_RATES[min((int)FIRE_MAX, fireLevel)]; }
inline int shotPattern(){ return min((int)SHOT_MAX, shotLevel); } // 0 simple,1 double,2 large,3 laser

// ─── Utilitaires pool ────────────────────────────────────────────────────────
int newEnt() { for (int i=0;i<MAXE;i++) if (E[i].type==T_NONE) { memset(&E[i],0,sizeof(Ent)); E[i].bar=-1; return i; } return -1; }
int newBar(uint8_t kind,int total){ for(int i=0;i<MAXBAR;i++) if(!B[i].active){ B[i].active=true; B[i].hp=B[i].maxhp=total; B[i].kind=kind; return i; } return -1; }
void freeBarIfEmpty(int b){ if(b<0)return; for(int i=0;i<MAXE;i++) if(E[i].type!=T_NONE && E[i].bar==b) return; B[b].active=false; }
void addBul(int x,int y,bool pierce){ for(int i=0;i<MAXBUL;i++) if(!BUL[i].active){ BUL[i]={true,(int8_t)x,(int8_t)y,pierce}; return; } }
void addEB(int x,int y){ for(int i=0;i<MAXEB;i++) if(!EBUL[i].active){ EBUL[i]={true,(int8_t)x,(int8_t)y}; return; } }

inline int laneCol0(int i){ return i*LANEW; }
inline int laneOf(int x){ return x/LANEW; }

int powerIndex(){ return fireLevel + shotLevel + force/8; }

// ─── Création de cibles ──────────────────────────────────────────────────────
void addGrunt(int x,int y){ int i=newEnt(); if(i<0)return; E[i].type=T_ENEMY; E[i].kind=K_GRUNT; E[i].x=x; E[i].y=y; E[i].hp=1; E[i].val=1; }
void addBrute(int x,int y){ int i=newEnt(); if(i<0)return; int s=3+random(3+level/2)+powerIndex()/4; E[i].type=T_ENEMY; E[i].kind=K_BRUTE; E[i].x=x; E[i].y=y; E[i].hp=s; E[i].val=s; }

void spawnWall(int c0,int w,int total){
  int b=newBar(K_WALL,total); if(b<0)return;
  for(int k=0;k<w;k++){ int i=newEnt(); if(i<0)break; E[i].type=T_ENEMY; E[i].kind=K_WALL; E[i].x=c0+k; E[i].y=1; E[i].val=1; E[i].bar=b; }
}
void spawnBigWall(int c0,int w){ spawnWall(c0,w, w*(5+level/2+powerIndex()/2)); }
void spawnCube(int c0){
  int w=min(LANEW, 2+(int)random(2)), h=w, x0=c0+(LANEW-w)/2;
  int per=4+level/2+powerIndex()/3, b=newBar(K_CUBE, w*h*per); if(b<0)return;
  for(int dy=0;dy<h;dy++) for(int dx=0;dx<w;dx++){ int i=newEnt(); if(i<0)return; E[i].type=T_ENEMY; E[i].kind=K_CUBE; E[i].x=x0+dx; E[i].y=1+dy; E[i].val=1; E[i].bar=b; }
}
void spawnPack(int c0,int w,int depth,int y0){
  int bruteIdx = random(2)? random(w) : -1;
  for(int d=0;d<depth;d++) for(int k=0;k<w;k++){ if(k==bruteIdx && d==0) addBrute(c0+k,y0+d); else addGrunt(c0+k,y0+d); }
}
void addBonusSingle(int x){
  int i=newEnt(); if(i<0)return; long r=random(100);
  E[i].type=T_BONUS; E[i].x=x; E[i].y=1;
  if(r<60){ E[i].kind=K_TROOP; E[i].hp=1; E[i].amt=2+random(4); }
  else if(r<85){ E[i].kind=K_SPEED; E[i].hp=8+random(12); }
  else { E[i].kind=K_SIZE; E[i].hp=25+random(26); }
}
void addBonusBar(int c0,int w){
  long r=random(100); uint8_t kind = r<50?K_TROOP : (r<80?K_SPEED:K_SIZE);
  int per = kind==K_TROOP?2 : kind==K_SPEED?4 : 7;
  int amt = kind==K_TROOP? 3+(int)random(4) : 0;
  int b=newBar(kind, w*per); if(b<0)return;
  for(int k=0;k<w;k++){ int i=newEnt(); if(i<0)break; E[i].type=T_BONUS; E[i].kind=kind; E[i].x=c0+k; E[i].y=1; E[i].amt=amt; E[i].bar=b; }
}

// enchaînement chorégraphié dans une allée ennemie
void spawnEnemyContent(int li){
  enemyStep++;
  int c0=laneCol0(li), w=LANEW;
  int depth=min(6, 1 + enemyStep/4 + level/2 + powerIndex()/3);
  switch(enemyStep % 5){
    case 1: spawnWall(c0,w, w*(2+random(2)+level/3+powerIndex()/3)); spawnPack(c0,w,depth,2); break;
    case 2:
    case 3: spawnPack(c0,w,depth,1); break;
    case 4: spawnWall(c0,w, w*(2+random(2)+level/3+powerIndex()/3)); break;
    default: (random(2)? spawnCube(c0) : spawnBigWall(c0,w)); break;
  }
}

// une allée sur deux est bonus, l'autre ennemie
bool laneIsBonus(int li){ return (li % 2)==0; }
void spawn(){
  int li = random(LANES);
  if(force<10 && random(100)<60){ for(int t=0;t<LANES;t++) if(laneIsBonus(t)){ li=t; break; } } // début : favorise bonus
  int c0=laneCol0(li), w=LANEW;
  if(laneIsBonus(li)){ if(random(100)<40) addBonusBar(c0,w); else addBonusSingle(c0+random(w)); }
  else spawnEnemyContent(li);
}

// ─── Effets ──────────────────────────────────────────────────────────────────
void gainForce(int n){ force+=n; score+=n*2; if(grow<14) grow=10; }
void impact(){ force-=1; hurt=12; if(force<=0){ force=0; gstate=OVER; if(score>best) best=score; } }
void applyBonusReward(int idx){
  Ent &t=E[idx];
  if(t.kind==K_TROOP) gainForce(t.amt);
  else if(t.kind==K_SPEED){ if(fireLevel<FIRE_MAX) fireLevel++; grow=10; }
  else { if(shotLevel<SHOT_MAX) shotLevel++; grow=10; }
}

// ─── Reset ───────────────────────────────────────────────────────────────────
void resetGame(){
  for(int i=0;i<MAXE;i++) E[i].type=T_NONE;
  for(int i=0;i<MAXBAR;i++) B[i].active=false;
  for(int i=0;i<MAXBUL;i++) BUL[i].active=false;
  for(int i=0;i<MAXEB;i++) EBUL[i].active=false;
  force=5; fireLevel=0; shotLevel=0; cannonX=COLS/2; score=0;
  fireCd=0; fall=16; fallCd=16; bFall=6; bFallCd=6; ebFall=4; ebFallCd=4; freedCd=FREED_FALL;
  spawnEvery=18; spawnCd=10; level=1; enemyStep=0; breachFlash=0; grow=0; hurt=0; tick=0;
}

// ─── Avatar (taille selon effectif) ──────────────────────────────────────────
int avatarRows(){ if(force>=45)return 4; if(force>=30)return 3; if(force>=10)return 2; return 1; }
int avatarColorIdx(){ return min((int)SHOT_MAX, shotLevel); }

// ─── Boucle de jeu ───────────────────────────────────────────────────────────
void readPot(){
  int raw = analogRead(POT_PIN);            // 0..4095 (ESP32-S3, 12 bits)
  potSmooth = (potSmooth*3 + raw) / 4;      // lissage
  int c = (int)((long)potSmooth * COLS / 4096);
  if(c<0)c=0; if(c>COLS-1)c=COLS-1;
  cannonX = c;
}

void fire(){
  int apex = ROWS - avatarRows();
  int y = apex - 1; if(y<0) return;
  int x = cannonX;
  switch(shotPattern()){
    case 0: addBul(x,y,false); break;
    case 1: addBul(x,y,false); addBul(x,y,false); break;
    case 2: if(x-1>=0)addBul(x-1,y,false); addBul(x,y,false); if(x+1<COLS)addBul(x+1,y,false); break;
    default: if(x-1>=0)addBul(x-1,y,true); addBul(x,y,true); if(x+1<COLS)addBul(x+1,y,true); break;
  }
}

void step(){
  tick++;
  int rows=avatarRows(), bottom=ROWS-rows;
  bool inAva[COLS]; for(int i=0;i<COLS;i++) inAva[i]=false;
  for(int dx=-(rows-1);dx<=(rows-1);dx++){ int x=cannonX+dx; if(x>=0&&x<COLS) inAva[x]=true; }

  if(grow>0) grow--;
  if(hurt>0) hurt--;
  if(breachFlash>0) breachFlash--;

  if(--fireCd<=0){ fire(); fireCd=fireRate(); }
  // balles montent
  for(int i=0;i<MAXBUL;i++) if(BUL[i].active){ BUL[i].y--; if(BUL[i].y<0) BUL[i].active=false; }

  if(--spawnCd<=0){ spawn(); spawnCd=spawnEvery; }

  // chute des ennemis (hors libérés) ; murs/cubes tout droit
  if(--fallCd<=0){
    fallCd=fall;
    for(int i=0;i<MAXE;i++){ Ent &t=E[i];
      if(t.type!=T_ENEMY||t.dying||t.freed) continue;
      t.y++;
      if(t.kind==K_WALL||t.kind==K_CUBE){ if(t.y>=bottom){ if(inAva[t.x]) impact(); int b=t.bar; t.type=T_NONE; freeBarIfEmpty(b); } continue; }
      if(random(100)<10) addEB(t.x,t.y+1);
      if(t.y>=BREACH){ t.freed=true; breachFlash=12; }
    }
  }
  // chute des bonus (ratés s'ils passent)
  if(--bFallCd<=0){
    bFallCd=bFall;
    for(int i=0;i<MAXE;i++){ Ent &t=E[i]; if(t.type!=T_BONUS||t.dying) continue; t.y++; if(t.y>=bottom){ int b=t.bar; t.type=T_NONE; freeBarIfEmpty(b); } }
  }
  // libérés : quittent leur colonne et convergent vers l'avatar
  if(--freedCd<=0){
    freedCd=FREED_FALL;
    for(int i=0;i<MAXE;i++){ Ent &t=E[i];
      if(t.type!=T_ENEMY||!t.freed||t.dying) continue;
      if(t.x<cannonX)t.x++; else if(t.x>cannonX)t.x--;
      t.y++;
      if(t.y>=bottom){ impact(); t.type=T_NONE; }
    }
  }
  // tirs ennemis
  if(--ebFallCd<=0){
    ebFallCd=ebFall;
    for(int i=0;i<MAXEB;i++) if(EBUL[i].active){ EBUL[i].y++; if(EBUL[i].y>=bottom){ if(inAva[EBUL[i].x]) impact(); EBUL[i].active=false; } }
  }

  // collisions balle -> cible la plus proche dans la colonne
  for(int bi=0;bi<MAXBUL;bi++){ if(!BUL[bi].active) continue; Bul &b=BUL[bi];
    int hit=-1, hy=-1;
    for(int i=0;i<MAXE;i++){ Ent &t=E[i]; if(t.type==T_NONE||t.dying||t.x!=b.x) continue;
      if(t.y==b.y||t.y==b.y+1){ if(t.y>hy){ hy=t.y; hit=i; } } }
    if(hit<0) continue;
    Ent &t=E[hit];
    if(!b.pierce || t.bar>=0) b.active=false;  // barres/cubes STOPPENT tous les tirs (même laser)
    t.hit=5; score++;
    if(t.bar>=0){                       // BARRE/CUBE : PV partagé -> disparaît d'un bloc
      Bar &bar=B[t.bar];
      if(--bar.hp<=0){
        score+=3; int rewardIdx=-1;
        for(int i=0;i<MAXE;i++) if(E[i].bar==t.bar && !E[i].dying){ E[i].dying=10; if(E[i].type==T_BONUS) rewardIdx=i; }
        if(rewardIdx>=0) applyBonusReward(rewardIdx);
      }
    } else {                            // cible simple
      t.hp--;
      if(t.hp<=0 && !t.dying){ t.dying=10; score+=3; if(t.type==T_BONUS) applyBonusReward(hit); }
    }
  }

  // maj flash + disparition progressive
  for(int i=0;i<MAXE;i++){ Ent &t=E[i]; if(t.type==T_NONE) continue;
    if(t.hit>0) t.hit--;
    if(t.dying){ t.dying--; if(t.dying<=0){ int b=t.bar; t.type=T_NONE; freeBarIfEmpty(b); } }
  }

  // difficulté indexée sur score, niveau ET puissance
  int d = (int)(score/150) + (level-1)*2 + powerIndex();
  fall      = max(5, 16 - d);
  bFall     = force<12 ? 5 : max(8, 14 - d/2);
  spawnEvery= max(7, 18 - d);
  ebFall    = max(3, 5 - d/3);
  level     = 1 + (int)(score/400);
}

// ─── Rendu ───────────────────────────────────────────────────────────────────
void cell(int x,int y,uint16_t col){ matrix->fillRect(x*CELL, y*CELL, CELL, CELL, col); }
void cellSmall(int x,int y,uint16_t col){ matrix->fillRect(x*CELL+1, y*CELL+1, CELL-2, CELL-2, col); }

uint16_t bruteCol(int str){
  float k = min(1.0f, (str-2)/7.0f);
  int r = 0xff + (int)((0xa8-0xff)*k);
  int g = 0x8a + (int)((0x00-0x8a)*k);
  int bl= 0x3d + (int)((0x20-0x3d)*k);
  return matrix->color565(r,g,bl);
}
uint16_t bonusCol(int kind){ return kind==K_TROOP?C_TROOP : kind==K_SPEED?C_SPEED : C_SIZE; }

void drawHeaders(){
  matrix->setTextSize(1); matrix->setFont(nullptr);
  for(int li=0; li<LANES; li++){
    int c0=laneCol0(li), c1=c0+LANEW-1;
    long eSum=0, bSum=0; uint16_t bcol=C_TROOP; int bmax=-1; bool seen[MAXBAR]; memset(seen,0,sizeof(seen));
    for(int i=0;i<MAXE;i++){ Ent &t=E[i]; if(t.type==T_NONE||t.dying||t.x<c0||t.x>c1) continue;
      if(t.bar>=0){ if(seen[t.bar]) continue; seen[t.bar]=true; int hp=B[t.bar].hp;
        if(t.type==T_ENEMY) eSum+=hp; else { bSum+=hp; if(hp>bmax){bmax=hp; bcol=bonusCol(t.kind);} } }
      else if(t.type==T_ENEMY) eSum+=t.val; else { bSum+=t.hp; if(t.hp>bmax){bmax=t.hp; bcol=bonusCol(t.kind);} }
    }
    long v; uint16_t col;
    if(eSum>0){ v=eSum; col=C_ENEMY; } else if(bSum>0){ v=bSum; col=bcol; } else continue;
    char buf[6]; snprintf(buf,sizeof(buf), "%ld", v>99?99:v);
    int len=strlen(buf), px = c0*CELL + (LANEW*CELL - len*6)/2;
    matrix->setTextColor(col); matrix->setCursor(px, 0); matrix->print(buf);
  }
}

void drawBlock(int x0,int x1,int y0,int y1,uint16_t col,float sc){
  int fw=(x1-x0+1)*CELL, fh=(y1-y0+1)*CELL;
  int w=(int)(fw*sc), h=(int)(fh*sc);
  int px=x0*CELL+(fw-w)/2, py=y0*CELL+(fh-h)/2;
  matrix->fillRect(px,py,w,h,col);
}

void render(){
  matrix->fillScreen(C_BLACK);

  // ligne de défense
  uint16_t lc = breachFlash>0 ? ((tick&1)?C_WHITE:C_ENEMY) : C_BREACH;
  matrix->drawFastHLine(0, BREACH*CELL+CELL/2, VW, lc);

  // cibles simples (fantassins, brutes, bonus simples)
  for(int i=0;i<MAXE;i++){ Ent &t=E[i]; if(t.type==T_NONE || t.bar>=0) continue;
    if(t.type==T_ENEMY){
      if(t.dying){ cellSmall(t.x,t.y,C_WHITE); continue; }
      if(t.kind==K_GRUNT){ cellSmall(t.x,t.y, t.hit>0?C_WHITE:C_ENEMY); }
      else { uint16_t c = t.freed? ((tick&1)?C_WHITE:C_ENEMY) : (t.hit>0?C_WHITE:bruteCol(t.val)); cell(t.x,t.y,c); }
    } else {
      cellSmall(t.x,t.y, t.hit>0?C_WHITE:bonusCol(t.kind));
    }
  }

  // BLOCS fusionnés (murs, cubes, barres bonus) : un bloc par barre, PV partagé
  for(int b=0;b<MAXBAR;b++){ if(!B[b].active) continue;
    int minX=99,maxX=-1,minY=99,maxY=-1, dying=0; uint8_t kind=B[b].kind;
    for(int i=0;i<MAXE;i++){ Ent &t=E[i]; if(t.type==T_NONE||t.bar!=b) continue;
      if(t.x<minX)minX=t.x; if(t.x>maxX)maxX=t.x; if(t.y<minY)minY=t.y; if(t.y>maxY)maxY=t.y; if(t.dying)dying=t.dying; }
    if(maxX<0) continue;
    bool flash=false; for(int i=0;i<MAXE;i++) if(E[i].bar==b && E[i].hit>0){ flash=true; break; }
    uint16_t col = (kind==K_WALL)?C_STEEL : (kind==K_CUBE)?C_CUBE : bonusCol(kind);
    float sc = dying? dying/10.0f : (0.6f + 0.4f*((float)B[b].hp/B[b].maxhp));
    drawBlock(minX,maxX,minY,maxY, (dying||flash)?C_WHITE:col, sc);
  }

  // afficheurs cumulés d'allée
  drawHeaders();

  // tirs
  for(int i=0;i<MAXEB;i++) if(EBUL[i].active) cellSmall(EBUL[i].x,EBUL[i].y,C_EBUL);
  for(int i=0;i<MAXBUL;i++) if(BUL[i].active){ Bul &b=BUL[i]; matrix->fillRect(b.x*CELL+1, b.y*CELL, CELL-2, CELL, b.pierce?C_LASER:C_BULLET); }

  // avatar (pyramide)
  int rows=avatarRows();
  uint16_t acol = (hurt>0 && (hurt&2))? C_ENEMY : (grow>0? C_WHITE : C_AVA[avatarColorIdx()]);
  for(int r=0;r<rows;r++){ int y=ROWS-1-r, half=rows-1-r; for(int dx=-half;dx<=half;dx++){ int x=cannonX+dx; if(x>=0&&x<COLS) cell(x,y,acol); } }

  // score en bas (petit)
  matrix->setTextColor(C_WHITE); matrix->setCursor(1, VH-7);
  char sb[10]; snprintf(sb,sizeof(sb), "%ld", score); matrix->print(sb);
}

// ─── Écrans ──────────────────────────────────────────────────────────────────
bool startPressed(){ if(digitalRead(BTN_START)==LOW && millis()-lastStart>200){ lastStart=millis(); return true; } return false; }

void drawMenu(){
  matrix->fillScreen(C_BLACK);
  matrix->setTextColor(C_AVA[1]);
  matrix->setCursor(4,50);  matrix->print("MATRICE");
  matrix->setCursor(6,60);  matrix->print("SHOOTER");
  matrix->setTextColor(C_WHITE); matrix->setCursor(4,78); matrix->print("START");
}
void drawOver(){
  matrix->fillScreen(C_BLACK);
  matrix->setTextColor(C_ENEMY); matrix->setCursor(8,48); matrix->print("GAME");
  matrix->setCursor(12,58); matrix->print("OVER");
  char b[12];
  matrix->setTextColor(C_WHITE); matrix->setCursor(4,74);
  snprintf(b,sizeof(b),"%ld",score); matrix->print(b);
  matrix->setTextColor(C_SPEED); matrix->setCursor(4,84);
  snprintf(b,sizeof(b),"B:%ld",best); matrix->print(b);
}

// ─── Setup / Loop ────────────────────────────────────────────────────────────
void setup(){
  Serial.begin(115200);
  pinMode(BTN_START, INPUT_PULLUP);
  analogReadResolution(12);

  HUB75_I2S_CFG cfg(PANEL_RES_X, PANEL_RES_Y, PANEL_CHAIN);
  cfg.gpio.e = 1;                        // requis pour 64x64 (scan 1/32) — évite 26-32 (flash/PSRAM)
  cfg.i2sspeed = HUB75_I2S_CFG::HZ_8M;
  cfg.double_buff = true;                // full-redraw chaque frame -> double buffer OK
  dma = new MatrixPanel_I2S_DMA(cfg);
  dma->begin();
  dma->setBrightness8(90);
  dma->clearScreen();
  matrix = new VirtualMatrixPanel_T<CHAIN_T>(VDISP_ROWS, VDISP_COLS, PANEL_RES_X, PANEL_RES_Y);
  matrix->setDisplay(*dma);
  matrix->setTextWrap(false);

  C_BLACK  = matrix->color565(0,0,0);
  C_WHITE  = matrix->color565(255,255,255);
  C_ENEMY  = matrix->color565(255,77,94);
  C_STEEL  = matrix->color565(154,164,184);
  C_CUBE   = matrix->color565(200,29,56);
  C_TROOP  = matrix->color565(57,211,83);
  C_SPEED  = matrix->color565(255,207,77);
  C_SIZE   = matrix->color565(56,208,255);
  C_BULLET = matrix->color565(255,242,168);
  C_EBUL   = matrix->color565(197,107,255);
  C_LASER  = matrix->color565(127,255,212);
  C_BREACH = matrix->color565(60,16,20);
  C_AVA[0] = matrix->color565(122,139,208);
  C_AVA[1] = matrix->color565(77,184,255);
  C_AVA[2] = matrix->color565(77,210,255);
  C_AVA[3] = matrix->color565(127,255,212);

  randomSeed(esp_random());
  resetGame();
}

void loop(){
  unsigned long now = millis();
  if(now - lastFrame < FRAME_MS) return;
  lastFrame = now;

  switch(gstate){
    case MENU:
      drawMenu();
      if(startPressed()){ resetGame(); gstate=PLAYING; }
      break;
    case PLAYING:
      readPot();
      step();
      render();
      dma->flipDMABuffer();
      break;
    case OVER:
      drawOver();
      if(startPressed()){ resetGame(); gstate=PLAYING; }
      break;
  }
}
