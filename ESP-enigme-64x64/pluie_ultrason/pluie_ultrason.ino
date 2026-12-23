/*
 * PLUIE x ULTRASON — borne ENIGME 4x64, matrice 64x64 + HC-SR04
 * ─────────────────────────────────────────────────────────────────────────────
 *  La pluie est un CHIFFRE ECLATE : chaque colonne est decalee d'autant plus que
 *  le joueur est loin de la bonne distance. A la distance cible, les colonnes se
 *  recollent et le chiffre se lit. Tenir 1,2 s -> cadre or + chiffre, puis
 *  nouvelle manche (nouvelle cible, nouveau chiffre).
 *
 *  Cablage (cf. branchement-ultrason.html) :
 *    HC-SR04  VCC -> 5V   GND -> GND   TRIG -> GPIO 39
 *             ECHO -> pont diviseur 1k/2k (5 V -> 3,3 V) -> GPIO 38
 *  Matrice : Seengreat v2 (brochage GPIO explicite, sinon ecran noir).
 *
 *  Serie 115200 : affiche distance mesuree + cible. Touche 'g' = jauge de reglage
 *  (curseur cyan / cible or, bord droit) on/off. Touche 'n' = nouvelle manche.
 *  Librairie : ESP32-HUB75-MatrixPanel-I2S-DMA.
 */
#include <Arduino.h>
#include <ESP32-HUB75-MatrixPanel-I2S-DMA.h>
#include <math.h>

// ═══ REGLAGES ═══════════════════════════════════════════════════════════════
#define PIN_TRIG   39
#define PIN_ECHO   38
#define CM_NEAR    15.0f      // distance ramenee a 0
#define CM_FAR     100.0f     // distance ramenee a 1
#define TOL        0.03f      // tolerance sur d (0..1) : ~2,5 cm
#define HOLD_MS    1200       // temps a tenir dans la tolerance
#define SOLVED_MS  6000       // duree de l'ecran de succes
#define NO_ECHO_MS 600        // sans echo plus longtemps : joueur absent = "loin"
#define GLOBAL_BRIGHTNESS 90   // comme enigme_64x64 (200 = pointes de courant sur l'alim USB)
#define FLIP_SETTLE_MS 24      // > 1 cycle d'affichage (~16-20 ms) apres chaque flip
#define PANEL_W 64
#define PANEL_H 64

MatrixPanel_I2S_DMA *matrix = nullptr;
static const uint8_t IV[3] = {235, 226, 205}, TE[3] = {70, 200, 215}, GO[3] = {255, 190, 90};

// ═══ CAPTEUR (tache dediee : pulseIn bloque jusqu'a 25 ms) ═══════════════════
volatile float    distCm = -1;       // mediane des 5 dernieres mesures
volatile uint32_t distAt = 0;        // millis() de la derniere mesure valide

void sonarTask(void *) {
  pinMode(PIN_TRIG, OUTPUT); pinMode(PIN_ECHO, INPUT);
  float h[5]; int n = 0;
  for (;;) {
    digitalWrite(PIN_TRIG, LOW);  delayMicroseconds(3);
    digitalWrite(PIN_TRIG, HIGH); delayMicroseconds(10);
    digitalWrite(PIN_TRIG, LOW);
    unsigned long us = pulseIn(PIN_ECHO, HIGH, 25000);        // 25 ms ~ 4 m
    if (us) {
      h[n++ % 5] = us / 58.0f;
      if (n >= 5) {
        float t[5]; memcpy(t, h, sizeof t);
        for (int i = 1; i < 5; i++) for (int j = i; j > 0 && t[j] < t[j - 1]; j--) { float x = t[j]; t[j] = t[j - 1]; t[j - 1] = x; }
        distCm = t[2]; distAt = millis();
      }
    }
    vTaskDelay(pdMS_TO_TICKS(40));                           // ~25 mesures/s
  }
}

// ═══ DESSIN ═════════════════════════════════════════════════════════════════
static inline void px(int x, int y, const uint8_t *c, float a) {
  if ((unsigned)x >= PANEL_W || (unsigned)y >= PANEL_H) return;
  if (a > 1) a = 1;
  if (a <= 0) return;
  matrix->drawPixelRGB888(x, y, c[0] * a, c[1] * a, c[2] * a);
}
static void frameRect(float f, const uint8_t *c, float a) {       // cadre fin, f = fraction tracee
  int n = (int)(4 * 62 * f);
  for (int d = 0; d < n; d++) {
    int s = d / 62, u = d % 62, x, y;
    switch (s) { case 0: x = 1 + u; y = 1; break; case 1: x = 62; y = 1 + u; break;
                 case 2: x = 62 - u; y = 62; break; default: x = 1; y = 62 - u; }
    px(x, y, c, a);
  }
}

// Chiffres 5x7 (0..9), agrandis x6 -> 30x42 px.
const uint8_t DIG[10][7] PROGMEM = {
  {0x0E,0x11,0x13,0x15,0x19,0x11,0x0E},{0x04,0x0C,0x04,0x04,0x04,0x04,0x0E},
  {0x0E,0x11,0x01,0x02,0x04,0x08,0x1F},{0x1F,0x02,0x04,0x02,0x01,0x11,0x0E},
  {0x02,0x06,0x0A,0x12,0x1F,0x02,0x02},{0x1F,0x10,0x1E,0x01,0x01,0x11,0x0E},
  {0x06,0x08,0x10,0x1E,0x11,0x11,0x0E},{0x1F,0x01,0x02,0x04,0x08,0x08,0x08},
  {0x0E,0x11,0x11,0x0E,0x11,0x11,0x0E},{0x0E,0x11,0x11,0x0F,0x01,0x02,0x0C}};
static bool mask[PANEL_W * PANEL_H];
static void buildMask(int digit) {
  memset(mask, 0, sizeof mask);
  for (int r = 0; r < 7; r++) {
    uint8_t bits = pgm_read_byte(&DIG[digit][r]);
    for (int c = 0; c < 5; c++) if (bits & (0x10 >> c))
      for (int dy = 0; dy < 6; dy++) for (int dx = 0; dx < 6; dx++)
        mask[(11 + r * 6 + dy) * PANEL_W + 17 + c * 6 + dx] = true;
  }
}

// Fond de pluie : 21 colonnes, tete claire + queue cyan.
struct Drop { float y, v; };
static Drop drops[21];
static void rain(float amp) {
  for (int i = 0; i < 21; i++) {
    Drop &d = drops[i]; d.y += d.v;
    if (d.y > PANEL_H + 8) { d.y = -random(2, 30); d.v = 0.5f + random(0, 90) / 100.0f; }
    int x = 1 + i * 3;
    px(x, (int)d.y, IV, .9f * amp);
    for (int k = 1; k < 5; k++) px(x, (int)d.y - k, TE, (.5f - k * .1f) * amp);
  }
}
static float hx[PANEL_W];                       // graine par colonne, -1..1

// ═══ ETAT ═══════════════════════════════════════════════════════════════════
enum State { S_PLAY, S_SOLVED };
State state = S_PLAY;
float target = .5f, dS = 1.0f;                  // cible et distance lissee (0..1)
int digit = 7;
uint32_t holdMs = 0, solvedAt = 0, lastMs = 0, lastFlipAt = 0;
bool gauge = true;

static void newRound() {
  target = 0.2f + random(0, 61) / 100.0f;       // 0,2 .. 0,8
  digit = 1 + random(0, 9); buildMask(digit);
  state = S_PLAY; holdMs = 0;
  Serial.printf("[MANCHE] chiffre %d, cible %.0f cm (d=%.2f)\n", digit, CM_NEAR + target * (CM_FAR - CM_NEAR), target);
}
static float readD() {                           // distance courante en 0..1
  float cm = distCm; uint32_t age = millis() - distAt;
  if (cm < 0 || age > NO_ECHO_MS) return 1.0f;   // personne devant : "loin"
  float d = (cm - CM_NEAR) / (CM_FAR - CM_NEAR);
  return d < 0 ? 0 : (d > 1 ? 1 : d);
}

void setup() {
  Serial.begin(115200); delay(200);
  Serial.println("\nPLUIE x ULTRASON — HC-SR04 TRIG=39 ECHO=38");
  HUB75_I2S_CFG cfg(PANEL_W, PANEL_H, 1);
  cfg.gpio.r1 = 18; cfg.gpio.g1 = 8;  cfg.gpio.b1 = 17;
  cfg.gpio.r2 = 16; cfg.gpio.g2 = 1;  cfg.gpio.b2 = 15;
  cfg.gpio.a  = 7;  cfg.gpio.b  = 48; cfg.gpio.c  = 6;
  cfg.gpio.d  = 47; cfg.gpio.e  = 2;
  cfg.gpio.clk = 5; cfg.gpio.lat = 21; cfg.gpio.oe = 4;
  cfg.i2sspeed = HUB75_I2S_CFG::HZ_8M;
  cfg.double_buff = true;
  matrix = new MatrixPanel_I2S_DMA(cfg);
  matrix->begin(); matrix->setBrightness8(GLOBAL_BRIGHTNESS); matrix->clearScreen();

  randomSeed(esp_random());
  for (int x = 0; x < PANEL_W; x++) { float s = sinf(x * 12.9898f) * 43758.5453f; hx[x] = (s - floorf(s)) * 2 - 1; }
  for (int i = 0; i < 21; i++) { drops[i].y = -random(0, 64); drops[i].v = 0.5f + random(0, 90) / 100.0f; }
  xTaskCreatePinnedToCore(sonarTask, "sonar", 2048, nullptr, 1, nullptr, 0);   // coeur 0 : loop() (affichage) reste libre sur le coeur 1
  newRound();
  matrix->flipDMABuffer(); lastFlipAt = millis();   // sans ca, le 1er ecran n'apparait pas (double buffer)
}

void loop() {
  if (Serial.available()) {
    char c = Serial.read();
    if (c == 'g') gauge = !gauge; else if (c == 'n') newRound();
  }
  // Sur S3 flipDMABuffer() ne bloque pas : repeindre (clearScreen) avant la fin du cycle
  // d'affichage = dessiner dans le buffer encore affiche -> image moitie ecrite / ecran vide.
  // On attend donc FLIP_SETTLE_MS depuis le dernier flip (methode d'enigme_64x64).
  if (millis() - lastFlipAt < FLIP_SETTLE_MS) { delay(1); return; }
  uint32_t now = millis();
  uint32_t dt = now - lastMs; lastMs = now;

  dS += (readD() - dS) * 0.25f;                  // lissage
  float fl = dS - target;                        // ecart signe a la cible
  float t = now / 1000.0f;

  if (state == S_PLAY) {
    holdMs = (fabsf(fl) < TOL) ? holdMs + dt : (holdMs > 2 * dt ? holdMs - 2 * dt : 0);
    if (holdMs >= HOLD_MS) { state = S_SOLVED; solvedAt = now; Serial.printf("[RESOLU] chiffre %d\n", digit); }
  } else if (now - solvedAt > SOLVED_MS) newRound();

  matrix->clearScreen();
  rain(state == S_PLAY ? 0.35f : 0.5f);
  if (state == S_PLAY) {
    for (int x = 0; x < PANEL_W; x++) {
      int off = lroundf(fl * hx[x] * (70 + 25 * sinf(t * 1.7f + x)));
      for (int y = 0; y < PANEL_H; y++) if (mask[y * PANEL_W + x]) {
        int yy = ((y + off) % PANEL_H + PANEL_H) % PANEL_H;
        px(x, yy, IV, .95f); px(x, yy - 1, TE, .35f);
      }
    }
    if (holdMs) frameRect((float)holdMs / HOLD_MS, GO, .55f);
    if (gauge) {                                  // jauge de reglage (bord droit)
      for (int y = 6; y <= 58; y++) px(62, y, IV, .25f);
      int ty = 6 + (int)(target * 52), cy = 6 + (int)(dS * 52);
      for (int k = -2; k <= 2; k++) px(62 + k, ty, GO, .9f);
      px(61, cy, TE, 1); px(63, cy, TE, 1);
    }
  } else {
    uint32_t age = now - solvedAt;
    frameRect(min(1.0f, age / 500.0f), GO, .6f + .25f * sinf(t * 2));
    float f = min(1.0f, age / 700.0f);
    for (int i = 0; i < PANEL_W * PANEL_H; i++) if (mask[i]) px(i % PANEL_W, i / PANEL_W, GO, f);
  }
  matrix->flipDMABuffer(); lastFlipAt = millis();

  static uint32_t lp = 0;
  if (now - lp > 250) { lp = now; Serial.printf("cm=%.1f  d=%.2f  cible=%.2f  ecart=%+.2f\n", (float)distCm, dS, target, fl); }
}
