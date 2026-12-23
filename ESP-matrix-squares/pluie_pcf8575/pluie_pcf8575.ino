/*
 * PLUIE + PCF8575 — 2 x matrice 64x64 chaînées (128x64) sur ESP32-S3
 * Reprend l'effet MATRIX de vagues_128x64.ino et lui branche des boutons via un
 * expandeur I/O I2C PCF8575. Chaque bouton a un effet immédiat et visible sur la
 * pluie, et sa trace sur le port série : de quoi juger la réactivité à l'œil et
 * vérifier le câblage sans instrument.
 *
 * ── Câblage ────────────────────────────────────────────────────────────────
 *   VCC -> 3V3        SDA -> GPIO 11        A0/A1/A2 -> GND (adresse 0x20)
 *   GND -> GND        SCL -> GPIO 13
 *
 *   Chaque bouton se câble entre sa broche (P0..P5) et GND : un appui = niveau
 *   BAS. Les entrées du PCF8575 n'ont qu'un pull-up interne d'une centaine de
 *   microampères, beaucoup trop faible à côté de deux panneaux LED qui commutent
 *   des ampères. AJOUTER UNE RÉSISTANCE DE 10 kOhm ENTRE CHAQUE BROCHE UTILISÉE
 *   ET LE 3V3 : c'est le seul vrai remède aux déclenchements fantômes, le
 *   filtrage logiciel ci-dessous ne fait que limiter les dégâts.
 *
 * ── Broches prises en compte ───────────────────────────────────────────────
 *   Une broche du PCF8575 laissée en l'air ne tient pas son niveau haut : elle
 *   retombe à zéro et serait lue comme « appuyée en permanence ». Seules les
 *   broches déclarées dans FIXED_MASK sont donc exploitées — actuellement
 *   P2 et P3. Pour en ajouter une, additionner son bit dans FIXED_MASK.
 *   La liste retenue est affichée sur le port série au démarrage.
 *
 *   AUTO_DETECT propose de déduire cette liste au démarrage, mais le critère
 *   (broche encore haute après 500 ms) ne devient fiable qu'une fois les
 *   pull-ups externes en place : sans eux, une broche à bouton nu retombe
 *   exactement comme une broche en l'air.
 *
 * ── Potentiomètre ──────────────────────────────────────────────────────────
 *   Les deux extrémités de la piste sur 3V3 et GND, le curseur sur GPIO 9
 *   (bloc ADC1, utilisable même si du WiFi est ajouté plus tard). Un
 *   condensateur de 100 nF entre curseur et GND est vivement conseillé : c'est
 *   typiquement le nœud que les panneaux LED viennent perturber.
 *   Il pilote la vitesse de chute en continu — le meilleur test de réactivité,
 *   puisqu'on voit immédiatement si la réponse suit la main.
 *
 * ── Buzzer sur P6 ──────────────────────────────────────────────────────────
 *   Câblé entre le 3V3 et P6 : la broche ne sait qu'absorber du courant, donc
 *   c'est le niveau BAS qui déclenche le son. Résistance de 100 Ohm en série
 *   conseillée, et un transistor si le buzzer dépasse 20 mA.
 *
 *   Une broche du PCF8575 ne sait que commuter : la hauteur du son n'est donc
 *   pas pilotable, et c'est le RYTHME qui distingue les contrôles (un bip
 *   court, deux courts, un long...). Chaque bouton a sa signature, et le
 *   potentiomètre émet un clic bref à chaque palier franchi. Au repos, la
 *   broche reste haute : aucun son.
 *
 * ── Ce que fait chaque bouton ──────────────────────────────────────────────
 *   P0 : sens de la pluie (monte <-> descend)
 *   P1 : teinte par colonne <-> par ligne
 *   P2 : rafale — relance toutes les gouttes
 *   P3 : densité de colonnes actives (25 / 50 / 75 / 100 %)
 *   P4 : tête de goutte blanche ou colorée
 *   P5 : couleur <-> monochrome
 *
 *   Témoins en haut à gauche : un pavé par broche surveillée. Éteint = broche
 *   ignorée (non câblée), sombre = câblée au repos, vif = appuyée.
 *
 * Carte : ESP32-S3 + adaptateur Seengreat RGB Matrix Adapter Board (E).
 * Librairies : ESP32-HUB75-MatrixPanel-I2S-DMA, PCF8575 (Rob Tillaart)
 */

#include <Arduino.h>
#include <ESP32-HUB75-MatrixPanel-I2S-DMA.h>
#include <Wire.h>
#include <PCF8575.h>
#include <math.h>
#include <string.h>

// ═══════════════════════════════════════════════════════════════════════════
//  PARAMÈTRES MODIFIABLES
// ═══════════════════════════════════════════════════════════════════════════
// Pluie
int   RAIN_TRAIL_MIN  = 8;    // longueur mini d'une traînée (px)
int   RAIN_TRAIL_MAX  = 26;   // longueur maxi d'une traînée (px)
float RAIN_SPEED_MIN  = 0.15f;// vitesse mini de chute (px/frame)
float RAIN_SPEED_MAX  = 0.75f;// vitesse maxi de chute (px/frame)
int   RAIN_DENSITY    = 70;   // % de colonnes actives (piloté par P3)
int   RAIN_LEVEL_MIN  = 70;   // intensité mini d'une traînée (0..255)
int   RAIN_LEVEL_MAX  = 255;  // intensité maxi — tirée au sort par goutte
int   RAIN_HUE_SPAN   = 60;   // amplitude du dégradé le long de la traînée
int   RAIN_HUE_MODE   = 0;    // 0 = teinte par colonne | 1 = par ligne (P1)
bool  RAIN_WHITE_HEAD = true; // tête de goutte quasi blanche (P4)
bool  RAIN_UP         = true; // true = les gouttes montent (P0)
uint8_t SATURATION    = 255;
bool  USE_COLOR       = true; // (P5)
uint8_t GLOBAL_BRIGHTNESS = 70;

// Boutons / expandeur
#define I2C_SDA       11      // libre avec l'adaptateur Seengreat (V1 et V2)
#define I2C_SCL       13
#define I2C_FREQ      100000  // 100 kHz, comme les autres sketches du projet
#define PCF_ADDR      0x20    // A0/A1/A2 à la masse
#define NBTN          6       // broches surveillées : P0..P(NBTN-1)

#define AUTO_DETECT   false   // true  = les broches câblées sont détectées au boot
                              // false = utiliser FIXED_MASK ci-dessous. C'est le
                              // réglage fiable tant que les broches n'ont pas
                              // leur pull-up externe : sans lui, une broche à
                              // bouton nu retombe comme une broche en l'air et
                              // la détection ne peut pas les distinguer.
#define FIXED_MASK    0x003F  // P0 à P5 actives.
                              // P0=0x01 P1=0x02 P2=0x04 P3=0x08 P4=0x10 P5=0x20,
                              // à additionner pour choisir les broches.
                              // Rappel : une broche déclarée ici mais non câblée
                              // retombe à zéro et sera vue « appuyée ».

// Potentiomètre sur l'ADC de l'ESP32-S3 (pas sur l'expandeur : le PCF8575 est
// purement numérique, il n'a aucun convertisseur analogique).
#define POT_ENABLE    true
#define POT_PIN       9       // GPIO 9 = ADC1, libre avec l'adaptateur Seengreat
#define POT_SMOOTH    0.15f   // lissage exponentiel (1 = brut, 0.1 = très lisse)
#define POT_DEADBAND  90      // Variation mini (sur 4095) pour prendre en compte
                              // un mouvement. Mesuré sur ce montage : au repos,
                              // la valeur lue oscille d'environ 55 points — le
                              // seuil doit rester au-dessus, sinon le sketch
                              // croit que la main bouge en permanence.
#define POT_SPEED_MIN 0.20f   // vitesse de chute en butée basse (multiplicateur)
#define POT_SPEED_MAX 3.00f   // vitesse de chute en butée haute
#define POT_TICK_STEPS 16     // nombre de paliers sur la course : un clic est
                              // émis à chaque franchissement. Monter cette
                              // valeur pour un retour plus fin (et plus bavard).
#define POT_TICK_HYST 60      // Hystérésis autour d'un palier. Sans elle, une
                              // valeur posée pile sur une frontière la franchit
                              // dans les deux sens au gré du bruit, et le buzzer
                              // clique en boucle alors que rien ne bouge.

// Buzzer sur une broche de l'expandeur (tout-ou-rien, hauteur non pilotable).
#define BUZZ_ENABLE   true
#define BUZZ_PIN      6       // broche du PCF8575 (hors FIXED_MASK)
#define BUZZ_ON_LOW   true    // buzzer entre 3V3 et la broche : LOW = son
#define DETECT_DELAY_MS 500   // délai avant la lecture de détection : le temps
                              // que les broches sans tirage réel retombent.
                              // ATTENTION : tant que les broches utilisées n'ont
                              // pas de pull-up externe de 10 kOhm, elles
                              // retombent elles aussi et la détection les écarte.
                              // Si un bouton câblé n'apparaît pas dans la liste,
                              // c'est le signe qu'il lui manque sa résistance —
                              // en dépannage, passer AUTO_DETECT à false.

#define INTEG_MAX     4       // Intégrateur d'anti-rebond, en frames (~16 ms).
                              // Chaque lecture BASSE incrémente le compteur d'une
                              // broche, chaque lecture HAUTE le décrémente, et
                              // seuls les extrêmes valident un état. Un appui
                              // franc est vu en ~64 ms ; un parasite qui alterne
                              // fait osciller le compteur sans jamais atteindre
                              // d'extrémité, donc il est rejeté par construction.
                              // Monter à 6 si du bruit passe encore.
#define SETTLE_MS     1500    // Aucun déclenchement pendant ce délai après le
                              // démarrage : la mise en route du DMA et l'appel de
                              // courant des panneaux perturbent les entrées.
#define LOG_RAW       false   // true = trace chaque changement du mot d'entrée

#define HUD_ENABLE    true    // témoins d'état en haut à gauche
#define DIAGNOSTIC    false   // séquence rouge/vert/cadre au démarrage
#define DIAG_STEP_MS  1500

#define SEENGREAT_VERSION 2   // révision de l'adaptateur : mettre 1 ou 2

// Anti-scintillement. La librairie s'arrête dès qu'elle atteint MIN_REFRESH_HZ,
// dont la valeur par défaut (60) est pile au seuil de perception — et deux
// panneaux chaînés doublent le temps de balayage d'une trame.
#define MIN_REFRESH_HZ    120 // rafraîchissement visé (Hz)
#define COLOR_DEPTH_BITS  6   // 8 = couleurs max | 6 = trame plus courte donc
                              // rafraîchissement plus élevé.
#define I2S_FAST          false // true = horloge 16 MHz au lieu de 8 MHz
// ═══════════════════════════════════════════════════════════════════════════

// ─── Configuration panneaux ──────────────────────────────────────────────────
#define PANEL_RES_X 64
#define PANEL_RES_Y 64
#define PANEL_CHAIN 2
#define PANEL_W (PANEL_RES_X * PANEL_CHAIN)
#define PANEL_H PANEL_RES_Y

MatrixPanel_I2S_DMA *matrix = nullptr;
PCF8575 pcf(PCF_ADDR);
bool pcfOK = false;

// ─── Framebuffer (fusion par maximum) ────────────────────────────────────────
uint8_t fb[PANEL_H * PANEL_W * 3];
inline void fbClear() { memset(fb, 0, sizeof(fb)); }

// Goutte de pluie. Déclarée AVANT toute fonction : l'IDE Arduino insère ses
// prototypes auto-générés juste après les #include, et un type maison dans une
// signature casserait la compilation. Les fonctions prennent donc un indice.
struct Drop {
    float   head;
    float   speed;
    int     trail;
    uint8_t hue;
    int     span;
    uint8_t level;
    bool    active;
};
Drop rain[PANEL_W];

// ─── État des boutons ────────────────────────────────────────────────────────
const char* BTN_NAME[NBTN]   = { "P0", "P1", "P2", "P3", "P4", "P5" };
bool          btnState[NBTN];      // true = appuyé
unsigned long btnSince[NBTN];      // date du dernier changement (pour la durée)
int           hudFlash[NBTN];

// Séquenceur du buzzer : durées en ms, en alternance son / silence / son...
// Joué sans bloquer la boucle de rendu, donc sans delay().
#define BUZZ_MAX_STEPS 8
uint16_t      buzzSeq[BUZZ_MAX_STEPS];
int           buzzLen = 0, buzzIdx = 0;
unsigned long buzzNext = 0;
bool          buzzSounding = false;

float    speedMult  = 1.0f;  // multiplicateur de vitesse (potentiomètre)
int      potStep    = -1;    // palier courant du potentiomètre (pour le clic)
float    potFilt    = 0.0f;  // valeur ADC lissée
int      potLast    = -1000; // dernière valeur retenue (pour la zone morte)

uint16_t activeMask = 0;     // broches réellement exploitées
uint16_t inWord     = 0xFFFF;// mot d'entrée filtré
uint8_t  integ[16];          // intégrateur d'anti-rebond, par broche
int      i2cErrors  = 0;

// ─── Utilitaires couleur / dessin ────────────────────────────────────────────
void hsv2rgb(uint8_t h, uint8_t s, uint8_t v, uint8_t &r, uint8_t &g, uint8_t &b) {
    uint8_t region = h / 43;
    uint8_t rem    = (h - region * 43) * 6;
    uint8_t p = (v * (255 - s)) >> 8;
    uint8_t q = (v * (255 - ((s * rem) >> 8))) >> 8;
    uint8_t t = (v * (255 - ((s * (255 - rem)) >> 8))) >> 8;
    switch (region) {
        case 0:  r = v; g = t; b = p; break;
        case 1:  r = q; g = v; b = p; break;
        case 2:  r = p; g = v; b = t; break;
        case 3:  r = p; g = q; b = v; break;
        case 4:  r = t; g = p; b = v; break;
        default: r = v; g = p; b = q; break;
    }
}

inline void putRGB(int x, int y, uint8_t r, uint8_t g, uint8_t b) {
    if (x < 0 || x >= PANEL_W || y < 0 || y >= PANEL_H) return;
    int i = (y * PANEL_W + x) * 3;
    if (r > fb[i])     fb[i]     = r;
    if (g > fb[i + 1]) fb[i + 1] = g;
    if (b > fb[i + 2]) fb[i + 2] = b;
}

inline void plotSat(int x, int y, uint8_t hue, uint8_t sat, float f) {
    if (f <= 0.0f) return;
    if (f > 1.0f) f = 1.0f;
    uint8_t v = (uint8_t)(255.0f * f);
    uint8_t r, g, b;
    if (USE_COLOR) hsv2rgb(hue, sat, v, r, g, b);
    else           r = g = b = v;
    putRGB(x, y, r, g, b);
}

void fillRect(int x0, int y0, int w, int h, uint8_t r, uint8_t g, uint8_t b) {
    for (int y = y0; y < y0 + h; y++)
        for (int x = x0; x < x0 + w; x++) putRGB(x, y, r, g, b);
}

void fbPush() {
    int i = 0;
    for (int y = 0; y < PANEL_H; y++)
        for (int x = 0; x < PANEL_W; x++, i += 3)
            matrix->drawPixelRGB888(x, y, fb[i], fb[i + 1], fb[i + 2]);
}

float frand(float lo, float hi) {
    return lo + (hi - lo) * (random(0, 10000) / 10000.0f);
}

// ─── Pluie ───────────────────────────────────────────────────────────────────
void newDrop(int i, bool spread) {
    Drop &d  = rain[i];
    d.head   = spread ? -frand(0, PANEL_H) : -frand(0, 12);
    d.speed  = frand(RAIN_SPEED_MIN, RAIN_SPEED_MAX);
    d.trail  = RAIN_TRAIL_MIN + (int)random(0, max(1, RAIN_TRAIL_MAX - RAIN_TRAIL_MIN + 1));
    d.hue    = (uint8_t)random(0, 256);
    d.span   = (random(0, 2) ? +1 : -1) * (int)random(0, RAIN_HUE_SPAN + 1);
    d.level  = (uint8_t)random(RAIN_LEVEL_MIN, RAIN_LEVEL_MAX + 1);
    d.active = (random(0, 100) < RAIN_DENSITY);
}

void rainInit() {
    for (int x = 0; x < PANEL_W; x++) newDrop(x, true);
}

// Change la densité sans relancer la pluie : on ne retire au sort que le
// drapeau actif/inactif, les gouttes en cours gardent leur position.
void applyDensity() {
    for (int x = 0; x < PANEL_W; x++) rain[x].active = (random(0, 100) < RAIN_DENSITY);
}

uint8_t rainHue(int i, int y, float t) {
    if (RAIN_HUE_MODE == 1) return (uint8_t)((int)(y * 255.0f / PANEL_H) & 0xFF);
    return (uint8_t)((rain[i].hue + (int)(rain[i].span * t)) & 0xFF);
}

void renderMatrix() {
    for (int x = 0; x < PANEL_W; x++) {
        Drop &d = rain[x];

        if (!d.active) {
            if (random(0, 1000) < 6) newDrop(x, false);
            continue;
        }

        d.head += d.speed * speedMult;

        for (int k = 0; k < d.trail; k++) {
            int p = (int)d.head - k;
            if (p < 0 || p >= PANEL_H) continue;
            int y = RAIN_UP ? (PANEL_H - 1 - p) : p;

            float t = (float)k / d.trail;
            float f = 1.0f - t;
            f = f * f;
            float lvl = d.level / 255.0f;

            if (k == 0 && RAIN_WHITE_HEAD)
                plotSat(x, y, rainHue(x, y, 0.0f), 70, lvl);
            else
                plotSat(x, y, rainHue(x, y, t), SATURATION, f * lvl);
        }

        if (d.head - d.trail > PANEL_H) newDrop(x, false);
    }
}

// ─── Témoins d'état ──────────────────────────────────────────────────────────
// Un pavé par broche surveillée : éteint = ignorée, sombre = au repos,
// vif = appuyée. Le pavé doit suivre le doigt sans retard perceptible.
void renderHUD() {
    for (int i = 0; i < NBTN; i++) {
        bool used = (activeMask >> i) & 1;
        float f;
        if (!used)              f = 0.04f;              // broche ignorée
        else if (btnState[i])   f = 1.0f;               // appuyée
        else if (hudFlash[i])   f = 0.7f;               // relâchée à l'instant
        else                    f = 0.14f;              // au repos
        uint8_t r, g, b;
        hsv2rgb((uint8_t)(i * 42), 255, (uint8_t)(255 * f), r, g, b);
        fillRect(2 + i * 8, 1, 6, 3, r, g, b);
        if (hudFlash[i] > 0) hudFlash[i]--;
    }

    // Jauge du potentiomètre, à droite des pavés : le remplissage doit suivre
    // la main sans retard perceptible.
    if (POT_ENABLE) {
        const int x0 = 2 + NBTN * 8, w = 34;
        float f = (speedMult - POT_SPEED_MIN) / (POT_SPEED_MAX - POT_SPEED_MIN);
        int fill = (int)(f * w + 0.5f);
        for (int x = 0; x < w; x++) {
            uint8_t lvl = (x < fill) ? 200 : 20;
            fillRect(x0 + x, 2, 1, 1, lvl, lvl, lvl);
        }
    }
}

// ─── Buzzer ──────────────────────────────────────────────────────────────────
// La broche n'écrit que si l'état change : inutile d'encombrer le bus I2C, qui
// sert déjà à lire les boutons à chaque frame.
void buzzSet(bool on) {
    if (!BUZZ_ENABLE || !pcfOK || on == buzzSounding) return;
    buzzSounding = on;
    pcf.write(BUZZ_PIN, (on == BUZZ_ON_LOW) ? LOW : HIGH);
}

// Démarre un motif. seq = durées en ms : son, silence, son, silence...
void buzzPlay(const uint16_t *seq, int len) {
    if (!BUZZ_ENABLE || !pcfOK) return;
    if (len > BUZZ_MAX_STEPS) len = BUZZ_MAX_STEPS;
    for (int i = 0; i < len; i++) buzzSeq[i] = seq[i];
    buzzLen  = len;
    buzzIdx  = 0;
    buzzNext = millis() + buzzSeq[0];
    buzzSet(true);
}

// À appeler à chaque frame : fait avancer le motif en cours.
void buzzUpdate() {
    if (buzzIdx >= buzzLen) { buzzSet(false); return; }
    if (millis() < buzzNext) return;

    buzzIdx++;
    if (buzzIdx >= buzzLen) { buzzSet(false); return; }
    buzzSet((buzzIdx % 2) == 0);            // indices pairs = son
    buzzNext = millis() + buzzSeq[buzzIdx];
}

// Signature sonore de chaque bouton. Les durées sont arrondies à la frame
// (~16 ms) puisque le motif avance dans la boucle de rendu.
const uint16_t BZ_P0[]  = { 40 };                        // 1 bip court
const uint16_t BZ_P1[]  = { 40, 60, 40 };                // 2 bips courts
const uint16_t BZ_P2[]  = { 160 };                       // 1 bip long
const uint16_t BZ_P3[]  = { 40, 60, 40, 60, 40 };        // 3 bips courts
const uint16_t BZ_P4[]  = { 40, 60, 160 };               // court puis long
const uint16_t BZ_P5[]  = { 160, 60, 40 };               // long puis court
const uint16_t BZ_TICK[] = { 16 };                       // clic du potentiomètre

void buzzForButton(int i) {
    switch (i) {
        case 0: buzzPlay(BZ_P0, 1); break;
        case 1: buzzPlay(BZ_P1, 3); break;
        case 2: buzzPlay(BZ_P2, 1); break;
        case 3: buzzPlay(BZ_P3, 5); break;
        case 4: buzzPlay(BZ_P4, 3); break;
        default: buzzPlay(BZ_P5, 3); break;
    }
}

// ─── Potentiomètre ───────────────────────────────────────────────────────────
// Lu une fois par frame, lissé en exponentiel puis filtré par une zone morte :
// l'ADC de l'ESP32 bruite de quelques dizaines de points, ce qui suffirait à
// faire trembler la vitesse en permanence.
void pollPot() {
    if (!POT_ENABLE) return;

    int raw = analogRead(POT_PIN);
    potFilt += (raw - potFilt) * POT_SMOOTH;
    int val = (int)potFilt;

    if (abs(val - potLast) < POT_DEADBAND) return;
    potLast = val;

    speedMult = POT_SPEED_MIN + (POT_SPEED_MAX - POT_SPEED_MIN) * (val / 4095.0f);
    Serial.printf("[%lu] POT %4d -> vitesse x%.2f\n", millis(), val, speedMult);

    // Un clic par palier franchi : le son marque le mouvement, et se tait dès
    // que la main s'arrête. Il faut sortir du palier courant ÉLARGI de
    // l'hystérésis pour déclencher, sinon le bruit suffirait à faire cliquer.
    const int stepW = 4096 / POT_TICK_STEPS;
    if (potStep < 0 ||
        val < potStep * stepW - POT_TICK_HYST ||
        val > (potStep + 1) * stepW + POT_TICK_HYST) {
        potStep = val / stepW;
        buzzPlay(BZ_TICK, 1);
    }
}

// ─── Action associée à chaque bouton ─────────────────────────────────────────
// Renvoie une description courte, tracée sur le port série avec l'appui.
const char* btnAction(int i) {
    switch (i) {
        case 0: RAIN_UP = !RAIN_UP;
                return RAIN_UP ? "sens MONTE" : "sens DESCEND";
        case 1: RAIN_HUE_MODE = (RAIN_HUE_MODE + 1) % 2;
                return RAIN_HUE_MODE ? "teinte PAR LIGNE" : "teinte PAR COLONNE";
        case 2: rainInit();
                return "rafale";
        case 3: RAIN_DENSITY += 25;
                if (RAIN_DENSITY > 100) RAIN_DENSITY = 25;
                applyDensity();
                return "densite modifiee";
        case 4: RAIN_WHITE_HEAD = !RAIN_WHITE_HEAD;
                return RAIN_WHITE_HEAD ? "tete BLANCHE" : "tete COLOREE";
        default: USE_COLOR = !USE_COLOR;
                return USE_COLOR ? "COULEUR" : "MONOCHROME";
    }
}

// ─── Lecture de l'expandeur ──────────────────────────────────────────────────
void pollInputs() {
    if (!pcfOK) return;

    // Les broches hors activeMask sont forcées à 1 = relâchées.
    uint16_t raw = pcf.read16() | (uint16_t)~activeMask;
    if (pcf.lastError() != PCF8575_OK) {
        // read16() renvoie la derniere valeur connue quand la transaction rate :
        // une erreur isolee ne dit rien, on n'abandonne qu'apres une serie.
        if (++i2cErrors >= 10) {
            pcfOK = false;
            Serial.println("[PCF8575] lectures en erreur - module perdu");
        }
        return;
    }
    i2cErrors = 0;

    static uint16_t lastRaw = 0xFFFF;
    if (LOG_RAW && raw != lastRaw) {
        Serial.printf("[%lu] brut 0x%04X\n", millis(), raw);
        lastRaw = raw;
    }

    // Intégrateur par broche : le niveau bas fait monter le compteur, le niveau
    // haut le fait descendre, et seuls les extremes valident un etat.
    for (int i = 0; i < 16; i++) {
        uint16_t m = 1 << i;
        if (raw & m) { if (integ[i] > 0) integ[i]--; }
        else         { if (integ[i] < INTEG_MAX) integ[i]++; }

        if (integ[i] == 0)              inWord |= m;
        else if (integ[i] >= INTEG_MAX) inWord &= ~m;
    }

    unsigned long now = millis();

    // Pendant la stabilisation, on suit l'état sans jamais générer de front.
    if (now < SETTLE_MS) {
        for (int i = 0; i < NBTN; i++) btnState[i] = ((inWord >> i) & 1) == 0;
        return;
    }

    for (int i = 0; i < NBTN; i++) {
        if (((activeMask >> i) & 1) == 0) continue;      // broche non câblée

        bool pressed = ((inWord >> i) & 1) == 0;
        if (pressed == btnState[i]) continue;

        btnState[i] = pressed;
        if (pressed) {
            Serial.printf("[%lu] %s APPUI    -> %s\n", now, BTN_NAME[i], btnAction(i));
            buzzForButton(i);
            hudFlash[i] = 6;
        } else {
            Serial.printf("[%lu] %s RELACHE  (%lu ms)\n", now, BTN_NAME[i], now - btnSince[i]);
        }
        btnSince[i] = now;
    }
}

// ─── Diagnostic panneaux (optionnel) ─────────────────────────────────────────
void runDiagnostic() {
    fbClear(); fillRect(0, 0, PANEL_RES_X, PANEL_H, 160, 0, 0);
    fbPush(); matrix->flipDMABuffer(); delay(DIAG_STEP_MS);

    fbClear(); fillRect(PANEL_RES_X, 0, PANEL_RES_X, PANEL_H, 0, 160, 0);
    fbPush(); matrix->flipDMABuffer(); delay(DIAG_STEP_MS);

    fbClear();
    for (int x = 0; x < PANEL_W; x++) { putRGB(x, 0, 180, 180, 180); putRGB(x, PANEL_H - 1, 180, 180, 180); }
    for (int y = 0; y < PANEL_H; y++) { putRGB(0, y, 180, 180, 180); putRGB(PANEL_W - 1, y, 180, 180, 180); }
    fbPush(); matrix->flipDMABuffer(); delay(DIAG_STEP_MS);
}

// ─── Setup ───────────────────────────────────────────────────────────────────
void setup() {
    Serial.begin(115200);
    delay(200);
    Serial.printf("PLUIE + PCF8575 - canvas %dx%d\n", PANEL_W, PANEL_H);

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
    Serial.printf("[HUB75] rafraichissement calcule : %d Hz (profondeur %d bits)\n",
                  matrix->calculated_refresh_rate, COLOR_DEPTH_BITS);

    // Expandeur I/O. begin(0xFFFF) met les 16 broches au niveau haut, ce qui les
    // laisse libres de descendre à la masse : c'est le mode « entrée » du
    // PCF8575, il n'y a pas de registre de direction.
    Wire.begin(I2C_SDA, I2C_SCL, I2C_FREQ);
    pcfOK = pcf.begin(0xFFFF) && pcf.isConnected();

    if (pcfOK) {
        // begin(0xFFFF) vient de mettre TOUTES les broches au niveau haut. Une
        // broche sans tirage réel retombe ensuite à zéro en ~300 ms, alors qu'une
        // broche munie d'un pull-up externe reste haute indéfiniment. Il faut
        // donc attendre cet effondrement avant de lire, sinon la détection
        // dépend du hasard du chronométrage et change à chaque démarrage.
        delay(DETECT_DELAY_MS);

        uint16_t v = pcf.read16();
        // Après ce délai, une broche encore haute est une broche réellement
        // tenue : c'est le critère de détection.
        uint16_t candidates = (1 << NBTN) - 1;
        activeMask = AUTO_DETECT ? (v & candidates) : (FIXED_MASK & candidates);

        Serial.printf("[PCF8575] detecte a 0x%02X, etat initial 0x%04X\n", PCF_ADDR, v);
        Serial.print("[PCF8575] broches retenues :");
        if (!activeMask) Serial.print(" AUCUNE");
        for (int i = 0; i < NBTN; i++) if ((activeMask >> i) & 1) Serial.printf(" %s", BTN_NAME[i]);
        Serial.println();
        Serial.print("[PCF8575] broches ignorees :");
        for (int i = 0; i < NBTN; i++) if (((activeMask >> i) & 1) == 0) Serial.printf(" %s", BTN_NAME[i]);
        Serial.println(" (non cablees - RESET apres branchement pour les activer)");

        // Aligner filtre et etats sur la premiere lecture, sinon le premier
        // passage dans pollInputs() voit un faux front.
        inWord = v | (uint16_t)~activeMask;
        for (int i = 0; i < 16; i++)   integ[i] = (inWord & (1 << i)) ? 0 : INTEG_MAX;
        for (int i = 0; i < NBTN; i++) { btnState[i] = ((inWord >> i) & 1) == 0; btnSince[i] = 0; }
    } else {
        Serial.printf("[PCF8575] INTROUVABLE a 0x%02X - verifier SDA=%d SCL=%d, "
                      "le 3V3 et les straps A0/A1/A2\n", PCF_ADDR, I2C_SDA, I2C_SCL);
    }

    // Potentiometre : 12 bits et attenuation maxi pour couvrir 0..3.3 V.
    if (POT_ENABLE) {
        analogReadResolution(12);
        analogSetPinAttenuation(POT_PIN, ADC_11db);
        potFilt   = analogRead(POT_PIN);       // depart sur la position reelle
        potLast   = (int)potFilt;
        speedMult = POT_SPEED_MIN + (POT_SPEED_MAX - POT_SPEED_MIN) * (potFilt / 4095.0f);
        Serial.printf("[POT] GPIO %d : %d -> vitesse x%.2f\n", POT_PIN, potLast, speedMult);
    }

    if (DIAGNOSTIC) runDiagnostic();

    // Bip unique au démarrage : confirme le câblage du buzzer sans rien toucher.
    // Retirer cette ligne pour un démarrage totalement muet.
    if (pcfOK) buzzPlay(BZ_P0, 1);

    randomSeed(esp_random());
    rainInit();
}

// ─── Loop ────────────────────────────────────────────────────────────────────
void loop() {
    pollInputs();
    pollPot();
    buzzUpdate();

    fbClear();
    renderMatrix();

    // Module absent : bandeau rouge clignotant en bas, la pluie continue.
    if (!pcfOK && (millis() / 400) % 2)
        fillRect(0, PANEL_H - 2, PANEL_W, 2, 200, 0, 0);

    if (HUD_ENABLE) renderHUD();

    fbPush();
    matrix->flipDMABuffer();
    delay(16);   // ~60 fps — l'expandeur est lu une fois par frame
}
