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

portMUX_TYPE rmux = portMUX_INITIALIZER_UNLOCKED;
volatile uint8_t  rButtons=0; volatile uint32_t rPadMs=0;

#if ESP_ARDUINO_VERSION_MAJOR >= 3
void onRecv(const esp_now_recv_info_t*, const uint8_t* d, int len){
#else
void onRecv(const uint8_t*, const uint8_t* d, int len){
#endif
  if(len < (int)sizeof(CtrlPacket)) return;
  CtrlPacket p; memcpy(&p,d,sizeof(p));
  if(p.magic!=PROTO_MAGIC || p.ver!=PROTO_VER || p.type!=1) return;
  portENTER_CRITICAL_ISR(&rmux);
  rButtons=p.buttons; rPadMs=millis();
  portEXIT_CRITICAL_ISR(&rmux);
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

// ─── Effets DEMO (monochromes, plein cadre) ───────────────────────────────────
// 0 : ONDE — anneaux concentriques lents depuis le centre.
static void demoOnde(uint32_t tf,float dim){
  float cx=31.5f, cy=31.5f, ph=tf*0.10f;
  for(int y=0;y<PANEL_H;y++) for(int x=0;x<PANEL_W;x++){
    float r=hypotf(x-cx,y-cy);
    float w=0.5f+0.5f*sinf(r*0.42f - ph); w*=w;
    px(x,y, w*200.0f*dim);
  }
}
// 1 : BANDES — colonnes qui defilent horizontalement.
static void demoBandes(uint32_t tf,float dim){
  float off=tf*0.5f;
  for(int x=0;x<PANEL_W;x++){
    float b=0.5f+0.5f*sinf((x+off)*0.35f); b*=b;
    for(int y=0;y<PANEL_H;y++) px(x,y, b*200.0f*dim);
  }
}
// 2 : PLASMA — nappe d'intensite qui ondule.
static void demoPlasma(uint32_t tf,float dim){
  float t=tf*0.06f;
  for(int y=0;y<PANEL_H;y++) for(int x=0;x<PANEL_W;x++){
    float v = sinf(x*0.18f + t)
            + sinf(y*0.16f - t*0.9f)
            + sinf((x+y)*0.12f + t*0.5f);
    float w=0.5f+0.166f*v; w=clampf(w,0,1); w*=w;
    px(x,y, w*200.0f*dim);
  }
}
static void demoRender(int which,uint32_t tf,float dim){
  switch(which%3){
    case 0: demoOnde(tf,dim);   break;
    case 1: demoBandes(tf,dim); break;
    default: demoPlasma(tf,dim);break;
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

  matrix->clearScreen();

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
