/*
 * MATRICE TIMING — dalle HUB75 64x64 + PN532 (Version : 1)
 * ─────────────────────────────────────────────────────────────────────────────
 *  1) ATTENTE : une CIBLE s'affiche (ex 5.50 s). On badge -> le chrono part.
 *  2) EN COURS : la cible reste affichee ; le chrono est visible CHRONO_VISIBLE_MS
 *     puis masque ("?.??"). On RE-BADGE quand on pense avoir atteint la cible
 *     (il faut retirer le badge puis le representer).
 *  3) RESULTAT : temps REELLEMENT fait + ecart a la cible (vert/orange/rouge).
 *     Puis nouvelle cible.
 *
 *  Materiel : ESP32-S3 + Seengreat v2, PN532 I2C SDA=11 / SCL=13 (comme
 *  matrice_rfid_circuit). Lecture RFID bloquante dans une tache dediee, SANS
 *  setPassiveActivationRetries(0) (accroche le bus). L'instant du badge est
 *  horodate DANS la tache, au front d'apparition -> le timing ne depend pas
 *  du rythme d'affichage.
 */
#include <Arduino.h>
#include <ESP32-HUB75-MatrixPanel-I2S-DMA.h>
#include <Wire.h>
#include <Adafruit_PN532.h>

// ─── Reglages ────────────────────────────────────────────────────────────────
#define GLOBAL_BRIGHTNESS  200
#define CHRONO_VISIBLE_MS  1000   // chrono visible au debut, puis masque (0 = toujours masque, 99999 = toujours visible)
#define TARGET_MIN_CS      300    // cible mini 3.00 s (centiemes)
#define TARGET_MAX_CS      1000   // cible maxi 10.00 s
#define TARGET_STEP_CS     50     // pas de la cible (0.50 s)
#define PERFECT_CS         5      // |ecart| <= 0.05 s -> PARFAIT
#define GOOD_CS            25     // |ecart| <= 0.25 s -> vert, sinon orange/rouge
#define RESULT_MS          6000   // duree de l'ecran resultat
#define BADGE_LATENCY_MS   0      // ponytail: calibration si le lecteur retarde un des deux badges

#define PIN_SDA 11
#define PIN_SCL 13
Adafruit_PN532 nfc(-1, -1, &Wire);

#define W 64
#define H 64
MatrixPanel_I2S_DMA *matrix = nullptr;

enum State { S_WAIT, S_RUN, S_RESULT };

// ─── Police 5x7 (reprise de matrice_rfid_circuit) ────────────────────────────
const uint8_t FONT5x7[59][7] PROGMEM = {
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

static void glyph(int x,int y,char c,int sc,uint8_t r,uint8_t g,uint8_t b){
  if(c>='a'&&c<='z') c-=32;
  if(c<32||c>90) return;
  const uint8_t* f=FONT5x7[(uint8_t)c-32];
  for(int row=0;row<7;row++){ uint8_t bits=pgm_read_byte(&f[row]);
    for(int col=0;col<5;col++) if(bits&(0x10>>col))
      for(int dy=0;dy<sc;dy++) for(int dx=0;dx<sc;dx++)
        matrix->drawPixelRGB888(x+col*sc+dx, y+row*sc+dy, r,g,b); }
}
// Texte centre, echelle sc (1 = 6 px/car, 2 = 12 px/car).
static void text(int y,const char* s,int sc,uint8_t r,uint8_t g,uint8_t b){
  int x=(W-(int)strlen(s)*6*sc+sc)/2;
  for(const char* p=s;*p;++p){ glyph(x,y,*p,sc,r,g,b); x+=6*sc; }
}
static void fmtCs(char* buf,size_t n,uint32_t cs){
  if(cs>9999) cs=9999;
  snprintf(buf,n,"%lu.%02lu",(unsigned long)(cs/100),(unsigned long)(cs%100));
}

// ─── RFID : tache dediee, horodate chaque APPARITION de badge ────────────────
static volatile uint32_t badgeCount=0, badgeMs=0;
static void rfidTask(void*){
  bool was=false;
  for(;;){
    uint8_t uid[7], ul=0;
    bool ok = nfc.readPassiveTargetID(PN532_MIFARE_ISO14443A, uid, &ul, 300) && ul>0;
    uint32_t t = millis();
    if(ok && !was){ badgeMs=t; badgeCount++; }     // front : badge pose
    was=ok;
    vTaskDelay(pdMS_TO_TICKS(5));
  }
}

// ─── Jeu ─────────────────────────────────────────────────────────────────────
State state=S_WAIT;
uint32_t targetCs=500, startMs=0, resultCs=0, resultAt=0, seenBadges=0;

static void newTarget(){
  targetCs = TARGET_MIN_CS + TARGET_STEP_CS*random(0,(TARGET_MAX_CS-TARGET_MIN_CS)/TARGET_STEP_CS+1);
  Serial.printf("[TIMING] cible %lu cs\n",(unsigned long)targetCs);
}

static void onBadge(uint32_t ms){
  if(state==S_WAIT){ startMs=ms; state=S_RUN; Serial.println("[TIMING] go"); }
  else if(state==S_RUN){
    resultCs=(ms-startMs+BADGE_LATENCY_MS+5)/10; resultAt=millis(); state=S_RESULT;
    Serial.printf("[TIMING] fait %lu cs (cible %lu, ecart %+ld)\n",
      (unsigned long)resultCs,(unsigned long)targetCs,(long)resultCs-(long)targetCs);
  }
  // S_RESULT : badge ignore
}

static void drawTarget(int y,uint8_t v){
  char b[16], t[8]; fmtCs(t,sizeof(t),targetCs); snprintf(b,sizeof(b),"CIBLE %s",t);
  text(y,b,1,v,v,v);
}

static void drawWait(uint32_t now){
  drawTarget(4,120);
  char t[8]; fmtCs(t,sizeof(t),targetCs);
  text(22,t,2,255,200,0);                                 // cible en grand
  uint8_t v = (now/400)%2 ? 200 : 60;
  text(50,"BADGEZ",1,v,v,v);
}

static void drawRun(uint32_t now){
  drawTarget(4,120);
  uint32_t el=now-startMs;
  if(el < CHRONO_VISIBLE_MS){ char t[8]; fmtCs(t,sizeof(t),el/10); text(22,t,2,255,255,255); }
  else text(22,"?.??",2,0,160,255);
  // point qui tourne : le chrono tourne
  float a=el*0.006f; matrix->drawPixelRGB888(32+(int)(9*cosf(a)),55+(int)(4*sinf(a)),255,255,255);
  uint8_t v = (now/300)%2 ? 160 : 40;
  text(42,"REBADGEZ",1,v,v,v);
}

static void drawResult(){
  drawTarget(4,90);
  long d=(long)resultCs-(long)targetCs; long ad=labs(d);
  uint8_t r,g,b;
  if(ad<=GOOD_CS){ r=0; g=255; b=60; } else if(ad<=GOOD_CS*4){ r=255; g=140; b=0; } else { r=255; g=0; b=0; }
  char t[8]; fmtCs(t,sizeof(t),resultCs);
  text(18,t,2,255,255,255);                               // temps REEL fait
  char e[12], m[8]; fmtCs(m,sizeof(m),(uint32_t)ad); snprintf(e,sizeof(e),"%c%s",d<0?'-':'+',m);
  text(38,e,1,r,g,b);                                     // ecart
  if(ad<=PERFECT_CS) text(50,"PARFAIT",1,0,255,60);
  else text(50,d<0?"TROP TOT":"TROP TARD",1,r,g,b);
}

void setup(){
  Serial.begin(115200); delay(200);
  Serial.println("\nMATRICE TIMING v1");

  HUB75_I2S_CFG cfg(W,H,1);
  cfg.gpio.r1 = 18; cfg.gpio.g1 = 8;  cfg.gpio.b1 = 17;   // Seengreat v2
  cfg.gpio.r2 = 16; cfg.gpio.g2 = 1;  cfg.gpio.b2 = 15;
  cfg.gpio.a  = 7;  cfg.gpio.b  = 48; cfg.gpio.c  = 6;
  cfg.gpio.d  = 47; cfg.gpio.e  = 2;
  cfg.gpio.clk = 5; cfg.gpio.lat = 21; cfg.gpio.oe = 4;
  cfg.i2sspeed = HUB75_I2S_CFG::HZ_8M;
  cfg.double_buff = true;
  matrix = new MatrixPanel_I2S_DMA(cfg);
  matrix->begin();
  matrix->setBrightness8(GLOBAL_BRIGHTNESS);
  matrix->clearScreen();

  randomSeed(esp_random());
  newTarget();

  Wire.begin(PIN_SDA, PIN_SCL, 100000);
  nfc.begin();
  uint32_t ver = nfc.getFirmwareVersion();
  if(ver){
    nfc.SAMConfig();
    Serial.printf("[TIMING] PN532 OK (fw 0x%08lX)\n", ver);
    xTaskCreatePinnedToCore(rfidTask, "rfid", 4096, nullptr, 2, nullptr, 0);
  } else Serial.println("[TIMING] PN532 introuvable (cablage 11/13, 5V)");
}

void loop(){
  if(badgeCount!=seenBadges){ seenBadges=badgeCount; onBadge(badgeMs); }

  static uint32_t last=0; uint32_t now=millis();
  if(now-last<20){ delay(1); return; }
  last=now;

  if(state==S_RESULT && now-resultAt>=RESULT_MS){ newTarget(); state=S_WAIT; }

  matrix->clearScreen();
  switch(state){
    case S_WAIT:   drawWait(now);  break;
    case S_RUN:    drawRun(now);   break;
    case S_RESULT: drawResult();   break;
  }
  matrix->flipDMABuffer();
}
