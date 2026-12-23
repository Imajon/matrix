/*
 * CIRCUIT — 64x64 LED Matrix
 * Un circuit en forme de stade (deux lignes droites + deux virages en
 * demi-cercle) est dessiné en blanc faiblement allumé. Deux voitures (une
 * LED de couleur chacune, avec une courte traînée) tournent dessus, chacune
 * pilotée par un bouton "accélérateur" câblé directement sur l'ESP32.
 *
 * Le jeu : accélérer à fond en ligne droite, mais lever le pied avant les
 * virages. Si la vitesse dépasse MAX_TURN_SPEED alors qu'on est dans un
 * virage, la voiture part en tête-à-queue (sortie de route) : elle
 * s'immobilise et ignore l'accélérateur pendant CRASH_DURATION_MS.
 *
 * Câblage :
 *   - Matrice HUB75 64x64 : voir ESP32-HUB75-MatrixPanel-I2S-DMA
 *   - BTN_P1 : une patte sur GND, l'autre sur GPIO18 (INPUT_PULLUP)
 *   - BTN_P2 : une patte sur GND, l'autre sur GPIO33 (INPUT_PULLUP)
 *     (GPIO32 est déjà utilisé par cfg.gpio.e, requis pour un panneau 64x64)
 *
 * Librairies requises (Arduino Library Manager) :
 *   - ESP32-HUB75-MatrixPanel-I2S-DMA
 */

#include <Arduino.h>
#include <ESP32-HUB75-MatrixPanel-I2S-DMA.h>
#include <math.h>

// ─── Configuration panneau ───────────────────────────────────────────────────
#define PANEL_W     64
#define PANEL_H     64
#define PANEL_CHAIN 1

// ─── Boutons accélérateur (actifs LOW, pullup interne) ───────────────────────
#define BTN_P1 18
#define BTN_P2 33

MatrixPanel_I2S_DMA *matrix = nullptr;

// ─── Géométrie du circuit (forme de stade : 2 lignes droites + 2 virages) ────
const float CX_LEFT  = 22.0f;  // centre du virage gauche
const float CX_RIGHT = 42.0f;  // centre du virage droit
const float CY       = 32.0f;
const float TRACK_R  = 18.0f;  // rayon des virages -> ajustez pour des virages plus/moins serrés

#define MAX_TRACK_POINTS 400
float trackX[MAX_TRACK_POINTS];
float trackY[MAX_TRACK_POINTS];
bool  trackIsTurn[MAX_TRACK_POINTS];
int   trackLen = 0;

void addTrackPoint(float x, float y, bool isTurn) {
    if (trackLen >= MAX_TRACK_POINTS) return;
    trackX[trackLen] = x;
    trackY[trackLen] = y;
    trackIsTurn[trackLen] = isTurn;
    trackLen++;
}

// Construit le tracé point par point (~1px d'écart) dans le sens horaire.
void buildTrack() {
    trackLen = 0;
    float dTheta = 1.0f / TRACK_R; // pas angulaire donnant environ 1px d'arc

    // Ligne droite du haut (gauche -> droite)
    for (float x = CX_LEFT; x < CX_RIGHT; x += 1.0f)
        addTrackPoint(x, CY - TRACK_R, false);

    // Virage droit (haut -> bas, par la droite)
    for (float th = -HALF_PI; th < HALF_PI; th += dTheta)
        addTrackPoint(CX_RIGHT + TRACK_R * cosf(th), CY + TRACK_R * sinf(th), true);

    // Ligne droite du bas (droite -> gauche)
    for (float x = CX_RIGHT; x > CX_LEFT; x -= 1.0f)
        addTrackPoint(x, CY + TRACK_R, false);

    // Virage gauche (bas -> haut, par la gauche) -> referme la boucle
    for (float th = HALF_PI; th < 1.5f * PI; th += dTheta)
        addTrackPoint(CX_LEFT + TRACK_R * cosf(th), CY + TRACK_R * sinf(th), true);
}

// ─── Réglages de jeu (modifiables) ────────────────────────────────────────────
#define ACCEL              0.05f  // gain de vitesse / frame quand on accélère
#define FRICTION           0.025f // perte de vitesse / frame quand on relâche
#define MAX_SPEED          0.9f   // vitesse max en ligne droite (px / frame)
#define MAX_TURN_SPEED     0.4f   // vitesse max tolérée dans un virage
#define CRASH_SPEED        0.15f  // vitesse forcée juste après une sortie de route
#define CRASH_DURATION_MS  900UL  // durée pendant laquelle l'accélérateur est ignoré
#define CRASH_BLINK_MS     120UL  // période du clignotement blanc pendant le crash
#define TRAIL_LEN          6      // longueur de la traînée (en points de tracé)

struct Car {
    float         position;    // index fractionnaire sur le tracé (0..trackLen)
    float         speed;       // px / frame
    uint8_t       r, g, b;     // couleur de la voiture
    uint8_t       buttonPin;
    unsigned long crashUntil;  // millis() ; tant que non atteint, plus de contrôle
};

Car cars[2];

uint16_t C_TRACK;

// ─── Mise à jour d'une voiture ────────────────────────────────────────────────
void updateCar(Car &car) {
    bool inCrash      = millis() < car.crashUntil;
    bool accelerating = !inCrash && (digitalRead(car.buttonPin) == LOW);

    if (accelerating) car.speed += ACCEL;
    else              car.speed -= FRICTION;
    car.speed = constrain(car.speed, 0.0f, MAX_SPEED);

    car.position += car.speed;
    while (car.position >= trackLen) car.position -= trackLen;

    int idx = (int)car.position;
    if (!inCrash && trackIsTurn[idx] && car.speed > MAX_TURN_SPEED) {
        // Trop vite dans le virage -> tête-à-queue : vitesse coupée, plus de
        // contrôle pendant CRASH_DURATION_MS.
        car.crashUntil = millis() + CRASH_DURATION_MS;
        car.speed = CRASH_SPEED;
    }
}

// ─── Rendu ────────────────────────────────────────────────────────────────────
void drawTrack() {
    for (int i = 0; i < trackLen; i++) {
        matrix->drawPixel((int)roundf(trackX[i]), (int)roundf(trackY[i]), C_TRACK);
    }
}

void drawCar(Car &car) {
    bool inCrash = millis() < car.crashUntil;
    bool blink   = inCrash && ((millis() / CRASH_BLINK_MS) % 2 == 0);

    for (int o = 0; o < TRAIL_LEN; o++) {
        int idx = ((int)car.position - o + trackLen) % trackLen;
        float fade = 1.0f - (float)o / TRAIL_LEN;

        uint16_t color;
        if (o == 0 && blink) {
            color = matrix->color565(255, 255, 255); // flash blanc = sortie de route
        } else {
            color = matrix->color565((uint8_t)(car.r * fade), (uint8_t)(car.g * fade), (uint8_t)(car.b * fade));
        }
        matrix->drawPixel((int)roundf(trackX[idx]), (int)roundf(trackY[idx]), color);
    }
}

// ─── Setup ────────────────────────────────────────────────────────────────────
void setup() {
    Serial.begin(115200);

    pinMode(BTN_P1, INPUT_PULLUP);
    pinMode(BTN_P2, INPUT_PULLUP);

    buildTrack();

    HUB75_I2S_CFG cfg(PANEL_W, PANEL_H, PANEL_CHAIN);
    // Ajustez les pins selon votre câblage si nécessaire :
    // cfg.gpio.r1 = 25; cfg.gpio.g1 = 26; ...
    cfg.gpio.e = 32;                        // requis pour un panneau 64x64 (scan 1/32)
    cfg.i2sspeed = HUB75_I2S_CFG::HZ_10M;   // taux de rafraîchissement plus élevé (baissez si ghosting/instabilité)
    cfg.double_buff = true;                 // évite le scintillement : on dessine sur un buffer caché

    matrix = new MatrixPanel_I2S_DMA(cfg);
    matrix->begin();
    matrix->setBrightness8(80);
    matrix->clearScreen();

    C_TRACK = matrix->color565(35, 35, 35); // blanc faiblement allumé

    cars[0].position   = 0.0f;
    cars[0].speed      = 0.0f;
    cars[0].r = 255; cars[0].g = 60; cars[0].b = 40; // rouge
    cars[0].buttonPin  = BTN_P1;
    cars[0].crashUntil = 0;

    cars[1].position   = trackLen / 2.0f; // démarre à l'opposé du circuit
    cars[1].speed      = 0.0f;
    cars[1].r = 40; cars[1].g = 200; cars[1].b = 255; // cyan
    cars[1].buttonPin  = BTN_P2;
    cars[1].crashUntil = 0;
}

// ─── Loop ─────────────────────────────────────────────────────────────────────
void loop() {
    updateCar(cars[0]);
    updateCar(cars[1]);

    matrix->clearScreen();
    drawTrack();
    drawCar(cars[0]);
    drawCar(cars[1]);
    matrix->flipDMABuffer();   // bascule le buffer caché vers l'écran (requis avec double_buff)

    delay(20); // ~50 fps
}
