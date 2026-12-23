/*
 * TEST HUSKYLENS I2C — sur la MANETTE (ESP32 classique)
 * ─────────────────────────────────────────────────────────────────────────────
 *  Verifie la HuskyLens sur le bus I2C (comme pn532_test le fait pour le PN532),
 *  puis imprime en serie le 1er objet vu (id, position, taille). Sert a valider
 *  la camera en I2C avant de l'integrer au pad.
 *
 *  ⚠️ La HuskyLens doit etre reglee en I2C : ecran -> General Settings ->
 *     Protocol -> "I2C". Adresse par defaut 0x32.
 *
 *  Cablage (ESP32 classique) :
 *     HuskyLens SDA -> GPIO21     HuskyLens SCL -> GPIO22
 *     HuskyLens 5V  -> 5V (VIN)   HuskyLens GND -> GND
 *     (21/22 = broches I2C par defaut du classique ; PAS 11/13 qui sont la flash.)
 *
 *  Carte : ESP32 classique.  FQBN : esp32:esp32:esp32
 *  Librairie : HUSKYLENS (DFRobot).
 */
#include <Arduino.h>
#include <Wire.h>
#include "HUSKYLENS.h"

#define PIN_SDA 21
#define PIN_SCL 22
HUSKYLENS huskylens;

// Scan du bus (la HuskyLens doit apparaitre a 0x32).
void scanI2C(){
  Serial.println("Scan du bus I2C...");
  uint8_t found=0;
  for(uint8_t addr=1; addr<127; addr++){
    Wire.beginTransmission(addr);
    if(Wire.endTransmission()==0){
      Serial.printf("  peripherique a 0x%02X%s\n", addr, (addr==0x32)?"  <- HuskyLens":"");
      found++;
    }
  }
  if(!found) Serial.println("  AUCUN : cablage / alim 5V / mode Protocol=I2C sur la camera.");
}

void setup(){
  Serial.begin(115200);
  while(!Serial && millis()<2000){}
  Serial.println("\n=== TEST HUSKYLENS I2C / manette (ESP32 classique) ===");
  Serial.printf("I2C : SDA=%d  SCL=%d\n", PIN_SDA, PIN_SCL);

  Wire.begin(PIN_SDA, PIN_SCL, 100000);
  scanI2C();

  if(!huskylens.begin(Wire)){
    Serial.println("HuskyLens INTROUVABLE en I2C.");
    Serial.println("  -> Verifier : mode Protocol = I2C, SDA=21/SCL=22, alim 5V, GND commun.");
  } else {
    Serial.println("HuskyLens OK (I2C 0x32). Approcher un objet/visage appris.\n");
  }
}

void loop(){
  if(!huskylens.request()){
    Serial.println("[HL] pas de reponse (request KO)");
    delay(300);
    return;
  }
  if(!huskylens.available()){
    Serial.println("[HL] rien vu");
  } else {
    int n=0;
    while(huskylens.available()){
      HUSKYLENSResult r = huskylens.read();
      Serial.printf("[HL] #%d  id=%d  x=%d y=%d  w=%d h=%d\n",
                    ++n, r.ID, r.xCenter, r.yCenter, r.width, r.height);
    }
  }
  delay(200);
}
