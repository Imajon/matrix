/*
 * BREAKOUT — 64x64 LED Matrix
 * Boutons : BTN_LEFT (déplacer gauche), BTN_RIGHT (déplacer droite), BTN_START (start/pause)
 * Librairie : ESP32-HUB75-MatrixPanel-I2S-DMA
 *
 * Câblage boutons : une patte sur GND, l'autre sur la pin GPIO (INPUT_PULLUP)
 */

#include <Arduino.h>
#include <ESP32-HUB75-MatrixPanel-I2S-DMA.h>

// ─── Configuration panneau ───────────────────────────────────────────────────
#define PANEL_W   64
#define PANEL_H   64
#define PANEL_CHAIN 1

// ─── Pins boutons (actif LOW, pullup interne) ────────────────────────────────
#define BTN_LEFT  34
#define BTN_RIGHT 35
#define BTN_START 32

// ─── Briques ─────────────────────────────────────────────────────────────────
#define BRICK_COLS     8
#define BRICK_ROWS     5
#define BRICK_W        7
#define BRICK_H        3
#define BRICK_GAP      1
#define BRICK_START_X  1
#define BRICK_START_Y  4

// ─── Raquette ────────────────────────────────────────────────────────────────
#define PADDLE_W    12
#define PADDLE_H    2
#define PADDLE_Y    59
#define PADDLE_SPD  2

// ─── Balle ───────────────────────────────────────────────────────────────────
#define BALL_START_X  32
#define BALL_START_Y  48
#define BALL_SPEED    1.5f

MatrixPanel_I2S_DMA *matrix = nullptr;

// Couleurs (initialisées après matrix->begin())
uint16_t C_BLACK, C_WHITE, C_RED, C_GREEN, C_BLUE,
         C_YELLOW, C_CYAN, C_MAGENTA, C_ORANGE, C_GREY;

uint16_t BRICK_COLORS[BRICK_ROWS];

// ─── État du jeu ─────────────────────────────────────────────────────────────
enum State { MENU, PLAYING, PAUSED, GAME_OVER, WIN };
State state = MENU;

bool   bricks[BRICK_ROWS][BRICK_COLS];
int    bricksLeft;

float  ballX, ballY, ballDX, ballDY;
int    paddleX;
int    score;
int    lives;

// ─── Debounce bouton START ────────────────────────────────────────────────────
unsigned long lastStart = 0;
#define DEBOUNCE_MS 200

bool startPressed() {
    if (digitalRead(BTN_START) == LOW && millis() - lastStart > DEBOUNCE_MS) {
        lastStart = millis();
        return true;
    }
    return false;
}

// ─── Dessin des briques ───────────────────────────────────────────────────────
void drawBrick(int r, int c, bool alive) {
    int x = BRICK_START_X + c * (BRICK_W + BRICK_GAP);
    int y = BRICK_START_Y + r * (BRICK_H + BRICK_GAP);
    matrix->fillRect(x, y, BRICK_W, BRICK_H, alive ? BRICK_COLORS[r] : C_BLACK);
}

void drawAllBricks() {
    for (int r = 0; r < BRICK_ROWS; r++)
        for (int c = 0; c < BRICK_COLS; c++)
            drawBrick(r, c, bricks[r][c]);
}

// ─── Raquette ─────────────────────────────────────────────────────────────────
void drawPaddle(uint16_t color) {
    matrix->fillRect(paddleX, PADDLE_Y, PADDLE_W, PADDLE_H, color);
}

// ─── Balle ────────────────────────────────────────────────────────────────────
void drawBall(uint16_t color) {
    int bx = (int)ballX, by = (int)ballY;
    if (bx >= 0 && bx < PANEL_W && by >= 0 && by < PANEL_H)
        matrix->drawPixel(bx, by, color);
}

// ─── Vies (petits cœurs/carrés en bas à droite) ──────────────────────────────
void drawLives() {
    for (int i = 0; i < 3; i++) {
        uint16_t c = (i < lives) ? C_RED : C_BLACK;
        matrix->fillRect(PANEL_W - 1 - i * 4, PANEL_H - 2, 2, 2, c);
    }
}

// ─── Score (barres colorées en bas à gauche) ──────────────────────────────────
void drawScore() {
    // Score affiché comme une jauge de briques cassées (0..40)
    int filled = (score * 18) / (BRICK_ROWS * BRICK_COLS);
    matrix->fillRect(0, PANEL_H - 2, filled, 2, C_GREEN);
    matrix->fillRect(filled, PANEL_H - 2, 18 - filled, 2, C_BLACK);
    drawLives();
}

// ─── Initialisation d'une partie ─────────────────────────────────────────────
void initGame() {
    for (int r = 0; r < BRICK_ROWS; r++)
        for (int c = 0; c < BRICK_COLS; c++)
            bricks[r][c] = true;
    bricksLeft = BRICK_ROWS * BRICK_COLS;

    ballX  = BALL_START_X;
    ballY  = BALL_START_Y;
    ballDX = BALL_SPEED;
    ballDY = -BALL_SPEED;

    paddleX = (PANEL_W - PADDLE_W) / 2;
    score   = 0;
    lives   = 3;
}

// ─── Collision balle / briques ────────────────────────────────────────────────
void checkBrickCollision() {
    int bx = (int)ballX;
    int by = (int)ballY;

    for (int r = 0; r < BRICK_ROWS; r++) {
        for (int c = 0; c < BRICK_COLS; c++) {
            if (!bricks[r][c]) continue;

            int rx = BRICK_START_X + c * (BRICK_W + BRICK_GAP);
            int ry = BRICK_START_Y + r * (BRICK_H + BRICK_GAP);

            if (bx >= rx && bx < rx + BRICK_W && by >= ry && by < ry + BRICK_H) {
                bricks[r][c] = false;
                bricksLeft--;
                score++;
                drawBrick(r, c, false);

                // Rebond : détecter si collision verticale ou horizontale
                float prevX = ballX - ballDX;
                float prevY = ballY - ballDY;
                bool wasInX = (prevX >= rx && prevX < rx + BRICK_W);
                bool wasInY = (prevY >= ry && prevY < ry + BRICK_H);

                if (!wasInY && wasInX) ballDY = -ballDY;
                else if (!wasInX && wasInY) ballDX = -ballDX;
                else ballDY = -ballDY;

                return; // une brique à la fois
            }
        }
    }
}

// ─── Écrans ───────────────────────────────────────────────────────────────────
void showMenu() {
    matrix->clearScreen();
    matrix->setTextSize(1);

    matrix->setTextColor(C_CYAN);
    matrix->setCursor(8, 4);
    matrix->print("BREAKOUT");

    matrix->setTextColor(C_WHITE);
    matrix->setCursor(2, 18);
    matrix->print("<  Gauche");
    matrix->setCursor(2, 27);
    matrix->print(">  Droite");
    matrix->setCursor(2, 36);
    matrix->print("S  Start");

    // Animation indicateur START
    matrix->setTextColor(C_YELLOW);
    matrix->setCursor(6, 50);
    matrix->print("[ START ]");
}

void showGameOver() {
    matrix->clearScreen();
    matrix->setTextColor(C_RED);
    matrix->setCursor(2, 8);
    matrix->print("GAME OVER");

    matrix->setTextColor(C_WHITE);
    matrix->setCursor(2, 24);
    matrix->print("Score:");
    matrix->print(score);

    matrix->setTextColor(C_GREY);
    matrix->setCursor(2, 40);
    matrix->print("START=Retry");
}

void showWin() {
    matrix->clearScreen();
    matrix->setTextColor(C_YELLOW);
    matrix->setCursor(8, 8);
    matrix->print("YOU WIN!");

    matrix->setTextColor(C_GREEN);
    matrix->setCursor(2, 24);
    matrix->print("Score:");
    matrix->print(score);

    matrix->setTextColor(C_WHITE);
    matrix->setCursor(2, 40);
    matrix->print("START=Play");
}

void showPause() {
    // On dessine juste un bandeau semi-transparent (un rectangle)
    matrix->drawRect(14, 27, 36, 11, C_WHITE);
    matrix->fillRect(15, 28, 34, 9, C_BLACK);
    matrix->setTextColor(C_YELLOW);
    matrix->setCursor(17, 30);
    matrix->print("PAUSE");
}

// ─── Setup ────────────────────────────────────────────────────────────────────
void setup() {
    Serial.begin(115200);

    pinMode(BTN_LEFT,  INPUT_PULLUP);
    pinMode(BTN_RIGHT, INPUT_PULLUP);
    pinMode(BTN_START, INPUT_PULLUP);

    HUB75_I2S_CFG cfg(PANEL_W, PANEL_H, PANEL_CHAIN);
    // Ajustez les pins selon votre câblage si nécessaire :
    // cfg.gpio.r1 = 25; cfg.gpio.g1 = 26; ...
    cfg.gpio.e = 1;                         // requis pour un panneau 64x64 (scan 1/32) — évite 26-32 (flash/PSRAM QSPI sur ce module S3)
    cfg.i2sspeed = HUB75_I2S_CFG::HZ_8M;    // plus stable face aux micro-coupures DMA
    // Pas de double_buff ici : ce sketch dessine en incrémental (efface un pixel,
    // redessine ailleurs) et non en full-redraw par frame — le double buffering
    // casserait cette logique (buffers non synchronisés -> ghosting).

    matrix = new MatrixPanel_I2S_DMA(cfg);
    matrix->begin();
    matrix->setBrightness8(80);
    matrix->clearScreen();
    matrix->setTextWrap(false);

    // Initialiser les couleurs après begin()
    C_BLACK   = matrix->color565(0,   0,   0);
    C_WHITE   = matrix->color565(255, 255, 255);
    C_RED     = matrix->color565(255, 0,   0);
    C_GREEN   = matrix->color565(0,   255, 0);
    C_BLUE    = matrix->color565(0,   0,   255);
    C_YELLOW  = matrix->color565(255, 255, 0);
    C_CYAN    = matrix->color565(0,   255, 255);
    C_MAGENTA = matrix->color565(255, 0,   255);
    C_ORANGE  = matrix->color565(255, 128, 0);
    C_GREY    = matrix->color565(128, 128, 128);

    BRICK_COLORS[0] = C_RED;
    BRICK_COLORS[1] = C_ORANGE;
    BRICK_COLORS[2] = C_YELLOW;
    BRICK_COLORS[3] = C_GREEN;
    BRICK_COLORS[4] = C_CYAN;

    showMenu();
}

// ─── Loop ─────────────────────────────────────────────────────────────────────
void loop() {
    bool btnL = (digitalRead(BTN_LEFT)  == LOW);
    bool btnR = (digitalRead(BTN_RIGHT) == LOW);
    bool btnS = startPressed();

    switch (state) {

        // ── MENU ──────────────────────────────────────────────────────────────
        case MENU:
            if (btnS) {
                initGame();
                matrix->clearScreen();
                drawAllBricks();
                drawPaddle(C_WHITE);
                drawBall(C_WHITE);
                drawScore();
                state = PLAYING;
            }
            break;

        // ── PLAYING ───────────────────────────────────────────────────────────
        case PLAYING: {
            if (btnS) {
                state = PAUSED;
                showPause();
                break;
            }

            // Déplacer la raquette
            if (btnL || btnR) {
                drawPaddle(C_BLACK);
                if (btnL) paddleX = max(0, paddleX - PADDLE_SPD);
                if (btnR) paddleX = min(PANEL_W - PADDLE_W, paddleX + PADDLE_SPD);
                drawPaddle(C_WHITE);
            }

            // Effacer et déplacer la balle
            drawBall(C_BLACK);
            ballX += ballDX;
            ballY += ballDY;

            // Rebonds murs gauche/droite
            if (ballX < 0) {
                ballX  = 0;
                ballDX = fabsf(ballDX);
            }
            if (ballX >= PANEL_W) {
                ballX  = PANEL_W - 1;
                ballDX = -fabsf(ballDX);
            }

            // Rebond mur haut
            if (ballY < 0) {
                ballY  = 0;
                ballDY = fabsf(ballDY);
            }

            // Rebond raquette
            if (ballY >= PADDLE_Y - 1 && ballY <= PADDLE_Y + PADDLE_H &&
                ballX >= paddleX && ballX < paddleX + PADDLE_W) {
                ballY = PADDLE_Y - 1;
                ballDY = -fabsf(ballDY);
                // Angle selon la position dans la raquette (-1..+1)
                float t = (ballX - paddleX) / (float)(PADDLE_W - 1) * 2.0f - 1.0f;
                ballDX = t * BALL_SPEED * 1.5f;
                // Garantir une vitesse minimale en X
                if (fabsf(ballDX) < 0.4f)
                    ballDX = (ballDX >= 0 ? 0.4f : -0.4f);
            }

            // Collision briques
            checkBrickCollision();

            // Balle perdue
            if (ballY >= PANEL_H) {
                lives--;
                drawScore();
                if (lives <= 0) {
                    state = GAME_OVER;
                    showGameOver();
                    break;
                }
                // Réinitialiser la balle
                ballX  = paddleX + PADDLE_W / 2.0f;
                ballY  = PADDLE_Y - 4;
                ballDX = BALL_SPEED;
                ballDY = -BALL_SPEED;
            }

            // Victoire
            if (bricksLeft <= 0) {
                state = WIN;
                showWin();
                break;
            }

            drawBall(C_WHITE);
            drawScore();
            delay(14); // ~70 fps
            break;
        }

        // ── PAUSED ────────────────────────────────────────────────────────────
        case PAUSED:
            if (btnS) {
                // Réafficher le terrain
                matrix->clearScreen();
                drawAllBricks();
                drawPaddle(C_WHITE);
                drawBall(C_WHITE);
                drawScore();
                state = PLAYING;
            }
            break;

        // ── GAME OVER / WIN ───────────────────────────────────────────────────
        case GAME_OVER:
        case WIN:
            if (btnS) {
                state = MENU;
                showMenu();
            }
            break;
    }
}
