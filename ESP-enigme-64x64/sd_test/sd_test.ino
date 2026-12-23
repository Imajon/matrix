/*
 * SD_TEST — verifie le lecteur micro-SD (SPI) de la borne ENIGME 4x64
 * ESP32-S3 : SCK=38  MOSI=39  MISO=40  CS=41   (cf. branchement-sd.html)
 *
 * Au demarrage puis a chaque touche envoyee au moniteur serie (115200) :
 *   1) monte la carte (20 MHz, repli 4 MHz) et affiche type / capacite
 *   2) liste la racine
 *   3) ecrit 64 Ko dans /sdtest.bin, les relit, compare, mesure les debits
 *   4) efface le fichier de test
 * Carte absente : retente toutes les 3 s. Aucune autre dependance (pas de matrice).
 */
#include <SPI.h>
#include <SD.h>

#define SD_SCK  38
#define SD_MOSI 39
#define SD_MISO 40
#define SD_CS   41
SPIClass spiSD(HSPI);

static const char *TEST_FILE = "/sdtest.bin";
static const size_t BLOCK = 1024, BLOCKS = 64;      // 64 Ko

static const char *typeName(uint8_t t) {
  switch (t) { case CARD_MMC: return "MMC"; case CARD_SD: return "SDSC";
               case CARD_SDHC: return "SDHC/SDXC"; default: return "inconnu"; }
}

static bool mount() {
  SD.end();
  spiSD.begin(SD_SCK, SD_MISO, SD_MOSI, SD_CS);
  const uint32_t speeds[] = {20000000, 4000000};
  for (uint32_t f : speeds) {
    if (SD.begin(SD_CS, spiSD, f) && SD.cardType() != CARD_NONE) {
      Serial.printf("  monte a %lu MHz\n", f / 1000000UL);
      return true;
    }
    SD.end();
  }
  return false;
}

static void listRoot() {
  File root = SD.open("/");
  if (!root) { Serial.println("  ouverture de / impossible"); return; }
  int n = 0;
  for (File f = root.openNextFile(); f; f = root.openNextFile()) {
    Serial.printf("  %s %-28s %10u o\n", f.isDirectory() ? "[D]" : "   ", f.name(), (unsigned)f.size());
    if (++n >= 20) { Serial.println("  ... (20 premieres entrees)"); break; }
  }
  if (!n) Serial.println("  (vide)");
}

static bool speedTest() {
  uint8_t buf[BLOCK];
  uint32_t t0 = millis();
  File f = SD.open(TEST_FILE, FILE_WRITE);
  if (!f) { Serial.println("  ecriture : ouverture impossible (carte verrouillee / FAT32 ?)"); return false; }
  for (size_t b = 0; b < BLOCKS; b++) {
    for (size_t i = 0; i < BLOCK; i++) buf[i] = (uint8_t)(b * 31 + i);
    if (f.write(buf, BLOCK) != BLOCK) { Serial.println("  ecriture incomplete"); f.close(); return false; }
  }
  f.close();
  uint32_t tw = millis() - t0;

  t0 = millis();
  f = SD.open(TEST_FILE, FILE_READ);
  if (!f) { Serial.println("  relecture : ouverture impossible"); return false; }
  size_t bad = 0;
  for (size_t b = 0; b < BLOCKS; b++) {
    if (f.read(buf, BLOCK) != BLOCK) { Serial.println("  lecture incomplete"); f.close(); return false; }
    for (size_t i = 0; i < BLOCK; i++) if (buf[i] != (uint8_t)(b * 31 + i)) bad++;
  }
  f.close();
  uint32_t tr = millis() - t0;
  SD.remove(TEST_FILE);

  Serial.printf("  ecriture 64 Ko : %lu ms (%.0f Ko/s)\n", tw, 64000.0 / (tw ? tw : 1));
  Serial.printf("  lecture  64 Ko : %lu ms (%.0f Ko/s)\n", tr, 64000.0 / (tr ? tr : 1));
  Serial.printf("  octets differents : %u\n", (unsigned)bad);
  return bad == 0;
}

static void runTest() {
  Serial.println("\n=== TEST SD ===");
  if (!mount()) {
    Serial.println("  ECHEC : carte non detectee. Verifier :");
    Serial.println("   - carte inseree, formatee FAT32 (32 Go max)");
    Serial.println("   - VCC (5V si module a regulateur), GND commun");
    Serial.println("   - SCK=38 MOSI=39 MISO=40 CS=41 (MOSI/MISO pas inverses)");
    return;
  }
  Serial.printf("  type %s, capacite %llu Mo, utilise %llu Mo\n", typeName(SD.cardType()),
                SD.cardSize() / (1024ULL * 1024ULL), SD.usedBytes() / (1024ULL * 1024ULL));
  listRoot();
  Serial.println(speedTest() ? "  >>> SD OK <<<" : "  >>> SD DEFAILLANTE <<<");
}

void setup() {
  Serial.begin(115200);
  while (!Serial && millis() < 2000) {}
  Serial.println("\nSD_TEST — envoyer une touche pour relancer le test");
  runTest();
}

void loop() {
  static bool ok = false;
  if (Serial.available()) { while (Serial.available()) Serial.read(); runTest(); return; }
  if (!ok) {                                   // pas de carte : on retente doucement
    static uint32_t last = 0;
    if (millis() - last > 3000) { last = millis(); ok = mount(); if (ok) runTest(); }
  }
}
