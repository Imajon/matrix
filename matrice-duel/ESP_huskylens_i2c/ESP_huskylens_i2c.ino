/*
 * Test HuskyLens en I2C
 * -----------------------------------------
 * Cablage I2C :
 *   HuskyLens SDA -> SDA de la carte
 *   HuskyLens SCL -> SCL de la carte
 *   T (Tx) et R (Rx) non utilises en I2C
 *   Sur la HuskyLens : General Settings > Protocol Type > I2C
 *
 * Adresse I2C par defaut : 0x32
 *
 * Bibliotheque requise : "HUSKYLENS" (DFRobot) via le gestionnaire de bibliotheques.
 *
 * Broches SDA/SCL par defaut :
 *   ESP32        : SDA=21  SCL=22
 *   ESP32-S3     : SDA=8   SCL=9   (varie selon la carte)
 *   Arduino Uno  : SDA=A4  SCL=A5
 *   Arduino Nano : SDA=A4  SCL=A5
 */

#include "HUSKYLENS.h"
#include <Wire.h>

HUSKYLENS huskylens;

// Decommenter et adapter si les broches par defaut ne conviennent pas :
 #define SDA_PIN 16
 #define SCL_PIN 4

void printResult(HUSKYLENSResult result);

void setup() {
  Serial.begin(115200);
  while (!Serial) { ; }
  delay(500);
  Serial.println();
  Serial.println("=== Test HuskyLens I2C ===");

#if defined(SDA_PIN) && defined(SCL_PIN)
  Wire.begin(SDA_PIN, SCL_PIN);
#else
  Wire.begin();
#endif

  // Scan I2C : verifie que la camera repond bien a 0x32
  Serial.print("Scan I2C... ");
  Wire.beginTransmission(0x32);
  if (Wire.endTransmission() == 0) {
    Serial.println("peripherique detecte a 0x32 OK");
  } else {
    Serial.println("RIEN a 0x32 -> verifier cablage + protocole I2C sur la camera");
  }

  // Connexion a la HuskyLens
  while (!huskylens.begin(Wire)) {
    Serial.println("begin() echoue !");
    Serial.println(" 1) Verifier le cablage SDA/SCL et l'alimentation.");
    Serial.println(" 2) Sur la camera : Protocol Type = I2C.");
    delay(1000);
  }
  Serial.println("HuskyLens connectee. Detection en cours...");
}

void loop() {
  if (!huskylens.request()) {
    Serial.println("Echec de communication (verifier le cablage).");
  } else if (!huskylens.isLearned()) {
    Serial.println("Rien appris : appuyer sur le bouton d'apprentissage de la camera.");
  } else if (!huskylens.available()) {
    Serial.println("Aucun objet a l'ecran.");
  } else {
    Serial.println("---");
    while (huskylens.available()) {
      HUSKYLENSResult result = huskylens.read();
      printResult(result);
    }
  }
  delay(200);
}

void printResult(HUSKYLENSResult result) {
  if (result.command == COMMAND_RETURN_BLOCK) {
    // Objet detecte : reconnaissance d'objets, tag, couleur, visage...
    Serial.print("BLOCK  xCenter=");
    Serial.print(result.xCenter);
    Serial.print(" yCenter=");
    Serial.print(result.yCenter);
    Serial.print(" w=");
    Serial.print(result.width);
    Serial.print(" h=");
    Serial.print(result.height);
    Serial.print(" ID=");
    Serial.println(result.ID);
  } else if (result.command == COMMAND_RETURN_ARROW) {
    // Suivi de ligne
    Serial.print("ARROW  x0=");
    Serial.print(result.xOrigin);
    Serial.print(" y0=");
    Serial.print(result.yOrigin);
    Serial.print(" xTarget=");
    Serial.print(result.xTarget);
    Serial.print(" yTarget=");
    Serial.print(result.yTarget);
    Serial.print(" ID=");
    Serial.println(result.ID);
  } else {
    Serial.println("Objet inconnu.");
  }
}
