/*
 * ENIGME — 64x64 LED Matrix + PN532
 * Version : 5 — attente/reveil/reussite en GIF de feu (USE_FIRE), mecanique v3 inchangee
 * ----------------------------------------------------------------------------
 * Premier module testable de la serie d'enigmes icebreaker PEPITE (10 modules
 * a crescendo prevus). Grammaire d'entree unique, valable pour tous les
 * modules a venir : ON COMPTE LES PASSAGES DE BADGE.
 *
 *   - Hors jeu : la video (bibliotheque/influenceuseV1.h, cf. projet
 *     _Proto2026/ESP-matrix-video/convert_video.py) tourne en boucle jusqu'a
 *     ce qu'un badge soit presente.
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
// USE_FIRE 1 : attente = flamme fire9 (pleine page, en boucle) ; badge = fire14 puis la question ;
//              reussite = fire07. Les 3 animations viennent de _images/flame.gif (gen_fire.py).
// USE_FIRE 0 : video d'attraction d'origine (video_attract.h, ~1,2 Mo de flash).
#define USE_FIRE 1
#if USE_FIRE
#include "fire_gifs.h"      // fire9 / fire14 / fire7 : FIRE_FRAMES x 64x64 RGB565, FIRE_FRAME_MS
#else
#include "video_attract.h"  // fluid2 : VID_W/H/FPS/FRAMES, videoAttract[] (hors jeu)
#endif
#include "video_game.h"     // Techno Mix : videoGame[] (apres un badge, meme taille)
#include "font_enigme.h"    // police brush de tous les textes : FONT_S (petite), FONT_L (grande)

// ═══════════════════════════════════════════════════════════════════════════
//  PARAMETRES MODIFIABLES
// ═══════════════════════════════════════════════════════════════════════════
#define SEENGREAT_VERSION 2        // 1 ou 2 selon la serigraphie de l'adaptateur

#define TAP_DEBOUNCE_MS   350      // ecart mini entre deux passages comptes
#define ANSWER_ROLLING_MS 5000     // fenetre glissante : temps sans passage -> cloture
                                   // (allonge le temps de reaction pour les premiers tests
                                   //  manuels ; a raccourcir une fois la mecanique comprise)
#define ANSWER_MAX_MS     15000    // plafond absolu depuis le reveil (garde le rythme)
#define RESULT_MS         2600     // duree de l'ecran de resultat
#define MAX_TAPS          9        // au-dela, on arrete de compter (evite tout debordement)

uint8_t GLOBAL_BRIGHTNESS = 90;
#define FLIP_SETTLE_MS 24          // > 1 cycle d'affichage (~16-20 ms) apres chaque flip
uint32_t lastFlipAt = 0;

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

// Dessine une frame ; dim = assombrie (/4) pour que le texte du jeu reste lisible.
void drawVideoFrame(const uint16_t *frame, bool dim) {
    for (int y = 0; y < VID_H; y++)
        for (int x = 0; x < VID_W; x++) {
            uint16_t c = pgm_read_word(&frame[y * VID_W + x]);
            matrix->drawPixel(x, y, dim ? (c >> 2) & 0x39E7 : c);
        }
}

// Cadence 24 i/s exacte : on avance sur l'horloge ideale (+= et non = now),
// sinon le pas de la boucle arrondit chaque frame vers le haut.
void tickVideo(uint32_t now) {
    if (now - lastVideoFrameAt > 4 * VIDEO_FRAME_MS) lastVideoFrameAt = now;   // reprise apres un round
    while (now - lastVideoFrameAt >= VIDEO_FRAME_MS) {
        videoFrameIdx = (videoFrameIdx + 1) % VID_FRAMES;
        lastVideoFrameAt += VIDEO_FRAME_MS;
    }
}

// Fond du jeu (question / resultat) : Techno Mix assombrie.
void drawGameBg() {
    tickVideo(millis());
    drawVideoFrame(videoGame[videoFrameIdx], true);
}

// Eclairs du logo : tout le logo passe en blanc ~100 ms, deux fois par cycle,
// cycle aleatoire de 3 a 7 s (instants des deux eclairs tires au hasard).
#define FLASH_MS 100
uint32_t flashCycleAt = 0, flashCycleLen = 0;
uint32_t flashAt[2];
uint8_t logoMask[PANEL_W * PANEL_H];

#if USE_FIRE
uint32_t fireT0 = 0;    // debut de l'animation en cours (reveil / reussite)
static inline int fireIdx(uint32_t now) { return (now - fireT0) / FIRE_FRAME_MS; }
void drawFireFrame(const uint16_t *frame) {      // pleine page 64x64
    for (int i = 0; i < PANEL_W * PANEL_H; i++)
        matrix->drawPixel(i % PANEL_W, i / PANEL_W, pgm_read_word(&frame[i]));
}
void drawAttract(uint32_t now) { drawFireFrame(fire9[(now / FIRE_FRAME_MS) % FIRE_FRAMES]); }
#else
void drawAttract(uint32_t now) {
    tickVideo(now);
    drawVideoFrame(videoAttract[videoFrameIdx], false);   // repeint chaque tick (buffer double)

    if (now - flashCycleAt >= flashCycleLen) {
        flashCycleAt = now;
        flashCycleLen = 3000 + esp_random() % 4001;
        for (uint8_t i = 0; i < 2; i++) flashAt[i] = esp_random() % (flashCycleLen - FLASH_MS);
    }
    uint32_t t = now - flashCycleAt;
    bool on = false;
    for (uint8_t i = 0; i < 2; i++) on |= t >= flashAt[i] && t < flashAt[i] + FLASH_MS;

    // Logo RFID (point + 3 arcs) noir, centre : la video le fait apparaitre.
    uint16_t c = on ? 0xFFFF : 0;
    for (int y = 0; y < PANEL_H; y++)
        for (int x = 0; x < PANEL_W; x++)
            if (logoMask[y * PANEL_W + x]) matrix->drawPixel(x, y, c);
}
#endif

// Pre-calcule le logo : 1 = point, 2..4 = arcs (rayons 10/18/26, epaisseur 3,
// +-50 deg autour de l'axe horizontal). Centre (20,32) => logo centre sur 64 px.
void buildLogo() {
    const float cx = 20, cy = 32, R[3] = {10, 18, 26};
    for (int y = 0; y < PANEL_H; y++)
        for (int x = 0; x < PANEL_W; x++) {
            float dx = x - cx, dy = y - cy, r = sqrtf(dx * dx + dy * dy);
            uint8_t id = 0;
            if (r <= 3.5f) id = 1;
            else if (fabsf(atan2f(dy, dx)) <= 0.87f)
                for (uint8_t k = 0; k < 3; k++)
                    if (fabsf(r - R[k]) <= 1.5f) id = 2 + k;
            logoMask[y * PANEL_W + x] = id;
        }
}

// ═══════════════════════════════════════════════════════════════════════════
//  QUESTIONS — prototype (mix OUI/NON et NOMBRE, texte court <= 10 car./ligne)
// ═══════════════════════════════════════════════════════════════════════════
// YESNO : answer = 1 si la bonne reponse est OUI, 0 si NON.
// NUMBER : answer = le nombre attendu (1..MAX_TAPS).
const Question QUESTIONS[] = {
    // OUI/NON : nombre de passages IMPAIR = OUI, PAIR = NON. Chaque ligne <= 62 px (police Arial Bold).
    { "17 EST",   "PREMIER ?",  Q_YESNO,  1 },
    { "91 EST",   "PREMIER ?",  Q_YESNO,  0 },      // 7 x 13
    { "1 EST",    "PREMIER ?",  Q_YESNO,  0 },      // le piege classique
    { "ZERO EST", "PAIR ?",     Q_YESNO,  1 },
    { "7 X 8",    "= 54 ?",     Q_YESNO,  0 },      // 56
    { "27 EST",   "UN CUBE ?",  Q_YESNO,  1 },      // 3 puissance 3
    { "16 EST",   "UN CUBE ?",  Q_YESNO,  0 },
    { "LE CUIVRE","AIMANTE ?",  Q_YESNO,  0 },
    { "L'OR",     "ROUILLE ?",  Q_YESNO,  0 },
    // NOMBRE : le nombre de passages EST la reponse (1..9).
    { "PLANETES", "SOLAIRES",   Q_NUMBER, 8 },
    { "COTES DE", "HEXAGONE",   Q_NUMBER, 6 },
    { "CORDES",   "VIOLON",     Q_NUMBER, 4 },
    { "CASES DU", "MORPION",    Q_NUMBER, 9 },
    { "RACINE",   "DE 49",      Q_NUMBER, 7 },
    { "2 PUISS 3","",           Q_NUMBER, 8 },
    { "9 X 9",    "- 76",       Q_NUMBER, 5 },
    { "1 1 2 3 5","PUIS ?",     Q_NUMBER, 8 },      // Fibonacci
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

// Texte centre dans la police brush (font_enigme.h) : size 1 = petite (cap 8 px),
// size 2 = grande (cap 14 px). y = haut des majuscules. Alpha = traits adoucis.
// Caracteres : A-Z 0-9 + - = ? ' : . ! et espace (le reste est ignore).
void printCentered(const char *s, int16_t y, uint16_t color, uint8_t size = 1) {
    if (!s || !s[0]) return;
    const FFont &F = size >= 2 ? FONT_L : FONT_S;
    int w = -F.gap;
    for (const char *p = s; *p; p++) {
        const char *f = strchr(F.chars, toupper(*p));
        if (*p == ' ') w += F.space;
        else if (f) w += F.g[f - F.chars].w + F.gap;
    }
    int16_t x = (PANEL_W - w) / 2;
    uint8_t cr = (color >> 11) << 3, cg = ((color >> 5) & 63) << 2, cb = (color & 31) << 3;
    for (const char *p = s; *p; p++) {
        if (*p == ' ') { x += F.space; continue; }
        const char *f = strchr(F.chars, toupper(*p));
        if (!f) continue;
        const FGlyph &g = F.g[f - F.chars];
        for (int gy = 0; gy < g.h; gy++)
            for (int gx = 0; gx < g.w; gx++) {
                uint8_t a = pgm_read_byte(&g.a[gy * g.w + gx]);
                if (a > 40) matrix->drawPixel(x + gx, y + g.yoff + gy,
                                              matrix->color565(cr * a / 255, cg * a / 255, cb * a / 255));
            }
        x += g.w + F.gap;
    }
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
    drawGameBg();
    if (q.type == Q_NUMBER && !q.l2[0] && strlen(q.l1) <= 6) {
        printCentered(q.l1, 3, COL_COUNT, 2);   // operation courte en grand ; sinon 2 lignes en petit
    } else {
        printCentered(q.l1, 3, COL_TXT);
        printCentered(q.l2, 14, COL_TXT);
    }

    if (q.type == Q_YESNO) {
        printCentered("1X = OUI", 27, COL_HINT);
        printCentered("2X = NON", 37, COL_HINT);
    } else {
        printCentered("COMBIEN", 26, COL_HINT);       // police Arial Bold : "COMBIEN DE" depassait 64 px
        printCentered("DE FOIS ?", 36, COL_HINT);
    }

    bool pulse = (now - lastTapAt) < 150;
    char buf[3];
    snprintf(buf, sizeof(buf), "%u", taps);
    printCentered(buf, 46, pulse ? COL_COUNT_HIT : COL_COUNT, 2);

    drawTimeBar(remainingMs, totalMs);
}

void drawResult(bool ok, const Question &q, uint8_t taps) {
#if USE_FIRE
    if (ok && taps && fireIdx(millis()) < FIRE_FRAMES) {      // reussite : fire07 pleine page
        drawFireFrame(fire7[fireIdx(millis())]);
        return;
    }
#endif
    drawGameBg();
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
enum State { ST_ATTRACT, ST_WAKE, ST_PLAY, ST_RESULT };   // ST_WAKE : fire14 apres le 1er badge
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
    const Question &q = QUESTIONS[qIdx];
    roundOk = checkAnswer(q, taps);
    resultUntil = millis() + RESULT_MS;
    state = ST_RESULT;
#if USE_FIRE
    fireT0 = millis();     // fire07 si reussite
#endif
    Serial.printf("[RESULT] taps=%u attendu=%s -> %s\n", taps,
                  q.type == Q_YESNO ? (q.answer ? "OUI" : "NON") : String(q.answer).c_str(),
                  taps == 0 ? "TROP LENT" : (roundOk ? "BRAVO" : "RATE"));
}

// Un badge est detecte (n'importe quel UID) : on ne distingue pas les porteurs,
// seul le nombre de passages compte (grammaire commune a tous les modules).
void onBadgeSeen() {
    uint32_t now = millis();
    if (state == ST_ATTRACT) {
#if USE_FIRE
        state = ST_WAKE; fireT0 = millis();
        Serial.println("[REVEIL] badge #1 (ne compte pas) -> fire14 puis question");
        return;
#endif
        startQuestion();
        const Question &q = QUESTIONS[qIdx];
        Serial.printf("[REVEIL] badge #1 (ne compte pas) -> question : %s %s\n", q.l1, q.l2);
        return;
    }
    if (state == ST_PLAY) {
        if (now - lastTapAt < TAP_DEBOUNCE_MS) {
            Serial.println("[IGNORE] badge relu trop vite (< 350 ms), meme passage");
            return;
        }
        lastTapAt = now;
        if (taps < MAX_TAPS) taps++;
        Serial.printf("[TAP] passage compte -> taps=%u\n", taps);
    }
}

// ═══════════════════════════════════════════════════════════════════════════
//  LECTURE PN532
// ═══════════════════════════════════════════════════════════════════════════
uint8_t  lastUid[7]; uint8_t lastLen = 0; uint32_t lastSeenAt = 0;
volatile bool badgeEvent = false;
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
    badgeEvent = true;
}

// La lecture PN532 bloque jusqu'a 60 ms : dans loop() elle cassait la cadence
// video (~13 i/s). Elle tourne donc dans sa propre tache ; loop() ne fait que
// consommer le drapeau. Apres setup(), seule cette tache touche au bus I2C.
void nfcTask(void *) {
    for (;;) { pollNFC(); vTaskDelay(1); }
}

// ═══════════════════════════════════════════════════════════════════════════
//  SETUP / LOOP
// ═══════════════════════════════════════════════════════════════════════════
void setup() {
    Serial.begin(115200);
    while (!Serial && millis() < 2000) {}

    setupMatrix();
    // "ENIGME" en taille 2 ferait 72 px (6 car. x 12) > 64 px de large -> deborde.
    printCentered("ENIGME", 24, COL_HINT, 1);
    printCentered("v5", 36, COL_DIM);
    matrix->flipDMABuffer();   // sans ca, l'ecran de demarrage ne s'affiche pas (double buffer)
    lastFlipAt = millis();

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
    buildLogo();
    lastVideoFrameAt = millis();
    state = ST_ATTRACT;
    xTaskCreatePinnedToCore(nfcTask, "nfc", 4096, nullptr, 1, nullptr, 0);
}

void loop() {
    if (badgeEvent) { badgeEvent = false; onBadgeSeen(); }
    // Sur S3 flipDMABuffer() ne bloque pas : le changement n'a lieu qu'a la fin du
    // cycle d'affichage en cours. Repeindre avant = dessiner dans le buffer encore
    // affiche (zones a moitie ecrites, reste de l'ecran precedent) = scintillement.
    if (millis() - lastFlipAt < FLIP_SETTLE_MS) { delay(1); return; }
    // now est repris APRES onBadgeSeen() : un badge peut faire demarrer une
    // question a l'instant (roundStartAt = millis() tout frais) ; avec un
    // "now" capture plus tot, now - roundStartAt serait negatif et, en
    // uint32_t, deborderait vers une valeur enorme -> fenetre jugee expiree
    // instantanement (c'etait le bug du "TROP LENT" immediat).
    uint32_t now = millis();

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

    } else if (state == ST_WAKE) {
#if USE_FIRE
        int fi = fireIdx(now);
        if (fi >= FIRE_FRAMES) {                              // fin du feu : la question s'affiche
            startQuestion();
            drawPlay(QUESTIONS[qIdx], 0, 0, now, ANSWER_ROLLING_MS, ANSWER_ROLLING_MS);
        } else drawFireFrame(fire14[fi]);
#endif
    } else if (state == ST_RESULT) {
        drawResult(roundOk, QUESTIONS[qIdx], taps);
        if (now > resultUntil) {
            state = ST_ATTRACT;   // la video reprend ou elle en etait (pas de reset)
        }
    }

    matrix->flipDMABuffer();
    lastFlipAt = millis();
}
