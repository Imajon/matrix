/*
 * ENIGME — 64x64 LED Matrix + PN532
 * Version : 2 — attraction video (au lieu des effets particules)
 * ----------------------------------------------------------------------------
 * Premier module testable de la serie d'enigmes icebreaker PEPITE (10 modules
 * a crescendo prevus). Grammaire d'entree unique, valable pour tous les
 * modules a venir : ON COMPTE LES PASSAGES DE BADGE.
 *
 *   - Hors jeu : la video (bibliotheque/video_journal5.h, cf. projet
 *     _Proto2026/ESP-matrix-video/convert_video.py) tourne en boucle.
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
#include "video_frames.h"   // VID_W, VID_H, VID_FPS, VID_FRAMES, videoData[]

// ═══════════════════════════════════════════════════════════════════════════
//  PARAMETRES MODIFIABLES
// ═══════════════════════════════════════════════════════════════════════════
#define SEENGREAT_VERSION 2        // 1 ou 2 selon la serigraphie de l'adaptateur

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

// Question/QType places ici (avant toute fonction) : l'IDE Arduino insere les
// prototypes auto-generes juste avant la premiere fonction du fichier, donc
// tout type utilise dans une signature doit deja etre connu a cet endroit.
enum QType { Q_YESNO, Q_NUMBER };
struct Question { const char *l1; const char *l2; QType type; int8_t answer; };

// ═══════════════════════════════════════════════════════════════════════════
//  VISUEL D'ATTRACTION — video en boucle (video_frames.h, 64x64 @ VID_FPS)
// ═══════════════════════════════════════════════════════════════════════════
const uint32_t VIDEO_FRAME_MS = 1000UL / VID_FPS;
uint16_t videoFrameIdx = 0;
uint32_t lastVideoFrameAt = 0;

void drawVideoFrame(uint16_t idx) {
    const uint16_t *frame = videoData[idx];
    for (int y = 0; y < VID_H; y++)
        for (int x = 0; x < VID_W; x++)
            matrix->drawPixel(x, y, pgm_read_word(&frame[y * VID_W + x]));
}

void drawAttract(uint32_t now) {
    if (now - lastVideoFrameAt >= VIDEO_FRAME_MS) {
        videoFrameIdx = (videoFrameIdx + 1) % VID_FRAMES;
        lastVideoFrameAt = now;
    }
    drawVideoFrame(videoFrameIdx);   // repeint chaque tick (buffer double : sinon dechirure)

    // Invite discrete a badger, en fondu, par-dessus la video.
    float phase = (sinf(now / 600.0f) + 1.0f) / 2.0f;   // 0..1
    if (phase > 0.55f) {
        uint8_t br = (uint8_t)(255 * (phase - 0.55f) / 0.45f);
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
bool     roundOk = false;

void startQuestion() {
    qIdx = pickQuestion(qIdx);
    taps = 0;
    roundStartAt = millis();
    lastTapAt = 0;
    state = ST_PLAY;
}

void endRound() {
    // Ne dessine pas ici : avec le double buffer, un ecran dessine une seule
    // fois puis jamais redessine finit par alterner avec l'ancien buffer (la
    // derniere frame video) a chaque flip -> clignotement. ST_RESULT redessine
    // donc lui aussi a chaque tick, comme les autres etats.
    roundOk = checkAnswer(QUESTIONS[qIdx], taps);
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
    printCentered("v2", 44, COL_DIM);
    matrix->flipDMABuffer();   // sans ca, l'ecran de demarrage ne s'affiche pas (double buffer)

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
    lastVideoFrameAt = millis();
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
        drawResult(roundOk, QUESTIONS[qIdx], taps);
        if (now > resultUntil) {
            state = ST_ATTRACT;   // la video reprend ou elle en etait (pas de reset)
        }
    }

    matrix->flipDMABuffer();
    delay(16);   // ~60 fps
}
