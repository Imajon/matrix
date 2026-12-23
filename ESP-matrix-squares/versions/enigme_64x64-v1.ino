/*
 * ENIGME — 64x64 LED Matrix + PN532
 * Version : 1 — prototype de test de la mecanique "passages de badge"
 * ----------------------------------------------------------------------------
 * Premier module testable de la serie d'enigmes icebreaker PEPITE (10 modules
 * a crescendo prevus). Grammaire d'entree unique, valable pour tous les
 * modules a venir : ON COMPTE LES PASSAGES DE BADGE.
 *
 *   - Hors jeu : visuel d'attraction (repris de squares_64x64 : CARRES et
 *     HORIZONTAL uniquement).
 *   - Un premier badge REVEILLE la borne et affiche une question (ne compte
 *     pas comme reponse).
 *   - La fenetre de reponse s'ouvre aussitot (rythme rapide, cf. barre de
 *     temps en bas d'ecran) : chaque nouveau passage de badge incremente un
 *     compteur affiche en direct.
 *       OUI/NON -> nombre de passages IMPAIR = OUI, PAIR = NON (1=OUI, 2=NON)
 *       NOMBRE  -> le nombre de passages EST la reponse
 *   - Sans nouveau passage pendant ANSWER_ROLLING_MS (ou au-dela du plafond
 *     ANSWER_MAX_MS depuis le reveil), la fenetre se ferme et la reponse est
 *     evaluee -> ecran de resultat -> retour au visuel d'attraction.
 *
 * Materiel (identique a ESP-nfc-pn532/pn532_matrix_pcf8575) :
 *   ESP32-S3-DevKitC-1 + Seengreat RGB Matrix Adapter Board (rev 2) + 64x64
 *   Bus I2C : SDA = GPIO 11, SCL = GPIO 13 — PN532 (adresse 0x24)
 * Librairies : Adafruit PN532, ESP32-HUB75-MatrixPanel-I2S-DMA
 */

#include <Arduino.h>
#include <Wire.h>
#include <Adafruit_PN532.h>
#include <ESP32-HUB75-MatrixPanel-I2S-DMA.h>
#include <math.h>

// ═══════════════════════════════════════════════════════════════════════════
//  PARAMETRES MODIFIABLES
// ═══════════════════════════════════════════════════════════════════════════
#define SEENGREAT_VERSION 2        // 1 ou 2 selon la serigraphie de l'adaptateur

#define ATTRACT_EFFECT_MS 8000     // duree d'un effet hors jeu avant permutation
#define TAP_DEBOUNCE_MS   350      // ecart mini entre deux passages comptes
#define ANSWER_ROLLING_MS 2800     // fenetre glissante : temps sans passage -> cloture
#define ANSWER_MAX_MS     9000     // plafond absolu depuis le reveil (garde le rythme)
#define RESULT_MS         2600     // duree de l'ecran de resultat
#define MAX_TAPS          9        // au-dela, on arrete de compter (evite tout debordement)

uint8_t GLOBAL_BRIGHTNESS = 90;

// ─── Configuration panneau ───────────────────────────────────────────────────
#define PANEL_W     64
#define PANEL_H     64
#define PANEL_CHAIN 1
MatrixPanel_I2S_DMA *matrix = nullptr;

// ─── Bus I2C / PN532 ─────────────────────────────────────────────────────────
#define PIN_SDA 11
#define PIN_SCL 13
Adafruit_PN532 nfc(-1, -1, &Wire);

const float CX = (PANEL_W - 1) / 2.0f;
const float CY = (PANEL_H - 1) / 2.0f;

// ═══════════════════════════════════════════════════════════════════════════
//  VISUEL D'ATTRACTION — repris de squares_64x64 (CARRES + HORIZONTAL)
// ═══════════════════════════════════════════════════════════════════════════
enum Effect { EFF_SQUARES, EFF_LINEAR_H, EFF_COUNT };
int currentEffect = EFF_SQUARES;
unsigned long effectSince = 0;

#define NUM_PARTICLES 10
#define TRAIL_SAMPLES 12
#define TRAIL_STEP    0.55f
#define HEAD_LEVEL    255

struct Particle {
    float side, pos;       // effet CARRES
    float x, y, ux, uy;    // effet HORIZONTAL
    float speed;
    int   dir;
    uint8_t hue;
};
Particle P[NUM_PARTICLES];

// Question/QType places ici (avant toute fonction) : l'IDE Arduino insere les
// prototypes auto-generes juste avant la premiere fonction du fichier, donc
// tout type utilise dans une signature doit deja etre connu a cet endroit.
enum QType { Q_YESNO, Q_NUMBER };
struct Question { const char *l1; const char *l2; QType type; int8_t answer; };

float frand(float lo, float hi) { return lo + (hi - lo) * (random(0, 10000) / 10000.0f); }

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

void plot(float x, float y, uint8_t hue, float f) {
    int px = (int)lroundf(x), py = (int)lroundf(y);
    if (px < 0 || px >= PANEL_W || py < 0 || py >= PANEL_H) return;
    float ff = f * f;
    uint8_t r, g, b;
    hsv2rgb(hue, 255, (uint8_t)(HEAD_LEVEL * ff), r, g, b);
    matrix->drawPixelRGB888(px, py, r, g, b);
}

float wrap(float v, float size) {
    v = fmodf(v, size);
    if (v < 0) v += size;
    return v;
}

void perimeterPoint(float side, float d, float &x, float &y) {
    float h = side / 2.0f;
    float left = CX - h, right = CX + h, top = CY - h, bottom = CY + h;
    float perim = 4.0f * side;
    d = fmodf(d, perim);
    if (d < 0) d += perim;
    if (d < side)          { x = left + d;               y = top; }
    else if (d < 2 * side) { x = right;                  y = top + (d - side); }
    else if (d < 3 * side) { x = right - (d - 2 * side); y = bottom; }
    else                   { x = left;                   y = bottom - (d - 3 * side); }
}

void initEffect(int eff) {
    for (int i = 0; i < NUM_PARTICLES; i++) {
        Particle &p = P[i];
        float t = (float)i / (NUM_PARTICLES - 1);
        p.speed = 1.0f * (1.0f + 0.6f * (t - 0.5f) * 2.0f);
        p.dir   = (i % 2 == 0) ? +1 : -1;
        p.hue   = (uint8_t)(i * 255 / NUM_PARTICLES);
        if (eff == EFF_SQUARES) {
            float minS = 4.0f, maxS = (float)PANEL_W;
            p.side = minS + (maxS - minS) * i / (NUM_PARTICLES - 1);
            p.pos  = 4.0f * p.side * ((float)i / NUM_PARTICLES);
        } else {
            p.ux = 1.0f * p.dir; p.uy = 0;
            p.x = frand(0, PANEL_W); p.y = frand(0, PANEL_H);
        }
    }
}

void renderEffect(int eff) {
    float x, y;
    for (int i = 0; i < NUM_PARTICLES; i++) {
        Particle &p = P[i];
        if (eff == EFF_SQUARES) {
            p.pos += p.speed * p.dir;
            for (int k = TRAIL_SAMPLES; k >= 0; k--) {
                perimeterPoint(p.side, p.pos - p.dir * (k * TRAIL_STEP), x, y);
                plot(x, y, p.hue, 1.0f - (float)k / (TRAIL_SAMPLES + 1));
            }
        } else {
            p.x = wrap(p.x + p.ux * p.speed, PANEL_W);
            p.y = wrap(p.y + p.uy * p.speed, PANEL_H);
            for (int k = TRAIL_SAMPLES; k >= 0; k--) {
                float tx = wrap(p.x - p.ux * (k * TRAIL_STEP), PANEL_W);
                float ty = wrap(p.y - p.uy * (k * TRAIL_STEP), PANEL_H);
                plot(tx, ty, p.hue, 1.0f - (float)k / (TRAIL_SAMPLES + 1));
            }
        }
    }
}

void drawAttract(uint32_t now) {
    if (now - effectSince >= ATTRACT_EFFECT_MS) {
        currentEffect = (currentEffect + 1) % EFF_COUNT;
        initEffect(currentEffect);
        effectSince = now;
    }
    matrix->clearScreen();
    renderEffect(currentEffect);

    // Invite discrete a badger, en fondu, pour ne pas polluer le visuel.
    float phase = (sinf(now / 600.0f) + 1.0f) / 2.0f;   // 0..1
    if (phase > 0.55f) {
        uint8_t br = (uint8_t)(200 * (phase - 0.55f) / 0.45f);
        char s[] = "BADGE ?";
        int16_t w = strlen(s) * 6;
        matrix->setTextColor(matrix->color565(br, br, br));
        matrix->setCursor((PANEL_W - w) / 2, PANEL_H - 10);
        matrix->print(s);
    }
}

// ═══════════════════════════════════════════════════════════════════════════
//  QUESTIONS — prototype (mix OUI/NON et NOMBRE, texte court <= 10 car./ligne)
// ═══════════════════════════════════════════════════════════════════════════
// YESNO : answer = 1 si la bonne reponse est OUI, 0 si NON.
// NUMBER : answer = le nombre attendu (1..MAX_TAPS).
const Question QUESTIONS[] = {
    { "LE FEU",   "BRULE ?",  Q_YESNO,  1 },
    { "2 + 2",    "= 5 ?",    Q_YESNO,  0 },
    { "L'EAU",    "GELE ?",   Q_YESNO,  1 },
    { "UN CHAT",  "ABOIE ?",  Q_YESNO,  0 },
    { "1 + 2",    "",         Q_NUMBER, 3 },
    { "5 - 2",    "",         Q_NUMBER, 3 },
    { "2 x 3",    "",         Q_NUMBER, 6 },
    { "4 - 3",    "",         Q_NUMBER, 1 },
};
#define QUESTION_COUNT (sizeof(QUESTIONS) / sizeof(QUESTIONS[0]))

int8_t pickQuestion(int8_t avoid) {
    if (QUESTION_COUNT <= 1) return 0;
    int8_t idx;
    do { idx = random(0, QUESTION_COUNT); } while (idx == avoid);
    return idx;
}

bool checkAnswer(const Question &q, uint8_t taps) {
    if (taps == 0) return false;
    if (q.type == Q_YESNO) return ((taps % 2 == 1) ? 1 : 0) == q.answer;
    return taps == (uint8_t)q.answer;
}

// ═══════════════════════════════════════════════════════════════════════════
//  AFFICHAGE — question / reponse / resultat
// ═══════════════════════════════════════════════════════════════════════════
uint16_t COL_TXT, COL_DIM, COL_HINT, COL_COUNT, COL_COUNT_HIT, COL_OK, COL_ERR, COL_BAR;

void printCentered(const char *s, int16_t y, uint16_t color, uint8_t size = 1) {
    if (!s || !s[0]) return;
    int16_t w = strlen(s) * 6 * size;
    matrix->setTextSize(size);
    matrix->setTextColor(color);
    matrix->setCursor((PANEL_W - w) / 2, y);
    matrix->print(s);
    matrix->setTextSize(1);
}

void drawTimeBar(uint32_t remainingMs, uint32_t totalMs) {
    float frac = constrain((float)remainingMs / (float)totalMs, 0.0f, 1.0f);
    int16_t w = (int16_t)(PANEL_W * frac);
    uint16_t col = (frac > 0.5f) ? COL_OK : (frac > 0.2f ? COL_HINT : COL_ERR);
    matrix->drawFastHLine(0, PANEL_H - 1, PANEL_W, matrix->color565(20, 20, 20));
    if (w > 0) matrix->drawFastHLine(0, PANEL_H - 1, w, col);
}

void drawPlay(const Question &q, uint8_t taps, uint32_t lastTapAt, uint32_t now,
              uint32_t remainingMs, uint32_t totalMs) {
    matrix->clearScreen();
    printCentered(q.l1, 2, COL_TXT);
    printCentered(q.l2, 11, COL_TXT);

    if (q.type == Q_YESNO) {
        printCentered("1x = OUI", 24, COL_HINT);
        printCentered("2x = NON", 33, COL_HINT);
    } else {
        printCentered("= COMBIEN", 24, COL_HINT);
        printCentered("DE PASSAGES", 33, COL_HINT);
    }

    bool pulse = (now - lastTapAt) < 150;
    char buf[3];
    snprintf(buf, sizeof(buf), "%u", taps);
    printCentered(buf, 46, pulse ? COL_COUNT_HIT : COL_COUNT, 2);

    drawTimeBar(remainingMs, totalMs);
}

void drawResult(bool ok, const Question &q, uint8_t taps) {
    matrix->clearScreen();
    if (taps == 0) {
        printCentered("TROP LENT", 20, COL_ERR);
    } else if (ok) {
        for (int r = 0; r < 3; r++) matrix->drawCircle(PANEL_W / 2, 22, 8 + r * 3, COL_OK);
        printCentered("BRAVO", 4, COL_OK, 2);
    } else {
        printCentered("RATE", 12, COL_ERR, 2);
    }
    char rep[16];
    if (q.type == Q_YESNO) snprintf(rep, sizeof(rep), "REP: %s", q.answer ? "OUI" : "NON");
    else                   snprintf(rep, sizeof(rep), "REP: %d", q.answer);
    printCentered(rep, 44, COL_DIM);
    char yours[16]; snprintf(yours, sizeof(yours), "TOI: %u", taps);
    printCentered(yours, 54, COL_DIM);
}

// ═══════════════════════════════════════════════════════════════════════════
//  MATRICE — init (Seengreat rev 1/2)
// ═══════════════════════════════════════════════════════════════════════════
void setupMatrix() {
    HUB75_I2S_CFG cfg(PANEL_W, PANEL_H, PANEL_CHAIN);
#if SEENGREAT_VERSION == 1
    cfg.gpio.r1 = 37; cfg.gpio.g1 = 6;  cfg.gpio.b1 = 36;
    cfg.gpio.r2 = 35; cfg.gpio.g2 = 5;  cfg.gpio.b2 = 0;
    cfg.gpio.a  = 45; cfg.gpio.b  = 1;  cfg.gpio.c  = 48;
    cfg.gpio.d  = 2;  cfg.gpio.e  = 4;
    cfg.gpio.clk = 47; cfg.gpio.lat = 38; cfg.gpio.oe = 21;
#else
    cfg.gpio.r1 = 18; cfg.gpio.g1 = 8;  cfg.gpio.b1 = 17;
    cfg.gpio.r2 = 16; cfg.gpio.g2 = 1;  cfg.gpio.b2 = 15;
    cfg.gpio.a  = 7;  cfg.gpio.b  = 48; cfg.gpio.c  = 6;
    cfg.gpio.d  = 47; cfg.gpio.e  = 2;
    cfg.gpio.clk = 5; cfg.gpio.lat = 21; cfg.gpio.oe = 4;
#endif
    cfg.i2sspeed    = HUB75_I2S_CFG::HZ_8M;
    cfg.double_buff = true;

    matrix = new MatrixPanel_I2S_DMA(cfg);
    matrix->begin();
    matrix->setBrightness8(GLOBAL_BRIGHTNESS);
    matrix->clearScreen();
    matrix->setTextWrap(false);

    COL_TXT       = matrix->color565(230, 230, 230);
    COL_DIM       = matrix->color565(120, 120, 120);
    COL_HINT      = matrix->color565(0, 180, 255);
    COL_COUNT     = matrix->color565(255, 200, 0);
    COL_COUNT_HIT = matrix->color565(255, 255, 255);
    COL_OK        = matrix->color565(0, 255, 60);
    COL_ERR       = matrix->color565(255, 40, 0);
    COL_BAR       = matrix->color565(0, 180, 255);
}

// ═══════════════════════════════════════════════════════════════════════════
//  ETAT DU JEU
// ═══════════════════════════════════════════════════════════════════════════
enum State { ST_ATTRACT, ST_PLAY, ST_RESULT };
State state = ST_ATTRACT;

int8_t   qIdx = -1;
uint8_t  taps = 0;
uint32_t roundStartAt = 0;
uint32_t lastTapAt = 0;
uint32_t resultUntil = 0;

void startQuestion() {
    qIdx = pickQuestion(qIdx);
    taps = 0;
    roundStartAt = millis();
    lastTapAt = 0;
    state = ST_PLAY;
}

void endRound() {
    const Question &q = QUESTIONS[qIdx];
    bool ok = checkAnswer(q, taps);
    drawResult(ok, q, taps);
    resultUntil = millis() + RESULT_MS;
    state = ST_RESULT;
}

// Un badge est detecte (n'importe quel UID) : on ne distingue pas les porteurs,
// seul le nombre de passages compte (grammaire commune a tous les modules).
void onBadgeSeen() {
    uint32_t now = millis();
    if (state == ST_ATTRACT) {
        startQuestion();
        return;
    }
    if (state == ST_PLAY) {
        if (now - lastTapAt < TAP_DEBOUNCE_MS) return;   // meme passage, ignore
        lastTapAt = now;
        if (taps < MAX_TAPS) taps++;
    }
}

// ═══════════════════════════════════════════════════════════════════════════
//  LECTURE PN532
// ═══════════════════════════════════════════════════════════════════════════
uint8_t  lastUid[7]; uint8_t lastLen = 0; uint32_t lastSeenAt = 0;
bool sameUid(const uint8_t *a, uint8_t la, const uint8_t *b, uint8_t lb) {
    return la == lb && memcmp(a, b, la) == 0;
}

void pollNFC() {
    uint8_t uid[7] = {0}, len = 0;
    if (!nfc.readPassiveTargetID(PN532_MIFARE_ISO14443A, uid, &len, 60)) return;
    uint32_t now = millis();
    // Anti-rebond lecteur : un badge maintenu ne doit pas spammer des passages ;
    // un VRAI nouveau passage suppose de retirer le badge (le PN532 arrete de le
    // voir) puis de le representer. On ignore juste les lectures trop rapprochees
    // du meme UID (< TAP_DEBOUNCE_MS) ; retirer/reposer plus vite ne s'observe
    // pas physiquement en dessous de ce seuil.
    if (sameUid(lastUid, lastLen, uid, len) && now - lastSeenAt < TAP_DEBOUNCE_MS) {
        lastSeenAt = now; return;
    }
    memcpy(lastUid, uid, len); lastLen = len; lastSeenAt = now;
    onBadgeSeen();
}

// ═══════════════════════════════════════════════════════════════════════════
//  SETUP / LOOP
// ═══════════════════════════════════════════════════════════════════════════
void setup() {
    Serial.begin(115200);
    while (!Serial && millis() < 2000) {}

    setupMatrix();
    printCentered("ENIGME", 20, COL_HINT, 2);
    printCentered("v1", 44, COL_DIM);

    randomSeed(esp_random());
    Wire.begin(PIN_SDA, PIN_SCL, 100000);
    nfc.begin();
    if (!nfc.getFirmwareVersion()) {
        Serial.println("[NFC] PN532 introuvable - verifier cablage I2C");
        printCentered("PN532 KO", 56, COL_ERR);
    } else {
        nfc.SAMConfig();
        Serial.println("[NFC] PN532 OK");
    }

    delay(900);
    currentEffect = EFF_SQUARES;
    initEffect(currentEffect);
    effectSince = millis();
    state = ST_ATTRACT;
}

void loop() {
    uint32_t now = millis();
    pollNFC();

    if (state == ST_ATTRACT) {
        drawAttract(now);

    } else if (state == ST_PLAY) {
        uint32_t sinceLast  = now - (lastTapAt ? lastTapAt : roundStartAt);
        uint32_t sinceStart = now - roundStartAt;
        bool rollingOver = sinceLast  >= ANSWER_ROLLING_MS;
        bool capOver     = sinceStart >= ANSWER_MAX_MS;
        if (rollingOver || capOver) {
            endRound();
        } else {
            uint32_t remaining = ANSWER_ROLLING_MS - sinceLast;
            uint32_t capRemaining = ANSWER_MAX_MS - sinceStart;
            if (capRemaining < remaining) remaining = capRemaining;
            drawPlay(QUESTIONS[qIdx], taps, lastTapAt, now, remaining, ANSWER_ROLLING_MS);
        }

    } else if (state == ST_RESULT) {
        if (now > resultUntil) {
            state = ST_ATTRACT;
            currentEffect = EFF_SQUARES;
            initEffect(currentEffect);
            effectSince = now;
        }
    }

    matrix->flipDMABuffer();
    delay(16);   // ~60 fps
}
