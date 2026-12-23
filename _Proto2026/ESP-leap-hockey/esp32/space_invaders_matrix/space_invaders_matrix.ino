/*
 * SPACE INVADERS — matrice LED, module ESP32 (jeu autonome)
 * Librairies : ESP32-HUB75-MatrixPanel-I2S-DMA + esp_now (WiFi ESP32 natif)
 *
 * Contrairement au hockey (PC fait la physique, ESP32 fait juste le rendu),
 * ici TOUT le jeu tourne sur ce module : formation d'aliens, tirs, collisions,
 * score, vies, vagues. Le second ESP32 ("manette", voir
 * esp32/space_invaders_controller/) ne fait que lire 5 boutons et les envoyer
 * en ESP-NOW — pas de WiFi routeur, pas de PC.
 *
 * Reprend le meme cablage/config panneau que hockey_matrix.ino (64x64,
 * gpio.e=32, I2S 10MHz, double buffer) — voir ce fichier pour le schema.
 */

#include <Arduino.h>
#include <WiFi.h>
#include <esp_now.h>
#include <esp_wifi.h>
#include <ESP32-HUB75-MatrixPanel-I2S-DMA.h>

// ─── Panneau ──────────────────────────────────────────────────────────────────
#define PANEL_W 64
#define PANEL_H 64
#define PANEL_CHAIN 1

MatrixPanel_I2S_DMA *matrix = nullptr;
uint16_t C_BLACK, C_WHITE, C_RED, C_GREEN, C_YELLOW, C_CYAN;

// ─── Protocole ESP-NOW (doit rester identique au .ino de la manette) ────────
#pragma pack(push, 1)
struct ControlPacket {
    uint32_t seq;
    uint8_t forward, back, up, down, fire;
};
#pragma pack(pop)

volatile ControlPacket ctrl = {0};
volatile unsigned long lastRecvMs = 0;

// Signature Arduino-ESP32 core 2.x (esp_now_recv_cb_t = mac_addr, data, len).
// Sur un core 3.x, le 1er parametre devient "const esp_now_recv_info_t *info".
void onDataRecv(const uint8_t *mac_addr, const uint8_t *data, int len) {
    if (len != sizeof(ControlPacket)) return;
    memcpy((void*)&ctrl, data, sizeof(ControlPacket));
    lastRecvMs = millis();
}

// ─── Joueur ───────────────────────────────────────────────────────────────────
#define PLAYER_W 5
#define PLAYER_H 3
#define PLAYER_Y_MIN 40
#define PLAYER_Y_MAX 59
float playerX = (PANEL_W - PLAYER_W) / 2.0f;
float playerY = PLAYER_Y_MAX;
const float PLAYER_SPEED = 1.1f;

// ─── Tir joueur (un seul a la fois, comme le Space Invaders original) ───────
bool playerBulletActive = false;
float playerBulletX, playerBulletY;
const float PLAYER_BULLET_SPEED = 2.2f;
unsigned long lastFireMs = 0;
const unsigned long FIRE_COOLDOWN_MS = 350;

// ─── Aliens ───────────────────────────────────────────────────────────────────
#define ALIEN_ROWS 4
#define ALIEN_COLS 8
#define ALIEN_SIZE 3
#define ALIEN_SPACING_X 7
#define ALIEN_SPACING_Y 6
#define ALIEN_START_X 4
#define ALIEN_START_Y 6

bool alienAlive[ALIEN_ROWS][ALIEN_COLS];
float alienFormationX = 0;      // decalage horizontal cumule de la formation
int alienFormationDropY = 0;    // descente cumulee
int alienDir = 1;                // +1 droite, -1 gauche
int alienTotal = ALIEN_ROWS * ALIEN_COLS;
int alienAliveCount = alienTotal;
unsigned long lastAlienStepMs = 0;

// ─── Tirs aliens ──────────────────────────────────────────────────────────────
#define MAX_ALIEN_BULLETS 4
struct AlienBullet { bool active; float x, y; };
AlienBullet alienBullets[MAX_ALIEN_BULLETS];
const float ALIEN_BULLET_SPEED = 1.3f;
unsigned long lastAlienFireMs = 0;

// ─── Etat de jeu ──────────────────────────────────────────────────────────────
enum GameState { STATE_PLAY, STATE_WAVE_CLEAR, STATE_GAME_OVER };
GameState state = STATE_PLAY;
unsigned long stateChangedAtMs = 0;
uint16_t score = 0;
uint8_t lives = 3;
uint8_t wave = 1;
unsigned long hitFlashUntilMs = 0;   // flash bref quand le joueur est touche

// ─── Police 3x5 pour les chiffres (score) ────────────────────────────────────
const uint8_t DIGIT_FONT[10][5] = {
    {0b111,0b101,0b101,0b101,0b111}, {0b010,0b010,0b010,0b010,0b010},
    {0b111,0b001,0b111,0b100,0b111}, {0b111,0b001,0b111,0b001,0b111},
    {0b101,0b101,0b111,0b001,0b001}, {0b111,0b100,0b111,0b001,0b111},
    {0b111,0b100,0b111,0b101,0b111}, {0b111,0b001,0b001,0b001,0b001},
    {0b111,0b101,0b111,0b101,0b111}, {0b111,0b101,0b111,0b001,0b111},
};

void drawDigit(int x, int y, int digit, uint16_t color) {
    for (int row = 0; row < 5; row++)
        for (int col = 0; col < 3; col++)
            if ((DIGIT_FONT[digit][row] >> (2 - col)) & 0x1)
                matrix->drawPixel(x + col, y + row, color);
}

void drawNumber(int x, int y, int value, uint16_t color) {
    char buf[6];
    snprintf(buf, sizeof(buf), "%d", value);
    for (int i = 0; buf[i]; i++) drawDigit(x + i * 4, y, buf[i] - '0', color);
}

// ─── Formation d'aliens ───────────────────────────────────────────────────────
void resetAliens() {
    for (int r = 0; r < ALIEN_ROWS; r++)
        for (int c = 0; c < ALIEN_COLS; c++)
            alienAlive[r][c] = true;
    alienFormationX = 0;
    alienFormationDropY = 0;
    alienDir = 1;
    alienAliveCount = alienTotal;
    for (int i = 0; i < MAX_ALIEN_BULLETS; i++) alienBullets[i].active = false;
    playerBulletActive = false;
}

void startNewGame() {
    score = 0;
    lives = 3;
    wave = 1;
    resetAliens();
    playerX = (PANEL_W - PLAYER_W) / 2.0f;
    state = STATE_PLAY;
}

float alienX(int col) { return ALIEN_START_X + col * ALIEN_SPACING_X + alienFormationX; }
float alienY(int row) { return ALIEN_START_Y + row * ALIEN_SPACING_Y + alienFormationDropY; }

void stepAlienFormation() {
    // bord de formation le plus a gauche/droite parmi les aliens vivants
    float minX = 9999, maxX = -9999;
    for (int r = 0; r < ALIEN_ROWS; r++)
        for (int c = 0; c < ALIEN_COLS; c++)
            if (alienAlive[r][c]) {
                float x = alienX(c);
                minX = min(minX, x);
                maxX = max(maxX, x);
            }
    if (minX > maxX) return; // plus aucun alien (vague nettoyee, gere ailleurs)

    bool hitEdge = (alienDir > 0 && maxX + ALIEN_SIZE >= PANEL_W - 1) ||
                   (alienDir < 0 && minX <= 1);
    if (hitEdge) {
        alienDir = -alienDir;
        alienFormationDropY += 3;
    } else {
        alienFormationX += alienDir;
    }
}

void maybeAlienFire(unsigned long nowMs) {
    if (nowMs - lastAlienFireMs < 250) return;
    // tir aleatoire: probabilite augmente avec la vague, decroit avec peu d'aliens restants
    if (random(100) > (5 + wave * 2)) return;

    int slot = -1;
    for (int i = 0; i < MAX_ALIEN_BULLETS; i++) if (!alienBullets[i].active) { slot = i; break; }
    if (slot < 0) return;

    // choisit une colonne au hasard qui a au moins un alien vivant, puis le plus bas de la colonne
    int tries = 0;
    int col = -1;
    while (tries++ < 12) {
        int c = random(ALIEN_COLS);
        for (int r = ALIEN_ROWS - 1; r >= 0; r--) {
            if (alienAlive[r][c]) { col = c; break; }
        }
        if (col >= 0) break;
    }
    if (col < 0) return;
    int bottomRow = -1;
    for (int r = ALIEN_ROWS - 1; r >= 0; r--) if (alienAlive[r][col]) { bottomRow = r; break; }
    if (bottomRow < 0) return;

    alienBullets[slot].active = true;
    alienBullets[slot].x = alienX(col) + ALIEN_SIZE / 2.0f;
    alienBullets[slot].y = alienY(bottomRow) + ALIEN_SIZE;
    lastAlienFireMs = nowMs;
}

// ─── Entrees manette (avec perte de liaison = aucune entree) ────────────────
void applyControls() {
    if (millis() - lastRecvMs > 800) return;   // manette injoignable -> immobile

    ControlPacket c;
    memcpy(&c, (const void*)&ctrl, sizeof(c));   // copie locale (evite lecture partielle)

    if (c.forward) playerX += PLAYER_SPEED;
    if (c.back)    playerX -= PLAYER_SPEED;
    if (c.up)      playerY -= PLAYER_SPEED;
    if (c.down)    playerY += PLAYER_SPEED;
    playerX = constrain(playerX, 0.0f, (float)(PANEL_W - PLAYER_W));
    playerY = constrain(playerY, (float)PLAYER_Y_MIN, (float)PLAYER_Y_MAX);

    if (c.fire && !playerBulletActive && millis() - lastFireMs > FIRE_COOLDOWN_MS) {
        playerBulletActive = true;
        playerBulletX = playerX + PLAYER_W / 2.0f;
        playerBulletY = playerY - 1;
        lastFireMs = millis();
    }
}

// ─── Collisions ───────────────────────────────────────────────────────────────
bool overlap(float ax, float ay, float aw, float ah, float bx, float by, float bw, float bh) {
    return ax < bx + bw && ax + aw > bx && ay < by + bh && ay + ah > by;
}

void updateBullets() {
    // tir joueur
    if (playerBulletActive) {
        playerBulletY -= PLAYER_BULLET_SPEED;
        if (playerBulletY < 0) {
            playerBulletActive = false;
        } else {
            for (int r = 0; r < ALIEN_ROWS && playerBulletActive; r++) {
                for (int c = 0; c < ALIEN_COLS && playerBulletActive; c++) {
                    if (!alienAlive[r][c]) continue;
                    if (overlap(playerBulletX, playerBulletY, 1, 1,
                                alienX(c), alienY(r), ALIEN_SIZE, ALIEN_SIZE)) {
                        alienAlive[r][c] = false;
                        alienAliveCount--;
                        score += 10 * (ALIEN_ROWS - r);   // rangees du haut valent plus
                        playerBulletActive = false;
                    }
                }
            }
        }
    }

    // tirs aliens
    for (int i = 0; i < MAX_ALIEN_BULLETS; i++) {
        if (!alienBullets[i].active) continue;
        alienBullets[i].y += ALIEN_BULLET_SPEED;
        if (alienBullets[i].y > PANEL_H) {
            alienBullets[i].active = false;
            continue;
        }
        if (overlap(alienBullets[i].x, alienBullets[i].y, 1, 1,
                    playerX, playerY, PLAYER_W, PLAYER_H)) {
            alienBullets[i].active = false;
            lives--;
            hitFlashUntilMs = millis() + 300;
            if (lives == 0) {
                state = STATE_GAME_OVER;
                stateChangedAtMs = millis();
            }
        }
    }
}

// ─── Rendu ────────────────────────────────────────────────────────────────────
void drawPlayer() {
    uint16_t color = (millis() < hitFlashUntilMs) ? C_RED : C_GREEN;
    matrix->fillRect((int)playerX, (int)playerY, PLAYER_W, PLAYER_H, color);
    matrix->drawPixel((int)playerX + PLAYER_W / 2, (int)playerY - 1, color); // "canon" central
}

void drawAliens() {
    uint16_t rowColors[ALIEN_ROWS] = { C_RED, C_YELLOW, C_CYAN, C_WHITE };
    for (int r = 0; r < ALIEN_ROWS; r++)
        for (int c = 0; c < ALIEN_COLS; c++)
            if (alienAlive[r][c])
                matrix->fillRect((int)alienX(c), (int)alienY(r), ALIEN_SIZE, ALIEN_SIZE, rowColors[r]);
}

void drawHud() {
    drawNumber(1, 0, score, C_WHITE);
    for (int i = 0; i < lives; i++)
        matrix->fillRect(PANEL_W - 3 - i * 4, 0, 2, 2, C_GREEN);
}

// ─── Setup ────────────────────────────────────────────────────────────────────
void setup() {
    Serial.begin(115200);
    randomSeed(esp_random());

    HUB75_I2S_CFG cfg(PANEL_W, PANEL_H, PANEL_CHAIN);
    cfg.gpio.e = 32;                          // requis pour un panneau 64x64 (scan 1/32)
    cfg.i2sspeed = HUB75_I2S_CFG::HZ_8M;      // vitesse la plus basse disponible dans cette lib (HZ_10M vaut la meme frequence ici)
    cfg.double_buff = true;                    // pas de dechirement pendant le dessin
    cfg.latch_blanking = 1;                    // TEST diagnostic teinte bleue : la lib previent que
                                                 // "> 1 cause des artefacts sur panneaux ICS" — on
                                                 // etait a 4 (le max), ce qui pourrait etre la cause
    matrix = new MatrixPanel_I2S_DMA(cfg);
    matrix->begin();
    matrix->setBrightness8(90);
    matrix->clearScreen();

    C_BLACK  = matrix->color565(0, 0, 0);
    C_WHITE  = matrix->color565(255, 255, 255);
    C_RED    = matrix->color565(255, 40, 40);
    C_GREEN  = matrix->color565(60, 255, 90);
    C_YELLOW = matrix->color565(255, 220, 40);
    C_CYAN   = matrix->color565(80, 220, 255);

    // ESP-NOW : pas de routeur, juste le WiFi natif de l'ESP32
    WiFi.mode(WIFI_STA);
    WiFi.disconnect();
    WiFi.setSleep(false);
    esp_wifi_set_ps(WIFI_PS_NONE);   // desactive l'economie d'energie radio au niveau IDF :
                                       // WiFi.setSleep(false) seul ne suffit pas toujours a
                                       // eviter les coupures periodiques qui derangent le DMA
    if (esp_now_init() != ESP_OK) {
        Serial.println("Erreur init ESP-NOW");
    }
    esp_now_register_recv_cb(onDataRecv);

    Serial.print("MAC de ce module (matrice): ");
    Serial.println(WiFi.macAddress());
    Serial.println("En attente de la manette (ESP-NOW broadcast)...");

    startNewGame();
}

// ─── Loop ─────────────────────────────────────────────────────────────────────
void loop() {
    unsigned long nowMs = millis();
    bool linkOk = (lastRecvMs != 0 && nowMs - lastRecvMs <= 800);

    if (state == STATE_PLAY) {
        applyControls();

        // vitesse de la formation augmente avec la vague et diminue avec le nombre d'aliens restants
        unsigned long interval = max(60, 260 - wave * 25 - (alienTotal - alienAliveCount) * 3);
        if (nowMs - lastAlienStepMs > interval) {
            stepAlienFormation();
            lastAlienStepMs = nowMs;
        }
        maybeAlienFire(nowMs);
        updateBullets();

        // aliens ont atteint la zone du joueur -> partie perdue
        for (int r = 0; r < ALIEN_ROWS && state == STATE_PLAY; r++)
            for (int c = 0; c < ALIEN_COLS && state == STATE_PLAY; c++)
                if (alienAlive[r][c] && alienY(r) + ALIEN_SIZE >= PLAYER_Y_MIN - 2) {
                    state = STATE_GAME_OVER;
                    stateChangedAtMs = nowMs;
                }

        if (alienAliveCount == 0) {
            state = STATE_WAVE_CLEAR;
            stateChangedAtMs = nowMs;
        }
    } else if (state == STATE_WAVE_CLEAR) {
        if (nowMs - stateChangedAtMs > 1200) {
            wave++;
            resetAliens();
            state = STATE_PLAY;
        }
    } else if (state == STATE_GAME_OVER) {
        if (nowMs - stateChangedAtMs > 3000) {
            startNewGame();
        }
    }

    // ─── Rendu ───
    matrix->clearScreen();

    if (state == STATE_GAME_OVER) {
        bool blink = ((nowMs / 200) % 2) == 0;
        if (blink) matrix->drawRect(0, 0, PANEL_W, PANEL_H, C_RED);
        drawNumber(PANEL_W / 2 - 6, PANEL_H / 2 - 3, score, C_WHITE);
    } else {
        drawAliens();
        drawPlayer();
        if (playerBulletActive) matrix->drawPixel((int)playerBulletX, (int)playerBulletY, C_WHITE);
        for (int i = 0; i < MAX_ALIEN_BULLETS; i++)
            if (alienBullets[i].active)
                matrix->drawPixel((int)alienBullets[i].x, (int)alienBullets[i].y, C_YELLOW);
        drawHud();

        if (state == STATE_WAVE_CLEAR) {
            bool blink = ((nowMs / 150) % 2) == 0;
            if (blink) drawNumber(PANEL_W / 2 - 6, PANEL_H / 2, wave, C_CYAN);
        }
    }

    // liaison perdue avec la manette -> ecran tamise (comme le hockey avec le PC)
    matrix->setBrightness8(linkOk ? 90 : 20);

    matrix->flipDMABuffer();
    delay(16);   // ~60 fps
}
