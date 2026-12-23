/*
 * MATRICE RFID CIRCUIT — dalle HUB75 64x64 AUTONOME
 * ─────────────────────────────────────────────────────────────────────────────
 *  Chaine de fonctionnement :
 *    1) ATTENTE : la dalle attend DEUX badges DIFFERENTS (PN532). Le 1er arme le
 *       joueur 1 (vert), le 2e (UID different) arme le joueur 2 (cyan).
 *    2) DECOMPTE : 3-2-1-GO.
 *    3) JEU (type CIRCUIT) : une bille file sur une boucle ANGULEUSE, deux portes
 *       aux couleurs des joueurs. Pour l'instant la partie tourne toute seule
 *       (base a etoffer ensuite avec de vraies entrees).
 *    4) FIN : court flash, puis retour a l'ATTENTE (badges oublies).
 *
 *  CURSEUR HuskyLens : le pad (T_manette) diffuse en ESP-NOW la position de
 *  l'objet vu par sa camera (trame type=4). On l'affiche ICI en curseur, EN
 *  PERMANENCE (attente + jeu). Aucune autre dependance au pad : la dalle est
 *  autonome, l'ESP-NOW n'est qu'un bonus si le pad est allume.
 *
 *  MATERIEL
 *    - ESP32-S3 + adaptateur Seengreat RGB Matrix Adapter Board (E), dalle 64x64.
 *    - PN532 en I2C : SDA=GPIO11, SCL=GPIO13, 5V, GND. (memes broches que
 *      l'escape-box. Lecture dans une TACHE dediee, SANS setPassiveActivationRetries(0)
 *      (ce reglage accroche le bus jusqu'a coupure du courant — cf. escape-box).)
 *  Librairies : ESP32-HUB75-MatrixPanel-I2S-DMA, Adafruit_PN532, Adafruit_BusIO.
 */

// USE_RFID 1 = on rejoint par BADGE (PN532) ; 0 = PAS de RFID, on rejoint au BOUTON
// (utile pour tester / une dalle sans lecteur).
#define USE_RFID 1

#include <Arduino.h>
#include <ESP32-HUB75-MatrixPanel-I2S-DMA.h>
#include <WiFi.h>
#include <esp_now.h>
#include <esp_wifi.h>
#if USE_RFID
  #include <Wire.h>
  #include <Adafruit_PN532.h>
#endif
#include <math.h>
#include <string.h>

// ═══════════════════════════════════════════════════════════════════════════
//  REGLAGES
// ═══════════════════════════════════════════════════════════════════════════
#define SEENGREAT_VERSION 2
#define GLOBAL_BRIGHTNESS 200
#define MIN_REFRESH_HZ    100
#define COLOR_DEPTH_BITS  6
#define FLIP_X false
#define FLIP_Y false

#if USE_RFID
// PN532 en I2C (comme l'escape-box).
#define PIN_SDA 11
#define PIN_SCL 13
Adafruit_PN532 nfc(-1, -1, &Wire);
bool nfcOK = false;
#endif

// Radio : ecoute seule du pad (curseur HuskyLens). Canal identique au reste.
// Curseur HuskyLens (WiFi/ESP-NOW). 0 = pas de curseur (dalle 100% autonome).
#define USE_RADIO         1
#define RADIO_CHANNEL     1
#define PROTO_MAGIC       0x5447          // "TG"
#define PROTO_VER         3
#define HUSKY_TIMEOUT_MS  800

// Rythme.
#define BADGE_COOLDOWN_MS 900             // anti-rebond entre deux lectures de badge
#define COUNTDOWN_FRAMES  200             // ~4 s de decompte (50 img/s)
#define GAME_FRAMES       1500            // ~30 s de partie (base : tourne seule)
#define OVER_FRAMES       120             // ~2.4 s d'ecran de fin

// Couleurs joueurs (teintes du projet).
#define HUE_J1 96                         // vert
#define HUE_J2 150                        // cyan

// ─── Panneau ──────────────────────────────────────────────────────────────────
#define PANEL_RES_X 64
#define PANEL_RES_Y 64
#define PANEL_CHAIN 1
#define PANEL_W (PANEL_RES_X * PANEL_CHAIN)
#define PANEL_H PANEL_RES_Y
MatrixPanel_I2S_DMA *matrix = nullptr;

// Types partages — definis TOT (sinon la generation auto de prototypes Arduino
// les place avant leur declaration -> "does not name a type").
struct Uid { uint8_t b[7]; uint8_t len; };
enum State { S_WAIT, S_COUNTDOWN, S_PLAY, S_OVER };

// ═══════════════════════════════════════════════════════════════════════════
//  PROTOCOLE "TG" — on ne lit QUE la trame MANETTE (type=1). Le curseur
//  HuskyLens (type=4) a ete retire : la dalle est 100% pilotee aux boutons.
// ═══════════════════════════════════════════════════════════════════════════
// Trame MANETTE (type=1) : etat des boutons. IDENTIQUE au pad (T_manette).
//   bit0=J1-A  bit1=J1-B  bit2=J2-A  bit3=J2-B  bit4=SELECTEUR
typedef struct __attribute__((packed)) {
  uint16_t magic; uint8_t ver; uint8_t type;   // type=1
  uint32_t seq; uint8_t buttons;
} InputPacket;

portMUX_TYPE rmux = portMUX_INITIALIZER_UNLOCKED;
volatile uint8_t  btnState=0; volatile uint32_t btnMs=0;   // boutons manette
volatile uint32_t btnSeq=0;                                // derniere seq recue (anti-reordre)

#if ESP_ARDUINO_VERSION_MAJOR >= 3
void onRecv(const esp_now_recv_info_t*, const uint8_t* d, int len){
#else
void onRecv(const uint8_t*, const uint8_t* d, int len){
#endif
  if(len < 4) return;
  uint16_t magic; memcpy(&magic, d, 2);
  if(magic!=PROTO_MAGIC || d[2]!=PROTO_VER) return;
  uint8_t type = d[3];
  if(type==1 && len >= (int)sizeof(InputPacket)){        // manette : boutons
    InputPacket ip; memcpy(&ip,d,sizeof(ip));
    portENTER_CRITICAL_ISR(&rmux);
    // On n'accepte que les trames plus recentes (ou un redemarrage du pad : saut
    // de seq > 1000). Meme garde que matrice_duel : evite qu'une trame reordonnee
    // remette un vieil etat et fabrique un faux front / masque un appui.
    if(ip.seq > btnSeq || (btnSeq - ip.seq) > 1000){
      btnSeq=ip.seq; btnState=ip.buttons; btnMs=millis();
    }
    portEXIT_CRITICAL_ISR(&rmux);
    return;
  }
}

void radioInit(){
  WiFi.mode(WIFI_STA); WiFi.disconnect();
  esp_wifi_set_ps(WIFI_PS_NONE);
  esp_wifi_set_channel(RADIO_CHANNEL, WIFI_SECOND_CHAN_NONE);
  if(esp_now_init()!=ESP_OK){ Serial.println("[RFIDCIRC] ESP-NOW KO (boutons manette indisponibles)"); return; }
  esp_now_register_recv_cb(onRecv);
  Serial.printf("[RFIDCIRC] ecoute canal %d (boutons manette type=1)\n", RADIO_CHANNEL);
}

// ═══════════════════════════════════════════════════════════════════════════
//  DESSIN
// ═══════════════════════════════════════════════════════════════════════════
static inline float clampf(float x,float a,float b){ return x<a?a:(x>b?b:x); }
static inline uint8_t V255(float f){ return (uint8_t)clampf(f,0,255); }

static void hsv888(uint8_t h,uint8_t s,uint8_t v,uint8_t &r,uint8_t &g,uint8_t &b){
  uint8_t region=h/43, rem=(h-region*43)*6;
  uint8_t p=(v*(255-s))>>8, q=(v*(255-((s*rem)>>8)))>>8, t=(v*(255-((s*(255-rem))>>8)))>>8;
  switch(region){ case 0:r=v;g=t;b=p;break; case 1:r=q;g=v;b=p;break; case 2:r=p;g=v;b=t;break;
                  case 3:r=p;g=q;b=v;break; case 4:r=t;g=p;b=v;break; default:r=v;g=p;b=q;break; }
}
// Pixel monochrome (blanc, luminosite v 0..255).
static inline void px(int x,int y,float v){
#if FLIP_X
  x = PANEL_W-1-x;
#endif
#if FLIP_Y
  y = PANEL_H-1-y;
#endif
  if((unsigned)x>=(unsigned)PANEL_W || (unsigned)y>=(unsigned)PANEL_H) return;
  uint8_t g=V255(v); matrix->drawPixelRGB888(x,y,g,g,g);
}
// Pixel couleur (teinte hue, luminosite v).
static inline void pxc(int x,int y,uint8_t hue,float v){
#if FLIP_X
  x = PANEL_W-1-x;
#endif
#if FLIP_Y
  y = PANEL_H-1-y;
#endif
  if((unsigned)x>=(unsigned)PANEL_W || (unsigned)y>=(unsigned)PANEL_H) return;
  uint8_t r,g,b; hsv888(hue,220,V255(v),r,g,b); matrix->drawPixelRGB888(x,y,r,g,b);
}

// ─── Police 5x7 (portee de matrice_controle) ────────────────────────────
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
static void chDrawC(int x,int y,char c,uint8_t hue,float v){
  if(c>='a'&&c<='z') c-=32;
  if(c<32||c>90) return;
  const uint8_t* g=FONT5x7[(uint8_t)c-32];
  for(int row=0;row<7;row++){ uint8_t bits=pgm_read_byte(&g[row]);
    for(int col=0;col<5;col++) if(bits&(0x10>>col)) pxc(x+col,y+row,hue,v); }
}
// Texte centre (teinte hue). cw=6 par caractere.
static void textC(int y,const char* s,uint8_t hue,float v){
  int w=(int)strlen(s)*6, x=(PANEL_W-w)/2;
  for(const char* p=s; *p; ++p){ chDrawC(x,y,*p,hue,v); x+=6; }
}
// Versions MONOCHROMES (blanc/gris) pour le menu sobre.
static void chDrawM(int x,int y,char c,float v){
  if(c>='a'&&c<='z') c-=32;
  if(c<32||c>90) return;
  const uint8_t* g=FONT5x7[(uint8_t)c-32];
  for(int row=0;row<7;row++){ uint8_t bits=pgm_read_byte(&g[row]);
    for(int col=0;col<5;col++) if(bits&(0x10>>col)) px(x+col,y+row,v); }
}
static void textM(int y,const char* s,float v){
  int w=(int)strlen(s)*6, x=(PANEL_W-w)/2;
  for(const char* p=s; *p; ++p){ chDrawM(x,y,*p,v); x+=6; }
}

// ═══════════════════════════════════════════════════════════════════════════
//  CIRCUIT — boucle rectiligne PLUS GRANDE qui SE RECROISE (3 croisements).
//  Trace ferme, uniquement des segments horizontaux/verticaux (contrainte de
//  circAt). La bille passe DEUX fois par chaque point de croisement, a des
//  moments differents du tour -> le trace se chevauche visuellement.
//    croisements : (20,20), (44,20), (44,44)
// ═══════════════════════════════════════════════════════════════════════════
static const uint8_t CIRC_X[] = {  6, 58, 58, 20, 20, 44, 44,  6 };
static const uint8_t CIRC_Y[] = { 20, 20, 44, 44,  6,  6, 58, 58 };
#define CIRC_N 8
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
// Distance la plus courte entre deux positions sur la boucle.
static inline int circWrapDist(int a,int b){
  int L=circLen(); int d=abs(a-b)%L; return d<L-d?d:L-d;
}
// Rendu du TRACE + la bille. Les portes (mobiles) sont dessinees a part.
static void drawCircuitGame(uint32_t tfLocal, float dim=1.0f){
  int L=circLen();
  for(int s=0;s<L;s++){ int x,y; circAt(s,x,y); px(x,y,45.0f*dim); }    // trace
  int head=(int)(tfLocal*0.9f);                                         // bille + trainee
  for(int k=0;k<12;k++){ int x,y; circAt(head-k,x,y);
    float f=1.0f-(float)k/12.0f; px(x,y,255.0f*f*f*dim); }
}
// Une porte : segment epais (7 px de long) sur le trace, a la teinte du joueur.
static void drawGate(int gate,uint8_t hue,float br){
  for(int k=-3;k<=3;k++){ int x,y; circAt(gate+k,x,y); pxc(x,y,hue,br); }
}

// ═══════════════════════════════════════════════════════════════════════════
//  RFID — lecture d'un badge (UID). retries(0) : ne bloque pas sans carte.
// ═══════════════════════════════════════════════════════════════════════════
#if USE_RFID
static bool sameUid(const Uid&a,const Uid&b){
  if(a.len!=b.len) return false;
  return memcmp(a.b,b.b,a.len)==0;
}
// ─── RFID dans une TACHE dediee — tout l'I2C se fait ICI, jamais dans loop() ──
//  Lecture BLOQUANTE style pn532_test (timeout 1000, PAS de
//  setPassiveActivationRetries(0) : c'est "le parasite" qui accroche le bus).
//  La tache poste le dernier UID lu ; loop() n'accede JAMAIS au bus I2C -> aucun
//  conflit, et l'animation reste fluide meme si une lecture bloque 1 s.
static volatile bool    rfPresent = false;   // un badge est-il DEVANT le lecteur MAINTENANT
static volatile uint8_t rfB[7];
static volatile uint8_t rfLen = 0;
extern State state;                          // etat courant (defini plus bas)
static void rfidTask(void*){
  for(;;){
    // On ne lit le RFID (I2C bloquant) QUE pendant l'attente des badges. Pendant
    // le jeu, l'I2C bloquant sur le coeur 0 etouffe la reception ESP-NOW (boutons)
    // -> on s'abstient, le WiFi RX est alors libre. Badges et boutons ne servent
    // jamais en meme temps, donc on partage la radio et le bus.
    if(state == S_WAIT){
      uint8_t uid[7]={0}, ul=0;
      bool ok = nfc.readPassiveTargetID(PN532_MIFARE_ISO14443A, uid, &ul, 300) && ul>0 && ul<=7;
      portENTER_CRITICAL(&rmux);
      if(ok){ for(int i=0;i<ul;i++) rfB[i]=uid[i]; rfLen=ul; }
      rfPresent = ok;
      portEXIT_CRITICAL(&rmux);
    } else {
      portENTER_CRITICAL(&rmux); rfPresent=false; portEXIT_CRITICAL(&rmux);
    }
    static uint32_t hb=0;
    if(millis()-hb>2000){ hb=millis(); Serial.println("[RF] tache active (bus ok)"); }
    vTaskDelay(pdMS_TO_TICKS(60));
  }
}
#endif  // USE_RFID

// ═══════════════════════════════════════════════════════════════════════════
//  ETAT
// ═══════════════════════════════════════════════════════════════════════════
State  state = S_WAIT;
uint32_t tf = 0;              // compteur global de frames
uint32_t stateStart = 0;     // frame de debut de l'etat courant
Uid    uid1={},  uid2={};
uint8_t nBadges = 0;
uint32_t lastBadgeMs = 0;

static void gotoState(State s){ state=s; stateStart=tf; }

// Effet de VALIDATION : une particule part de la zone du badge, fait un PETIT TOUR
// et revient a son point de depart. On RESTE sur la page d'attente pendant les
// deux validations ; le jeu ne demarre qu'apres le parcours du 2e badge.
#define PART_LEN 80                              // duree du parcours (~1.6 s)
static uint32_t partStart[2] = {0,0};            // debut du parcours par emplacement (0=aucun)
static uint32_t startPendingAt = 0;              // lancement du jeu differe (apres le 2e badge)

// ─── Affichage : ATTENTE des deux badges — menu SOBRE, MONOCHROME ─────────────
static void drawWait(){
  // Cadre tres discret.
  for(int x=3;x<PANEL_W-3;x++){ px(x,3,18); px(x,PANEL_H-4,18); }
  for(int y=3;y<PANEL_H-3;y++){ px(3,y,18); px(PANEL_W-4,y,18); }

  // Titre sobre, faible, respiration lente.
  textM(7, "BADGEZ", 70.0f + 25.0f*sinf(tf*0.05f));

  // Deux emplacements monochromes (vide = discret, pris = net).
  const int cy=34, r=7;
  for(int s=0;s<2;s++){
    int cx = (s==0)? 20 : PANEL_W-20;
    bool got = (partStart[s] != 0);          // emplacement valide (badge OU bouton, tout ordre)
    for(int a=0;a<360;a+=10){ float rad=a*0.01745f;
      px(cx+(int)(r*cosf(rad)), cy+(int)(r*sinf(rad)), got?190:35); }
    if(got){
      for(int yy=-r+2;yy<=r-2;yy++) for(int xx=-r+2;xx<=r-2;xx++)
        if(xx*xx+yy*yy<=(r-2)*(r-2)) px(cx+xx,cy+yy,150);
    } else {
      float f=0.5f+0.5f*sinf(tf*0.07f+s*1.6f);       // point central qui respire
      px(cx,cy, 85.0f*f);
    }
    chDrawM(cx-2, cy+r+3, (char)('1'+s), got?120:45);  // numero discret sous l'emplacement
  }

  // Particules de VALIDATION : partent de l'emplacement, font un petit tour et
  // reviennent (tete vive + trainee). Une par badge, superposee au menu.
  for(int s=0;s<2;s++){
    if(!partStart[s]) continue;
    uint32_t age = tf - partStart[s];
    if(age >= PART_LEN) continue;
    int scx = (s==0)? 20 : PANEL_W-20;
    float R = 11.0f;
    float dcx = PANEL_W/2 - scx, dcy = PANEL_H/2 - cy;   // vers le centre de l'ecran
    float dl = sqrtf(dcx*dcx + dcy*dcy); dcx/=dl; dcy/=dl;
    float Cx = scx + dcx*R, Cy = cy + dcy*R;             // centre du petit tour
    float a0 = atan2f(cy - Cy, scx - Cx);               // angle de depart = l'emplacement
    float t  = (float)age / PART_LEN;                    // 0..1 (retour a 1)
    for(int k=0;k<9;k++){                                // tete + trainee
      float tt = t - k*0.02f; if(tt < 0) continue;
      float ang = a0 + tt*6.2831853f;
      int pxx = (int)lroundf(Cx + R*cosf(ang));
      int pyy = (int)lroundf(Cy + R*sinf(ang));
      float f = 1.0f - (float)k/9.0f;
      px(pxx, pyy, 255.0f*f*f);
    }
  }
}

// ═══════════════════════════════════════════════════════════════════════════
//  JEU CIRCUIT INTERACTIF — chaque joueur a une PORTE MOBILE a sa couleur.
//  On marque en appuyant PILE quand la bille passe sur SA porte ; la porte
//  franchie REAPPARAIT alors APRES celle de l'adversaire (mecanique reprise de
//  matrice_duel::circScore) -> les tours s'alternent, la couleur se deplace.
//  J1 = boutons bit0/bit1 (vert)   J2 = boutons bit2/bit3 (cyan).
//  Premier a CIRC_WIN gagne.
// ═══════════════════════════════════════════════════════════════════════════
#define CIRC_WIN   5
#define GATE_WIN_S 6                        // demi-fenetre de la porte (unites de longueur)
int score1=0, score2=0, circWinner=0;
int gate1=0, gate2=0;                    // positions (arc-length) des portes mobiles
uint32_t hitFlash1=0, hitFlash2=0;      // MARQUE (bille sur la bonne porte) -> flash blanc
uint32_t badFlash1=0, badFlash2=0;      // appui A COTE -> flash ROUGE (confirme le bouton)
uint8_t prevBtn=0;
static inline int ballHead(){ int L=circLen(); return (int)((tf-stateStart)*0.9f) % L; }
// Nouvelle position d'une porte : APRES celle de l'autre joueur (sens de marche),
// jamais collee a la bille -> l'adversaire passe forcement avant, on alterne.
static int circGateAfter(int other){
  int L=circLen();
  int s = (other + (int)(L*0.15f) + random(0,(int)(L*0.20f))) % L;
  if(circWrapDist(s, ballHead()) < (int)(L*0.10f)) s = (s + (int)(L*0.12f)) % L;
  return s;
}
static void resetCircuit(){
  int L=circLen();
  score1=score2=0; circWinner=0; prevBtn=0;
  hitFlash1=hitFlash2=0; badFlash1=badFlash2=0;
  gate1=L/4; gate2=(3*L)/4;               // portes de depart, opposees
}
static void circuitScore(int who){
  if(who==1){ score1++; hitFlash1=tf; gate1=circGateAfter(gate2); }  // ma couleur -> apres l'autre
  else       { score2++; hitFlash2=tf; gate2=circGateAfter(gate1); }
  if(score1>=CIRC_WIN){ circWinner=1; gotoState(S_OVER); }
  else if(score2>=CIRC_WIN){ circWinner=2; gotoState(S_OVER); }
}
static void circuitInput(){
  uint8_t b; portENTER_CRITICAL(&rmux); b=btnState; portEXIT_CRITICAL(&rmux);
  uint8_t rising = b & ~prevBtn; prevBtn = b;                 // fronts montants
  if(!rising) return;
  int head=ballHead();                                        // position de la bille
  // TOUT appui fait reagir la porte : sur la bille = MARQUE (blanc + deplacement),
  // a cote = ROUGE (confirme que le bouton repond).
  if(rising & 0x03){ if(circWrapDist(head,gate1)<=GATE_WIN_S) circuitScore(1); else badFlash1=tf; }  // J1 (bit0/1)
  if(rising & 0x0C){ if(circWrapDist(head,gate2)<=GATE_WIN_S) circuitScore(2); else badFlash2=tf; }  // J2 (bit2/3)
}

// ─── Affichage : DECOMPTE ────────────────────────────────────────────────────
static void drawCountdown(){
  uint32_t into = tf - stateStart;
  int left = (int)((COUNTDOWN_FRAMES - into) / 50);      // 3..2..1
  // les deux portes s'allument deja, en fond (positions de depart)
  drawCircuitGame(0);
  drawGate(gate1, HUE_J1, 210);
  drawGate(gate2, HUE_J2, 210);
  char c[2] = { (char)('0'+ (left>0?left:0)), 0 };
  if(left>0){
    // gros chiffre (double echelle) centre
    const uint8_t* g=FONT5x7[(uint8_t)c[0]-32];
    for(int row=0;row<7;row++){ uint8_t bits=pgm_read_byte(&g[row]);
      for(int col=0;col<5;col++) if(bits&(0x10>>col))
        for(int dy=0;dy<4;dy++) for(int dx=0;dx<4;dx++)
          px(PANEL_W/2-10+col*4+dx, PANEL_H/2-14+row*4+dy, 255); }
  } else {
    textC(PANEL_H/2-3, "GO", 45, 255);
  }
}

// ─── Affichage : JEU ─────────────────────────────────────────────────────────
static void drawPlay(){
  uint32_t gtf = tf - stateStart;
  drawCircuitGame(gtf);
  // portes MOBILES : teinte du joueur + FLASH a l'appui (blanc = marque, rouge = a cote).
  for(int g=0;g<2;g++){
    int gate = g? gate2 : gate1; uint8_t hue = g? HUE_J2 : HUE_J1;
    uint32_t hf = g? hitFlash2 : hitFlash1;
    uint32_t bf = g? badFlash2 : badFlash1;
    bool hit = hf && (tf-hf < 12);                     // vient de marquer
    bool bad = bf && (tf-bf < 10);                     // vient d'appuyer a cote
    for(int k=-3;k<=3;k++){ int x,y; circAt(gate+k,x,y);
      if(bad)      pxc(x,y,0,255);                     // ROUGE (hue 0) : bouton OK, hors zone
      else if(hit) px(x,y,255);                        // BLANC : marque
      else         pxc(x,y,hue,200); }                 // teinte du joueur au repos
  }
  // scores : J1 a gauche (vert), J2 a droite (cyan)
  char s[4];
  snprintf(s,sizeof(s),"%d",score1); chDrawC(2,1,s[0],HUE_J1,230);
  snprintf(s,sizeof(s),"%d",score2); chDrawC(PANEL_W-6,1,s[0],HUE_J2,230);
  // barre de temps restante
  int rem = (int)((GAME_FRAMES - gtf) * (PANEL_W-4) / GAME_FRAMES);
  for(int x=0;x<rem;x++) px(2+x, PANEL_H-2, 90);
}

// ─── Affichage : FIN ─────────────────────────────────────────────────────────
static void drawOver(){
  float p = 0.5f+0.5f*sinf(tf*0.25f);
  if(circWinner==1)      textC(PANEL_H/2-3, "J1 GAGNE", HUE_J1, 200.0f+55.0f*p);
  else if(circWinner==2) textC(PANEL_H/2-3, "J2 GAGNE", HUE_J2, 200.0f+55.0f*p);
  else                   textC(PANEL_H/2-3, "EGALITE",  40,     200.0f+55.0f*p);
}

// ═══════════════════════════════════════════════════════════════════════════
void setup(){
  Serial.begin(115200); delay(200);
  Serial.println("\nMATRICE RFID CIRCUIT — 64x64 autonome (badges PN532 11/13 + boutons ESP-NOW)");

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
  cfg.i2sspeed    = HUB75_I2S_CFG::HZ_8M;
  cfg.double_buff = true;
  // (Pas de min_refresh_rate ni setPixelColorDepthBits imposes : on garde les
  //  reglages DMA par defaut, comme l'escape-box qui cohabite avec le PN532.)
  matrix = new MatrixPanel_I2S_DMA(cfg);
  matrix->begin();
  matrix->setBrightness8(GLOBAL_BRIGHTNESS);
  matrix->clearScreen();

#if USE_RFID
  // PN532 en I2C (SDA=11, SCL=13). Recette minimale = init une fois, pas de bit-bang.
  Wire.begin(PIN_SDA, PIN_SCL, 100000);
  Serial.print("[I2C] scan sur SDA=11/SCL=13 :");
  int nI2C = 0;
  for(uint8_t a=1; a<127; a++){
    Wire.beginTransmission(a);
    if(Wire.endTransmission()==0){ Serial.printf(" 0x%02X", a); nI2C++; }
  }
  Serial.println(nI2C ? "" : " AUCUN peripherique (bus muet)");

  nfc.begin();
  uint32_t ver = nfc.getFirmwareVersion();
  if(ver){
    nfc.SAMConfig();
    nfcOK = true;
    Serial.printf("[RFIDCIRC] PN532 OK (fw 0x%08lX) sur SDA=%d/SCL=%d\n", ver, PIN_SDA, PIN_SCL);
  } else {
    Serial.println("[RFIDCIRC] PN532 introuvable (verifier cablage I2C 11/13 et alim 5V)");
  }
#else
  Serial.println("[RFIDCIRC] SANS RFID : on rejoint au BOUTON (J1-A puis J2-A)");
#endif

#if USE_RADIO
  radioInit();     // ecoute du pad (boutons type=1)
#else
  Serial.println("[RFIDCIRC] radio DESACTIVEE (USE_RADIO 0) — test RFID seul");
#endif

#if USE_RFID
  // Tache RFID creee APRES le WiFi : la lecture I2C bloquante ne doit pas tourner
  // pendant l'init radio (sinon la RX ESP-NOW n'est jamais armee -> boutons muets).
  if(nfcOK) xTaskCreatePinnedToCore(rfidTask, "rfid", 4096, nullptr, 1, nullptr, 0);
#endif
}

// Gestion des badges par FRONT MONTANT : on n'accepte un badge qu'a son
// APPARITION devant le lecteur, et il faut RETIRER le 1er avant d'accepter le 2e.
// -> un seul badge tenu ne peut plus valider tout seul (le bug precedent).
static void pollBadges(){
  if(state != S_WAIT) return;
#if USE_RFID
  // Instantane de la presence + de l'UID courant (aucun acces I2C ici).
  bool present; Uid u;
  portENTER_CRITICAL(&rmux);
  present = rfPresent;
  for(int i=0;i<rfLen;i++) u.b[i]=rfB[i]; u.len=rfLen;
  portEXIT_CRITICAL(&rmux);

  static bool wasPresent = false;
  bool rising = present && !wasPresent;                // badge qui vient d'apparaitre
  wasPresent = present;
  if(!rising) return;                                  // rien de neuf : on sort
  if(millis() - lastBadgeMs < 400) return;             // anti-scintillement
  lastBadgeMs = millis();

  if(nBadges >= 2) return;                             // deja deux joueurs : on attend le lancement
  if(nBadges == 0){
    uid1 = u; nBadges = 1;
    partStart[0] = tf;                                 // particule de validation, joueur 1
    Serial.println("[RFIDCIRC] badge 1 enregistre");
  } else if(!sameUid(u, uid1)){                        // nBadges==1, badge DIFFERENT
    uid2 = u; nBadges = 2;
    partStart[1] = tf;                                 // particule de validation, joueur 2
    startPendingAt = tf + PART_LEN;                    // le jeu ne demarre qu'APRES le parcours
    Serial.println("[RFIDCIRC] badge 2 (different) -> demarrage differe");
  } else {                                             // meme badge repasse : on rejoue la particule
    partStart[0] = tf;
  }
#else
  // SANS RFID : chaque joueur valide SON emplacement au bouton, DANS L'ORDRE
  // QU'ON VEUT (J1 ou J2 en premier). J1 = bit0/bit1 (vert, gauche) ;
  // J2 = bit2/bit3 (cyan, droite). Le jeu part quand les DEUX sont valides.
  uint8_t b; portENTER_CRITICAL(&rmux); b=btnState; portEXIT_CRITICAL(&rmux);
  static uint8_t prevJoin=0; uint8_t rising = b & ~prevJoin; prevJoin=b;
  if((rising & 0x03) && !partStart[0]){ partStart[0]=tf; Serial.println("[RFIDCIRC] J1 valide (bouton)"); }
  if((rising & 0x0C) && !partStart[1]){ partStart[1]=tf; Serial.println("[RFIDCIRC] J2 valide (bouton)"); }
  if(partStart[0] && partStart[1] && !startPendingAt){
    startPendingAt = tf + PART_LEN; Serial.println("[RFIDCIRC] 2 joueurs -> demarrage differe");
  }
#endif
}

void loop(){
  static uint32_t last=0; const uint32_t FRAME_MS=20;   // ~50 img/s
  uint32_t now=millis();

  // ─── ENTREES : lues a CHAQUE tour de loop, AVANT la barriere de frame ────────
  //  C'est LA methode eprouvee de matrice_duel (6 h de demo sans rate) : la
  //  detection de front tourne a pleine vitesse (des milliers de fois/s) au lieu
  //  d'une fois par frame (50 Hz). Ainsi aucun appui n'est manque, meme si les
  //  trames ESP-NOW du pad arrivent en rafale ou avec des pertes.
  pollBadges();                          // attente : rejoindre au bouton
  if(state==S_PLAY) circuitInput();      // jeu : marquer aux portes (peut passer en S_OVER)

  if(now-last < FRAME_MS){ delay(1); return; }
  last=now; tf++;

  matrix->clearScreen();
  switch(state){
    case S_WAIT:      drawWait();
                      // Apres la 2e validation : on a laisse jouer l'effet, puis on lance.
                      // resetCircuit ICI aussi -> les portes de depart s'affichent des le decompte.
                      if(startPendingAt && tf >= startPendingAt){ startPendingAt=0; resetCircuit(); gotoState(S_COUNTDOWN); }
                      break;
    case S_COUNTDOWN: drawCountdown(); if(tf-stateStart >= COUNTDOWN_FRAMES){ resetCircuit(); gotoState(S_PLAY); } break;
    case S_PLAY:      drawPlay();
                      // fin au temps : le plus de points gagne (0 = egalite)
                      if(state==S_PLAY && tf-stateStart >= GAME_FRAMES){
                        circWinner = (score1>score2)?1:(score2>score1?2:0); gotoState(S_OVER); }
                      break;
    case S_OVER:      drawOver();      if(tf-stateStart >= OVER_FRAMES){ nBadges=0; partStart[0]=partStart[1]=0; startPendingAt=0; gotoState(S_WAIT); } break;
  }

  matrix->flipDMABuffer();
}
