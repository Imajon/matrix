/*
 * RFID STEP TEST — BISECTION pour trouver ce qui accroche le PN532.
 * ─────────────────────────────────────────────────────────────────────────────
 *  On repart du sketch pn532_test QUI MARCHE (lecture bloquante, timeout 1000,
 *  PAS de setPassiveActivationRetries, delay(1000)) et on empile UNE couche a la
 *  fois. On change juste le numero ci-dessous, on reflashe, on approche un badge.
 *
 *    STEP 1 : PN532 SEUL (= pn532_test exact)        -> doit marcher (reference)
 *    STEP 2 : + matrice HUB75 (DMA actif)            -> le gros suspect
 *    STEP 3 : + affichage lie au badge lu
 *    STEP 4 : + WiFi / ESP-NOW
 *
 *  METHODE : des qu'une etape ne lit plus l'UID (ou qu'il faut debrancher le
 *  module pour qu'il reponde a nouveau), la COUCHE AJOUTEE a cette etape est la
 *  coupable. On saura alors si c'est la matrice (alim/DMA), l'affichage ou le WiFi.
 *
 *  Carte : ESP32-S3 + Seengreat. PN532 I2C : SDA=11, SCL=13, VCC=3.3V, GND=GND.
 */
#ifndef STEP
#define STEP 2                 // <<< CHANGE ICI : 1, 2, 3 ou 4
#endif

#include <Arduino.h>
#include <Wire.h>
#include <Adafruit_PN532.h>
#if STEP >= 2
  #include <ESP32-HUB75-MatrixPanel-I2S-DMA.h>
#endif
#if STEP >= 4
  #include <WiFi.h>
  #include <esp_now.h>
  #include <esp_wifi.h>
#endif

// ─── PN532 (identique a pn532_test) ──────────────────────────────────────────
#define PIN_SDA 11
#define PIN_SCL 13
Adafruit_PN532 nfc(-1, -1, &Wire);

// ─── STEP 2+ : matrice HUB75 (config Seengreat, comme l'escape-box) ──────────
#if STEP >= 2
  #define PANEL_RES_X 64
  #define PANEL_RES_Y 64
  #define PANEL_CHAIN 1
  MatrixPanel_I2S_DMA *matrix = nullptr;
  static void setupMatrix(){
    HUB75_I2S_CFG cfg(PANEL_RES_X, PANEL_RES_Y, PANEL_CHAIN);
    cfg.gpio.r1=18; cfg.gpio.g1=8;  cfg.gpio.b1=17;
    cfg.gpio.r2=16; cfg.gpio.g2=1;  cfg.gpio.b2=15;
    cfg.gpio.a=7;   cfg.gpio.b=48;  cfg.gpio.c=6;
    cfg.gpio.d=47;  cfg.gpio.e=2;
    cfg.gpio.clk=5; cfg.gpio.lat=21; cfg.gpio.oe=4;
    cfg.i2sspeed=HUB75_I2S_CFG::HZ_8M;
    cfg.double_buff=true;
    matrix = new MatrixPanel_I2S_DMA(cfg);
    matrix->begin();
    matrix->setBrightness8(180);
    matrix->clearScreen();
  }
#endif

// ─── STEP 4 : WiFi / ESP-NOW (init seule, pas d'usage) ───────────────────────
#if STEP >= 4
  #define RADIO_CHANNEL 1
  static void radioInit(){
    WiFi.mode(WIFI_STA); WiFi.disconnect();
    esp_wifi_set_ps(WIFI_PS_NONE);
    esp_wifi_set_channel(RADIO_CHANNEL, WIFI_SECOND_CHAN_NONE);
    if(esp_now_init()!=ESP_OK) Serial.println("[STEP4] ESP-NOW KO");
  }
#endif

void scanI2C(){
  Serial.println("Scan du bus I2C...");
  uint8_t found=0;
  for(uint8_t addr=1; addr<127; addr++){
    Wire.beginTransmission(addr);
    if(Wire.endTransmission()==0){
      Serial.printf("  peripherique a 0x%02X%s\n", addr, (addr==0x24)?"  <- PN532":"");
      found++;
    }
  }
  if(!found) Serial.println("  AUCUN : cablage / alim 3.3V / switchs I2C (SEL0 ON, SEL1 OFF).");
}
void printUID(const uint8_t *uid, uint8_t len){
  for(uint8_t i=0;i<len;i++){ Serial.printf("%02X",uid[i]); if(i<len-1) Serial.print(':'); }
}

void setup(){
  Serial.begin(115200);
  while(!Serial && millis()<3000){}
  Serial.printf("\n=== RFID STEP TEST — STEP %d ===\n", STEP);

#if STEP >= 2
  setupMatrix();
  Serial.println("[STEP2] matrice initialisee (DMA actif)");
#endif

  // ─── PN532 : SEQUENCE EXACTE de pn532_test ───
  Wire.begin(PIN_SDA, PIN_SCL, 100000);
  scanI2C();
  nfc.begin();
  uint32_t version = nfc.getFirmwareVersion();
  if(!version){ Serial.println("PN532 introuvable — voir scan. STOP."); while(true) delay(1000); }
  Serial.printf("PN5%02X detecte — firmware %d.%d\n",
                (version>>24)&0xFF,(version>>16)&0xFF,(version>>8)&0xFF);
  nfc.SAMConfig();

#if STEP >= 4
  radioInit();
  Serial.println("[STEP4] WiFi/ESP-NOW actif");
#endif
  Serial.println("Pret : approcher un badge.\n");
}

void loop(){
  uint8_t uid[7]={0}; uint8_t uidLength=0;

#if STEP >= 2
  // Signe de vie a l'ecran (le DMA tourne en continu de toute facon).
  static uint32_t f=0; f++;
  matrix->clearScreen();
  int x=(int)(f*5)%PANEL_RES_X;
  for(int y=PANEL_RES_Y/2-3; y<PANEL_RES_Y/2+3; y++)
    matrix->drawPixelRGB888(x,y, 0,180,80);
  matrix->flipDMABuffer();
#endif

  // Lecture PN532 IDENTIQUE a pn532_test (bloquante, 1 s, pas de retries(0)).
  if(nfc.readPassiveTargetID(PN532_MIFARE_ISO14443A, uid, &uidLength, 1000)){
    Serial.print("Carte — UID : "); printUID(uid,uidLength); Serial.println();
#if STEP >= 3
    matrix->fillScreenRGB888(0,0,70);          // flash bleu a la lecture
    matrix->flipDMABuffer();
#endif
    delay(1000);
  }

  // BATTEMENT DE COEUR : reteste la presence du PN532 toutes les ~2 s et l'imprime
  // (observable a distance sans badge). Si ca passe a MUET, le bus s'est accroche.
  static uint32_t hbAt=0;
  if(millis()-hbAt > 2000){
    hbAt=millis();
    uint32_t v=nfc.getFirmwareVersion();
    if(v) Serial.printf("[HB] PN532 vivant (fw 0x%08lX)\n", (unsigned long)v);
    else  Serial.println("[HB] PN532 MUET — bus accroche");
  }
}
