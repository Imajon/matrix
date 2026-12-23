/*
 * MATRICE CONTROLE — panneau HUB75 64x64 "satellite" de MATRICE DUEL
 * Version : 1  (voir CHANGELOG.md)
 *
 * Role : afficher un VISUEL EN PULSATION plein cadre, synchronise avec la
 * partie en cours sur "matrice duel". Aucun cablage entre les cartes : tout
 * passe par ESP-NOW (famille "TG", magic 0x5447, canal 1), en ecoute seule.
 *
 * Chaque panneau ecoute DEUX trames :
 *   - la MANETTE (pad) du duel   -> InputPacket (type=1) : chaque appui de
 *     bouton donne un "beat" instantane (le visuel pulse au rythme du pad) ;
 *   - le DUEL lui-meme            -> StatePacket (type=2) : jeu courant, phase,
 *     teintes des joueurs, gagnant, numero de frame. Le visuel prend alors la
 *     COULEUR et le MOTIF du jeu en cours, et RESPIRE en phase avec le duel.
 *
 * 4 panneaux = 4 ESP32-S3 IDENTIQUES flashes avec ce meme sketch. Le dephasage
 * de la respiration est derive de la MAC (MATRIX_INDEX = -1) : les 4 forment une
 * vague coherente sans qu'on ait a editer un numero par carte.
 *
 * Sans duel entendu : mode DEMO (respiration douce en teinte qui derive), qui
 * reagit quand meme au pad s'il est allume.
 *
 * Carte : ESP32-S3 + adaptateur Seengreat RGB Matrix Adapter Board (E), meme
 * brochage que matrice_effets / matrice_duel.
 * Librairie : ESP32-HUB75-MatrixPanel-I2S-DMA.
 */

#include <Arduino.h>
#include <ESP32-HUB75-MatrixPanel-I2S-DMA.h>
#include <WiFi.h>
#include <esp_now.h>
#include <esp_wifi.h>
#include <math.h>
#include <string.h>

// ═══════════════════════════════════════════════════════════════════════════
//  REGLAGES
// ═══════════════════════════════════════════════════════════════════════════
#define MATRIX_INDEX      -1     // -1 = dephasage auto depuis la MAC (recommande) ;
                                 // 0..3 = force un dephasage precis pour ce panneau.
#define SEENGREAT_VERSION 2      // revision de l'adaptateur Seengreat : 1 ou 2
#define GLOBAL_BRIGHTNESS 200    // 0..255
#define MIN_REFRESH_HZ    100
#define COLOR_DEPTH_BITS  6
#define I2S_FAST          false

#define FLIP_X false             // miroir gauche/droite selon le montage
#define FLIP_Y false             // miroir haut/bas

// ─── Radio (ecoute seule) ─────────────────────────────────────────────────────
#define RADIO_CHANNEL     1      // DOIT etre identique au duel et a la manette
#define STATE_TIMEOUT_MS  1500   // au-dela : plus de duel -> mode demo
#define PAD_TIMEOUT_MS    500    // au-dela : plus de manette -> plus de beat

// ─── Panneau (1 dalle 64x64) ──────────────────────────────────────────────────
#define PANEL_RES_X 64
#define PANEL_RES_Y 64
#define PANEL_CHAIN 1
#define PANEL_W (PANEL_RES_X * PANEL_CHAIN)
#define PANEL_H PANEL_RES_Y

MatrixPanel_I2S_DMA *matrix = nullptr;

// ═══════════════════════════════════════════════════════════════════════════
//  PROTOCOLE "TG" (identique cote duel / manette)
// ═══════════════════════════════════════════════════════════════════════════
#define PROTO_MAGIC 0x5447
#define PROTO_VER   3

typedef struct __attribute__((packed)) {
  uint16_t magic; uint8_t ver; uint8_t type; uint32_t seq; uint8_t buttons;
} CtrlPacket;                                  // type=1 : manette

typedef struct __attribute__((packed)) {
  uint16_t magic; uint8_t ver; uint8_t type;
  uint32_t frame; uint8_t game, phase, hue1, hue2, winner, event;
} StatePacket;                                 // type=2 : etat du duel

// Index de jeu (doit suivre l'enum Game du duel).
enum { G_DUEL=0, G_PONG=1, G_TRON=2, G_CIRCUIT=3,
       G_LETTRES=4, G_OISEAU=5, G_PLATFORM=6, G_INVADERS=7 };

// ─── Etat recu (rempli par le callback radio, lu par loop) ────────────────────
portMUX_TYPE rmux = portMUX_INITIALIZER_UNLOCKED;
volatile uint8_t  rGame=G_DUEL, rPhase=1, rHue1=96, rHue2=150, rWinner=0, rEvent=0;
volatile uint32_t rFrame=0, rStateMs=0;
volatile uint8_t  rButtons=0; volatile uint32_t rPadMs=0;

#if ESP_ARDUINO_VERSION_MAJOR >= 3
void onRecv(const esp_now_recv_info_t*, const uint8_t* d, int len){
#else
void onRecv(const uint8_t*, const uint8_t* d, int len){
#endif
  if(len < 4) return;
  uint16_t magic; memcpy(&magic, d, 2);
  uint8_t ver=d[2], type=d[3];
  if(magic!=PROTO_MAGIC || ver!=PROTO_VER) return;
  uint32_t now=millis();
  if(type==1 && len>=(int)sizeof(CtrlPacket)){
    CtrlPacket p; memcpy(&p,d,sizeof(p));
    portENTER_CRITICAL_ISR(&rmux);
    rButtons=p.buttons; rPadMs=now;
    portEXIT_CRITICAL_ISR(&rmux);
  } else if(type==2 && len>=(int)sizeof(StatePacket)){
    StatePacket s; memcpy(&s,d,sizeof(s));
    portENTER_CRITICAL_ISR(&rmux);
    rGame=s.game; rPhase=s.phase; rHue1=s.hue1; rHue2=s.hue2;
    rWinner=s.winner; rEvent=s.event; rFrame=s.frame; rStateMs=now;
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
  Serial.printf("[CTRL] ecoute canal %d (pad type=1 + etat type=2)\n", RADIO_CHANNEL);
}

// ═══════════════════════════════════════════════════════════════════════════
//  OUTILS COULEUR / DESSIN
// ═══════════════════════════════════════════════════════════════════════════
// Teinte 0..255 (roue), saturation/valeur 0..255 -> RGB. (repris de matrice_effets)
void hsv(uint8_t h, uint8_t s, uint8_t v, uint8_t &r, uint8_t &g, uint8_t &b){
  uint8_t region=h/43, rem=(h-region*43)*6;
  uint8_t p=(uint16_t)v*(255-s)/255;
  uint8_t q=(uint16_t)v*(255-((uint16_t)s*rem)/255)/255;
  uint8_t t=(uint16_t)v*(255-((uint16_t)s*(255-rem))/255)/255;
  switch(region){
    case 0: r=v; g=t; b=p; break;
    case 1: r=q; g=v; b=p; break;
    case 2: r=p; g=v; b=t; break;
    case 3: r=p; g=q; b=v; break;
    case 4: r=t; g=p; b=v; break;
    default:r=v; g=p; b=q; break;
  }
}
static inline float clampf(float x,float a,float b){ return x<a?a:(x>b?b:x); }
static inline uint8_t V255(float f){ return (uint8_t)clampf(f,0,255); }

// Pixel teinte, avec sens d'affichage et clip.
inline void px(int x,int y,uint8_t h,uint8_t s,float v){
#if FLIP_X
  x = PANEL_W-1-x;
#endif
#if FLIP_Y
  y = PANEL_H-1-y;
#endif
  if((unsigned)x>=(unsigned)PANEL_W || (unsigned)y>=(unsigned)PANEL_H) return;
  uint8_t r,g,bb; hsv(h,s,V255(v),r,g,bb);
  matrix->drawPixelRGB888(x,y,r,g,bb);
}

// ─── Enveloppes d'animation (globales pour alleger les signatures) ────────────
float    gBeat=0;        // impulsion pad (front bouton) qui decroit
float    gFlash=0;       // impulsion evenement (victoire) qui decroit
float    gAmp=0.5f;      // amplitude courante (respiration + beat)
float    gPhaseOff=0;    // dephasage de ce panneau (respiration)
uint32_t gLframe=0;      // frame locale (secours si pas de duel)

// ═══════════════════════════════════════════════════════════════════════════
//  MOTIFS — un par jeu, plein cadre, pulsant. h1/h2 = teintes des 2 joueurs.
//  tf = base de temps (frame du duel si dispo, sinon locale) ; br = respiration.
// ═══════════════════════════════════════════════════════════════════════════

// DUEL : deux champs de couleur opposes, couture centrale qui pulse en blanc.
void mDuel(uint8_t h1,uint8_t h2,uint32_t tf,float br){
  float seam = PANEL_W/2.0f + 7.0f*sinf(tf*0.05f);
  for(int y=0;y<PANEL_H;y++) for(int x=0;x<PANEL_W;x++){
    float d=fabsf(x-seam); float v=clampf(1.0f-d/34.0f,0,1); v*=v;
    px(x,y, x<seam?h1:h2, 255, v*255.0f*gAmp);
  }
  int sx=(int)seam; float sp=0.5f+0.5f*sinf(tf*0.28f);
  for(int y=0;y<PANEL_H;y++) px(sx,y, 0,0, 210.0f*sp*gAmp);
}

// PONG : barre verticale qui balaie l'ecran, trainee, couleur selon le sens.
void mPong(uint8_t h1,uint8_t h2,uint32_t tf,float br){
  float ph=sinf(tf*0.05f);
  float pos=(PANEL_W-1)*(0.5f+0.5f*ph);
  uint8_t h = (cosf(tf*0.05f)>=0)? h1:h2;
  for(int x=0;x<PANEL_W;x++){
    float d=fabsf(x-pos); float v=clampf(1.0f-d/9.0f,0,1); v*=v;
    if(v<=0.01f) continue;
    for(int y=0;y<PANEL_H;y++) px(x,y,h,255,v*255.0f*gAmp);
  }
}

// TRON : carres concentriques (distance de Chebyshev) qui pulsent, 2 teintes.
void mTron(uint8_t h1,uint8_t h2,uint32_t tf,float br){
  int cx=PANEL_W/2, cy=PANEL_H/2; float ph=tf*0.12f;
  for(int y=0;y<PANEL_H;y++) for(int x=0;x<PANEL_W;x++){
    int dx=x-cx; if(dx<0)dx=-dx; int dy=y-cy; if(dy<0)dy=-dy;
    int d=dx>dy?dx:dy;
    float w=0.5f+0.5f*sinf(d*0.55f - ph); w*=w;
    px(x,y, ((d>>2)&1)?h1:h2, 255, w*255.0f*gAmp);
  }
}

// CIRCUIT : rayons/bandes qui tournent autour du centre.
void mCircuit(uint8_t h1,uint8_t h2,uint32_t tf,float br){
  float rot=tf*0.05f, c=cosf(rot), s=sinf(rot); float cx=31.5f, cy=31.5f;
  for(int y=0;y<PANEL_H;y++) for(int x=0;x<PANEL_W;x++){
    float u=(x-cx)*c-(y-cy)*s;
    float w=0.5f+0.5f*sinf(u*0.45f); w*=w;
    float rr=1.0f-clampf((fabsf(x-cx)+fabsf(y-cy))/64.0f,0,1)*0.5f;
    px(x,y, w>0.5f?h1:h2, 255, w*rr*255.0f*gAmp);
  }
}

// LETTRES : bandes verticales qui defilent horizontalement (esprit texte).
void mLettres(uint8_t h1,uint8_t h2,uint32_t tf,float br){
  float off=tf*0.6f;
  for(int x=0;x<PANEL_W;x++){
    float u=x+off; float b=0.5f+0.5f*sinf(u*0.4f); b*=b;
    uint8_t h = (((int)floorf(u/8.0f))&1)? h1:h2;
    for(int y=0;y<PANEL_H;y++) px(x,y,h,255,b*255.0f*gAmp);
  }
}

// OISEAU : une onde horizontale qui "bat des ailes" et monte/descend.
void mOiseau(uint8_t h1,uint8_t h2,uint32_t tf,float br){
  float flap=0.5f+0.5f*sinf(tf*0.28f);
  uint8_t h = flap>0.5f? h1:h2;
  for(int x=0;x<PANEL_W;x++){
    float yline = PANEL_H/2.0f + 16.0f*sinf(x*0.22f + tf*0.09f) - 10.0f*flap;
    for(int y=0;y<PANEL_H;y++){
      float d=fabsf(y-yline); float v=clampf(1.0f-d/6.0f,0,1); v*=v;
      if(v>0.01f) px(x,y,h,255,v*255.0f*gAmp);
    }
  }
}

// PLATFORM : plateformes horizontales qui defilent vers le haut.
void mPlatform(uint8_t h1,uint8_t h2,uint32_t tf,float br){
  float off=tf*0.55f;
  for(int y=0;y<PANEL_H;y++){
    float u=y+off; float f=fmodf(u,10.0f);
    float v=(f<2.0f)? 1.0f : 0.05f;
    uint8_t h=(((int)floorf(u/10.0f))&1)? h1:h2;
    for(int x=0;x<PANEL_W;x++) px(x,y,h,255,v*255.0f*gAmp);
  }
}

// INVADERS : grille de blocs qui descend, damier scintillant.
void mInvaders(uint8_t h1,uint8_t h2,uint32_t tf,float br){
  float off=tf*0.35f;
  for(int y=0;y<PANEL_H;y++) for(int x=0;x<PANEL_W;x++){
    int gx=x/8; int gy=(int)floorf((y+off)/8.0f);
    bool on = ((gx+gy)&1)==0 && (fmodf(y+off,8.0f)<6.0f);
    if(!on) continue;
    float tw=0.55f+0.45f*sinf(tf*0.18f+gx*0.9f);
    px(x,y, (gy&1)?h1:h2, 255, tw*255.0f*gAmp);
  }
}

// DEMO (aucun duel entendu) : anneaux qui respirent, teinte qui derive.
void mDemo(uint32_t tf,float br){
  uint8_t base=(uint8_t)((tf/3)&0xFF);            // teinte qui derive lentement
  float cx=31.5f, cy=31.5f, ph=tf*0.10f;
  for(int y=0;y<PANEL_H;y++) for(int x=0;x<PANEL_W;x++){
    float r=hypotf(x-cx,y-cy);
    float w=0.5f+0.5f*sinf(r*0.4f - ph); w*=w;
    px(x,y, base, 200, w*255.0f*gAmp);
  }
}

// Superposition de FIN : gerbe/anneaux dans la couleur du gagnant + eclat global.
void overlayVictory(uint8_t h1,uint8_t h2,uint8_t winner,uint32_t tf){
  uint8_t h = winner==2? h2 : h1;      // winner 0 (egalite) -> h1 par defaut
  uint8_t sat = winner==0? 0 : 255;    // egalite -> blanc
  float cx=31.5f, cy=31.5f;
  float env = clampf(0.35f + 0.65f*gFlash, 0, 1);
  float ph = tf*0.22f;
  for(int y=0;y<PANEL_H;y++) for(int x=0;x<PANEL_W;x++){
    float r=hypotf(x-cx,y-cy);
    float w=0.5f+0.5f*sinf(r*0.5f - ph); w=w*w*w;   // anneaux marques
    float v=w*255.0f*env;
    if(v>6.0f) px(x,y,h,sat,v);
  }
}

// ═══════════════════════════════════════════════════════════════════════════
void setup(){
  Serial.begin(115200); delay(200);
  Serial.printf("MATRICE CONTROLE - %dx%d\n", PANEL_W, PANEL_H);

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

  // Dephasage de la respiration : force, ou derive de la MAC (panneaux distincts).
  if(MATRIX_INDEX >= 0){
    gPhaseOff = MATRIX_INDEX * 1.2f;
  } else {
    uint8_t mac[6]; WiFi.macAddress(mac);
    gPhaseOff = (mac[5] & 0x07) * 0.45f;
  }
}

void loop(){
  static uint32_t last=0; const uint32_t FRAME_MS=20;    // ~50 img/s
  uint32_t now=millis();
  if(now-last < FRAME_MS){ delay(1); return; }
  last=now; gLframe++;

  // Instantane de l'etat recu.
  uint8_t game,phase,h1,h2,winner,event,buttons; uint32_t dframe,sMs,pMs;
  portENTER_CRITICAL(&rmux);
  game=rGame; phase=rPhase; h1=rHue1; h2=rHue2; winner=rWinner; event=rEvent;
  dframe=rFrame; sMs=rStateMs; buttons=rButtons; pMs=rPadMs;
  portEXIT_CRITICAL(&rmux);

  bool haveState = (sMs!=0) && (now-sMs < STATE_TIMEOUT_MS);
  bool havePad   = (pMs!=0) && (now-pMs < PAD_TIMEOUT_MS);

  // Beat pad : front montant d'un bouton -> impulsion, puis decroissance.
  static uint8_t prevB=0;
  uint8_t curB = havePad? buttons : 0;
  if(curB & ~prevB) gBeat=1.0f;
  prevB=curB;
  gBeat*=0.86f;

  // Flash evenement : changement du compteur d'evenements (victoire) -> impulsion.
  static uint8_t prevEv=0; static bool evInit=false;
  if(!evInit){ prevEv=event; evInit=true; }
  if(event!=prevEv){ gFlash=1.0f; prevEv=event; }
  gFlash*=0.95f;

  // Base de temps : la frame du duel (panneaux synchronises) ou locale en secours.
  uint32_t tf = haveState? dframe : gLframe;
  float breath = 0.5f + 0.5f*sinf(tf*0.10f + gPhaseOff);

  // Amplitude : respiration + punch du pad. En phase de jeu on ouvre plus grand ;
  // en attente/veille c'est plus calme.
  float base = (haveState && phase==2)? 0.45f : (haveState && phase>=1? 0.32f : 0.40f);
  gAmp = clampf(base + 0.32f*breath + 0.60f*gBeat, 0, 1);

  matrix->clearScreen();

  if(!haveState){
    mDemo(tf, breath);
  } else {
    switch(game){
      case G_DUEL:     mDuel(h1,h2,tf,breath);     break;
      case G_PONG:     mPong(h1,h2,tf,breath);     break;
      case G_TRON:     mTron(h1,h2,tf,breath);     break;
      case G_CIRCUIT:  mCircuit(h1,h2,tf,breath);  break;
      case G_LETTRES:  mLettres(h1,h2,tf,breath);  break;
      case G_OISEAU:   mOiseau(h1,h2,tf,breath);   break;
      case G_PLATFORM: mPlatform(h1,h2,tf,breath); break;
      case G_INVADERS: mInvaders(h1,h2,tf,breath); break;
      default:         mDuel(h1,h2,tf,breath);     break;
    }
    // Fin de partie : eclat dans la couleur du gagnant par-dessus l'image figee.
    if(phase==3 || gFlash>0.03f) overlayVictory(h1,h2,winner,tf);
  }

  matrix->flipDMABuffer();
}
