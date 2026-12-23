// ═══════════════════════════════════════════════════════════════════════════
//  T_manette — pad 5 boutons + 3 LED NeoPixel, pour MATRICE DUEL
// ═══════════════════════════════════════════════════════════════════════════
//  - Lit 5 boutons et diffuse leur etat par ESP-NOW ~50 fois/s (famille "TG",
//    canal 1). Le duel et les 4 matrices de controle ecoutent cette trame.
//  - RECOIT en retour l'etat du jeu (StatePacket type=2 emis par le duel) et
//    l'affiche sur 3 NeoPixels (retour visuel sur le pad) :
//        LED0 = bouton J1-A -> couleur du joueur 1
//        LED1 = bouton J2-A -> couleur du joueur 2
//        LED2 = bouton SELECTEUR -> couleur du jeu en cours
//    Les LED respirent selon la phase ; en fin de partie, la LED du gagnant
//    pulse. Quand PERSONNE NE JOUE (duel en veille ou absent) : pulsation
//    coloree attirante qui court sur les 3 LED (mode attract).
//
//  ┌──────────────────────────────────────────────────────────────────────┐
//  │  >>> TABLE DE MAPPING : c'est ICI qu'on reorganise les boutons <<<     │
//  │  { gpio, bit, "nom" }. Roles cote DUEL selon le BIT :                  │
//  │    bit0 = J1-A     bit1 = J1-B     bit2 = J2-A     bit3 = J2-B         │
//  │    bit4 = SELECTEUR (changer de jeu en attente)                        │
//  └──────────────────────────────────────────────────────────────────────┘
//
//  Cible : ESP32 CLASSIQUE. FQBN : esp32:esp32:esp32
//  Librairie LED : Adafruit_NeoPixel.
//  IMPORTANT : le bloc PROTOCOLE doit rester IDENTIQUE dans le duel/les matrices.
// ═══════════════════════════════════════════════════════════════════════════
#include <WiFi.h>
#include <esp_now.h>
#include <esp_wifi.h>
#include <Adafruit_NeoPixel.h>
#include <math.h>
#include <Wire.h>
#include "HUSKYLENS.h"           // camera HuskyLens en I2C

// ─── HuskyLens (I2C) ─────────────────────────────────────────────────────────
//  Protocole IDENTIQUE au test qui marche (manette_huskylens_i2c) : request()
//  puis available()/read(). Seul le TRANSPORT change (I2C au lieu de l'UART) ->
//  plus fiable, et 21/22 sont les vraies broches I2C du classique.
//  ⚠️ Regler la HuskyLens en I2C : General Settings -> Protocol -> "I2C" (0x32).
//  I2C reutilise les BROCHES EXISTANTES 4/16 (l'ESP32 route l'I2C sur n'importe
//  quel GPIO). Sur la HuskyLens : pin T = SDA, pin R = SCL. En UART on avait
//  TX=4 (->R) et RX=16 (<-T), donc en I2C : SDA=GPIO16, SCL=GPIO4.
//     HuskyLens T/SDA -> GPIO16    HuskyLens R/SCL -> GPIO4
//     HuskyLens 5V    -> 5V (VIN)  HuskyLens GND   -> GND
//  (Si "absente", inverser SDA/SCL ci-dessous.)
#define HL_SDA 16
#define HL_SCL 4
HUSKYLENS huskylens;
bool huskyOK = false;

// ─── Reglages ────────────────────────────────────────────────────────────────
#define RADIO_CHANNEL 1          // DOIT etre identique partout (duel + matrices)
#define SEND_HZ       50         // trames par seconde
#define PIN_LED_STATUS -1        // LED de vie facultative (-1 = aucune)

// ─── NeoPixels (3 LED de boutons, en serie sur GPIO13) ────────────────────────
#define NEO_PIN        13        // data des NeoPixels
#define NEO_COUNT      3
#define NEO_BRIGHT     255        // luminosite max (0..255) — confort
#define STATE_TIMEOUT_MS 1500    // au-dela : plus de duel -> LED en veille
Adafruit_NeoPixel leds(NEO_COUNT, NEO_PIN, NEO_GRB + NEO_KHZ800);
// Ordre de la chaine depuis le DIN (GPIO13) : J1-A, J2-A, SELECTEUR.
#define LED_J1A 0
#define LED_J2A 1
#define LED_SEL 2

// ─── TABLE DE MAPPING (a reorganiser librement) ──────────────────────────────
//  Ordre = disposition physique de la rangee. Le "nom" est pour le moniteur.
struct BtnMap { uint8_t gpio; uint8_t bit; const char* nom; };
BtnMap BTN[] = {
    { 27, 0, "J1-A" },        // -> bit0   (LED0)
    { 14, 1, "J1-B" },        // -> bit1
    { 26, 4, "SELECTEUR" },   // MILIEU -> bit4  (LED2)  (changer de jeu)
    { 25, 2, "J2-A" },        // -> bit2   (LED1)
    { 32, 3, "J2-B" },        // -> bit3
};
static const int NBTN = sizeof(BTN)/sizeof(BTN[0]);

// ─── Protocole (GARDER IDENTIQUE dans les 3 sketches) ────────────────────────
#define GAME_MAGIC 0x5447        // "TG" (T Game)
#define GAME_VER   3

// Manette -> ecouteurs. type = 1.
typedef struct __attribute__((packed)) {
    uint16_t magic; uint8_t ver; uint8_t type; uint32_t seq; uint8_t buttons;
} InputPacket;

// Manette -> ecouteurs. type = 4 (donnees HuskyLens). AJOUT camera.
//  1er objet detecte : centre (x,y) dans le repere HuskyLens 320x240, taille
//  (w,h), ID appris (0 si non reconnu), found=1 si un objet est vu.
//  DOIT rester IDENTIQUE cote matrice_controle.
typedef struct __attribute__((packed)) {
    uint16_t magic; uint8_t ver; uint8_t type;   // type=4
    uint32_t seq;
    uint8_t  found; uint8_t id;
    int16_t  x, y, w, h;
} HuskyPacket;

// Duel -> pad/matrices. type = 2 (etat du jeu).
typedef struct __attribute__((packed)) {
    uint16_t magic; uint8_t ver; uint8_t type;
    uint32_t frame; uint8_t game, phase, hue1, hue2, winner, event;
} StatePacket;

// Duel -> pad/matrices. type = 3 (PROTOCOLE H). Le pad ne lit que slot=4 :
// l'etat des 3 LED pendant l'experience guidee. STRUCTURE IDENTIQUE au duel.
enum PhPadMode { PHP_VEILLE=0, PHP_JOUEURS, PHP_CHRONO, PHP_OK, PHP_KO, PHP_VERDICT };
typedef struct __attribute__((packed)) {
    uint16_t magic; uint8_t ver; uint8_t type;   // type=3
    uint32_t frame;
    uint8_t  slot;       // 4 = pad
    uint8_t  mode;       // PhPadMode
    uint8_t  hue;
    uint8_t  urg;        // 0..255 : avancement du chrono -> vitesse de pulsation
    uint8_t  rev;
    char     l1[11], l2[11];
} QuizPacket;
#define PH_TIMEOUT_MS 2500       // au-dela : plus de PROTOCOLE -> LED d'origine

// ─── Etat de jeu recu (rempli par le callback radio) ─────────────────────────
portMUX_TYPE smux = portMUX_INITIALIZER_UNLOCKED;
volatile uint8_t  sGame=0, sPhase=0, sHue1=96, sHue2=150, sWinner=0;
volatile uint32_t sStateMs=0;
volatile uint8_t  phMode=0, phUrg=0;
volatile uint32_t phMs=0;

// ─── Radio ───────────────────────────────────────────────────────────────────
static uint8_t BCAST[6] = { 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF };
static uint32_t seq = 0;

#if ESP_ARDUINO_VERSION_MAJOR >= 3
void onRecv(const esp_now_recv_info_t*, const uint8_t* d, int len){
#else
void onRecv(const uint8_t*, const uint8_t* d, int len){
#endif
    if(len < 4) return;
    uint16_t magic; memcpy(&magic, d, 2);
    if(magic!=GAME_MAGIC || d[2]!=GAME_VER) return;
    if(d[3]==2 && len>=(int)sizeof(StatePacket)){
        StatePacket s; memcpy(&s, d, sizeof(s));
        portENTER_CRITICAL_ISR(&smux);
        sGame=s.game; sPhase=s.phase; sHue1=s.hue1; sHue2=s.hue2; sWinner=s.winner; sStateMs=millis();
        portEXIT_CRITICAL_ISR(&smux);
    }
    else if(d[3]==3 && len>=(int)sizeof(QuizPacket)){        // PROTOCOLE H
        QuizPacket q; memcpy(&q, d, sizeof(q));
        if(q.slot!=4) return;                                 // slots 0..3 = satellites
        portENTER_CRITICAL_ISR(&smux);
        phMode=q.mode; phUrg=q.urg; phMs=millis();
        portEXIT_CRITICAL_ISR(&smux);
    }
}

void radioInit() {
    WiFi.mode(WIFI_STA);
    WiFi.disconnect();
    esp_wifi_set_ps(WIFI_PS_NONE);
    esp_wifi_set_channel(RADIO_CHANNEL, WIFI_SECOND_CHAN_NONE);
    Serial.print("[MANETTE] MAC : "); Serial.println(WiFi.macAddress());

    if (esp_now_init() != ESP_OK) { Serial.println("[MANETTE] init ESP-NOW impossible"); return; }
    esp_now_register_recv_cb(onRecv);                 // pour recevoir l'etat (type=2)
    esp_now_peer_info_t peer = {};
    memcpy(peer.peer_addr, BCAST, 6);
    peer.channel = RADIO_CHANNEL;
    peer.encrypt = false;
    esp_now_add_peer(&peer);
    Serial.printf("[MANETTE] diffusion + ecoute etat sur le canal %d\n", RADIO_CHANNEL);
}

void printMapping() {
    Serial.println("\n[MAPPING] bouton (GPIO) -> bit -> role :");
    for (int i = 0; i < NBTN; i++)
        Serial.printf("   GPIO%-2d  ->  bit%d  ->  %s\n", BTN[i].gpio, BTN[i].bit, BTN[i].nom);
    Serial.println("   LED NeoPixel (GPIO13) : [0]=J1-A  [1]=J2-A  [2]=SELECTEUR\n");
}

// hue 0..255 (roue duel) -> LED. sat/val 0..255.
static void setLed(int i, uint8_t hue8, uint8_t sat, float val01){
    if(val01<0) val01=0; if(val01>1) val01=1;
    uint32_t c = leds.ColorHSV((uint16_t)hue8 << 8, sat, (uint8_t)(val01*255));
    leds.setPixelColor(i, leds.gamma32(c));
}
static uint8_t gameHue(uint8_t g){ return (uint8_t)(g * 32); }   // 8 jeux -> 8 teintes

// Bit du bouton associe a chaque LED (pour le renfort a l'appui).
static const uint8_t LED_BIT[NEO_COUNT] = { 0 /*J1A*/, 2 /*J2A*/, 4 /*SEL*/ };

// ── MODE ATTRACT (personne ne joue) : pulsation coloree ATTIRANTE sur les 3 LED.
//    Chaque LED respire avec un dephasage (l'onde "court" de gauche a droite) et
//    la teinte derive lentement dans l'arc-en-ciel. Un appui fait flasher sa LED.
static void attractLeds(uint8_t buttons){
    float t = millis()*0.0009f;                     // vitesse de la vague
    uint8_t baseHue = (uint8_t)(millis()/45);       // derive lente de la teinte
    for(int i=0;i<NEO_COUNT;i++){
        float ph = i * 2.094f;                       // 120 deg entre les LED -> onde qui court
        float v  = 0.10f + 0.90f*(0.5f + 0.5f*sinf(t*6.2831853f + ph));
        if((buttons>>LED_BIT[i])&1){ setLed(i, 0, 0, 1.0f); }   // appui -> flash blanc
        else                         setLed(i, (uint8_t)(baseHue + i*36), 255, v);
    }
    leds.show();
}

// ── PROTOCOLE H : les 3 LED deviennent les "capteurs biometriques" du pad.
//    LED0 = sujet A, LED1 = sujet B, LED2 = la machine (ambre).
static void phLeds(uint8_t mode, uint8_t urg, uint8_t buttons){
    float t = millis()*0.001f;
    auto pressed = [&](uint8_t bit){ return (buttons>>bit)&1; };
    float v1, v2, vs;
    uint8_t h1=96, h2=150, hs=32;                       // vert / cyan / ambre

    switch(mode){
      case PHP_CHRONO: {                                 // pulsation qui accelere
        float f = 2.0f + 6.0f*(urg/255.0f);              // 2 Hz -> 8 Hz
        float p = 0.5f + 0.5f*sinf(t*6.2831853f*f);
        v1 = v2 = 0.25f + 0.75f*p;
        vs = 0.15f + 0.35f*p;
        if(urg>210){ hs=0; }                             // la machine s'impatiente
      } break;
      case PHP_OK:                                       // flash vert franc
        h1=h2=hs=90; v1=v2=vs=0.55f+0.45f*(0.5f+0.5f*sinf(t*22.0f));
        break;
      case PHP_KO:                                       // rouge lent
        h1=h2=hs=0;  v1=v2=vs=0.30f+0.35f*(0.5f+0.5f*sinf(t*4.0f));
        break;
      case PHP_VERDICT: {                                // les trois ensemble
        float p = 0.5f+0.5f*sinf(t*5.0f);
        v1=v2=vs=0.30f+0.70f*p;
      } break;
      case PHP_JOUEURS: {                                // les deux sujets identifies
        float b = 0.5f+0.5f*sinf(t*2.2f);
        v1=v2=0.45f+0.30f*b; vs=0.18f+0.15f*b;
      } break;
      default: {                                         // veille : respiration blanche
        float b = 0.5f+0.5f*sinf(t*1.3f);
        setLed(LED_J1A,0,0,0.06f+0.20f*b);
        setLed(LED_J2A,0,0,0.06f+0.20f*b);
        setLed(LED_SEL,0,0,0.06f+0.20f*b);
        for(int i=0;i<NEO_COUNT;i++) if(pressed(LED_BIT[i])) setLed(i,0,0,1.0f);
        leds.show(); return;
      }
    }
    if(pressed(0)||pressed(1)) v1=1.0f;                  // renfort a l'appui (J1)
    if(pressed(2)||pressed(3)) v2=1.0f;                  //                    (J2)
    if(pressed(4))             vs=1.0f;
    setLed(LED_J1A,h1,255,v1);
    setLed(LED_J2A,h2,255,v2);
    setLed(LED_SEL,hs,255,vs);
    leds.show();
}

// Met a jour les 3 LED selon l'etat du jeu (+ petit renfort a l'appui).
static void updateLeds(uint8_t buttons){
    uint8_t game,phase,h1,h2,win; uint32_t ms;
    uint8_t pm,pu; uint32_t pms;
    portENTER_CRITICAL(&smux); game=sGame;phase=sPhase;h1=sHue1;h2=sHue2;win=sWinner;ms=sStateMs;
                               pm=phMode;pu=phUrg;pms=phMs; portEXIT_CRITICAL(&smux);
    bool haveState = (ms!=0) && (millis()-ms < STATE_TIMEOUT_MS);

    // Le PROTOCOLE H, s'il tourne, prend la main sur les LED.
    if(pms!=0 && (millis()-pms < PH_TIMEOUT_MS)){ phLeds(pm,pu,buttons); return; }

    // Personne ne joue (pas de duel, ou duel en veille) -> pulsation attract.
    if(!haveState || phase==0){ attractLeds(buttons); return; }

    float t = millis()*0.004f;
    float breath = 0.5f + 0.5f*sinf(t);
    float pulse  = 0.5f + 0.5f*sinf(t*3.0f);      // pour la fin de partie

    // Renfort a l'appui du bouton correspondant (retour tactile).
    auto pressed = [&](uint8_t bit){ return (buttons>>bit)&1; };

    // Luminosite de base selon la phase (0 veille,1 attract,2 jeu,3 fin).
    float base;
    switch(phase){
        case 2:  base = 0.60f + 0.15f*breath; break;   // jeu
        case 1:  base = 0.35f + 0.25f*breath; break;   // attract
        case 0:  base = 0.15f + 0.15f*breath; break;   // veille
        default: base = 0.30f; break;                  // fin (gere plus bas)
    }

    float vJ1=base, vJ2=base;
    if(phase==3){                                      // fin : la LED du gagnant pulse
        vJ1 = (win==1)? (0.35f+0.65f*pulse) : 0.10f;
        vJ2 = (win==2)? (0.35f+0.65f*pulse) : 0.10f;
        if(win==0){ vJ1=vJ2=0.20f+0.20f*breath; }      // egalite
    }
    if(pressed(0)) vJ1=1.0f;                            // renfort appui J1-A
    if(pressed(2)) vJ2=1.0f;                            // renfort appui J2-A

    float vSel = 0.25f + 0.35f*breath;                 // selecteur : invite discrete
    if(pressed(4)) vSel = 1.0f;

    setLed(LED_J1A, h1,           255, vJ1);
    setLed(LED_J2A, h2,           255, vJ2);
    setLed(LED_SEL, gameHue(game),255, vSel);
    leds.show();
}

void setup() {
    Serial.begin(115200);
    delay(200);
    Serial.println("\nT_manette — pad 5 boutons + 3 NeoPixels -> ESP-NOW (canal 1)");
    for (int i = 0; i < NBTN; i++) pinMode(BTN[i].gpio, INPUT_PULLUP);
    if (PIN_LED_STATUS >= 0) pinMode(PIN_LED_STATUS, OUTPUT);
    leds.begin();
    leds.setBrightness(NEO_BRIGHT);
    leds.clear();
    leds.show();

    // HuskyLens en I2C. On SCANNE le bus dans les DEUX orientations (pull-ups
    // internes actives) et on retient celle qui montre 0x32.
    int okSda = HL_SDA, okScl = HL_SCL; bool seen = false;
    int oris[2][2] = { {HL_SDA, HL_SCL}, {HL_SCL, HL_SDA} };
    for(int o=0; o<2 && !seen; o++){
        Wire.end();
        Wire.begin(oris[o][0], oris[o][1], 100000);
        pinMode(oris[o][0], INPUT_PULLUP); pinMode(oris[o][1], INPUT_PULLUP);
        delay(20);
        Serial.printf("[I2C] scan SDA=%d/SCL=%d :", oris[o][0], oris[o][1]);
        int n=0;
        for(uint8_t a=1; a<127; a++){
            Wire.beginTransmission(a);
            if(Wire.endTransmission()==0){ Serial.printf(" 0x%02X", a); n++;
                if(a==0x32){ seen=true; okSda=oris[o][0]; okScl=oris[o][1]; } }
        }
        Serial.println(n ? "" : " (rien)");
    }
    Wire.end();
    Wire.begin(okSda, okScl, 100000);
    huskyOK = huskylens.begin(Wire);
    if(huskyOK)      Serial.printf("[HUSKY] camera OK (I2C 0x32, SDA=%d/SCL=%d)\n", okSda, okScl);
    else if(seen)    Serial.println("[HUSKY] 0x32 vu mais handshake KO -> firmware/protocole camera");
    else             Serial.println("[HUSKY] 0x32 ABSENT du bus -> pull-ups 4.7k / alim / mode I2C camera");

    radioInit();
    printMapping();
}

void loop() {
    static uint32_t last = 0;
    uint32_t now = millis();
    if (now - last < (1000 / SEND_HZ)) { delay(1); return; }
    last = now;

    // Lecture des boutons via la TABLE (appui = niveau bas -> bit a 1).
    uint8_t b = 0;
    for (int i = 0; i < NBTN; i++)
        if (!digitalRead(BTN[i].gpio)) b |= (1 << BTN[i].bit);

    InputPacket p = { GAME_MAGIC, GAME_VER, 1, ++seq, b };
    esp_now_send(BCAST, (uint8_t *)&p, sizeof(p));
    if (PIN_LED_STATUS >= 0) digitalWrite(PIN_LED_STATUS, b ? HIGH : LOW);

    updateLeds(b);                                     // reflet de l'etat du jeu

    // ─── HuskyLens : interrogation ~16 Hz, diffusion du 1er objet (type=4) ───
    //  On interroge 1 boucle sur 3 (l'UART 9600 est lent) ; found=0 si rien vu.
    static uint8_t hkDiv = 0;
    if (huskyOK && ++hkDiv >= 3) {
        hkDiv = 0;
        HuskyPacket hp = { GAME_MAGIC, GAME_VER, 4, seq, 0, 0, 0, 0, 0, 0 };
        if (huskylens.request() && huskylens.available()) {
            HUSKYLENSResult r = huskylens.read();
            hp.found = 1; hp.id = (uint8_t)r.ID;
            hp.x = r.xCenter; hp.y = r.yCenter; hp.w = r.width; hp.h = r.height;
        }
        esp_now_send(BCAST, (uint8_t *)&hp, sizeof(hp));

        // ─── EXPORT SERIE de la reception HuskyLens (verifier la camera) ─────
        //  Objet vu -> coordonnees a chaque lecture ; sinon "(rien vu)" 1x/s.
        static uint32_t hkDbg = 0;
        if (hp.found) {
            Serial.printf("[HUSKY] id=%u  x=%d y=%d  w=%d h=%d\n",
                          hp.id, hp.x, hp.y, hp.w, hp.h);
        } else if (millis() - hkDbg > 1000) {
            hkDbg = millis();
            Serial.println("[HUSKY] (rien vu)");
        }
    }

    // ─── EXPORT SERIE : a chaque changement, on imprime ce qui bouge ─────────
    static uint8_t prevB = 0;
    if (b != prevB) {
        for (int i = 0; i < NBTN; i++) {
            uint8_t m = (1 << BTN[i].bit);
            if ((b & m) != (prevB & m))
                Serial.printf("[BOUTON] %-12s (GPIO%-2d, bit%d) : %s\n",
                              BTN[i].nom, BTN[i].gpio, BTN[i].bit,
                              (b & m) ? "ENFONCE" : "relache");
        }
        Serial.printf("         octet=0x%02X  bits[43210]=%c%c%c%c%c\n", b,
                      (b & 0x10) ? '1' : '0', (b & 0x08) ? '1' : '0',
                      (b & 0x04) ? '1' : '0', (b & 0x02) ? '1' : '0', (b & 0x01) ? '1' : '0');
        prevB = b;
    }
}
