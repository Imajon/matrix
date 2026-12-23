/*
 * LEAP HOCKEY — rendu matrice LED, module ESP32
 * Librairie : ESP32-HUB75-MatrixPanel-I2S-DMA
 *
 * Le PC fait toute la physique (palet, mains, score, rebonds) et diffuse
 * l'état du jeu en UDP. Ce firmware ne fait QUE du rendu : il reçoit le
 * terrain virtuel global (canvas_w x canvas_h) et n'affiche que la tranche
 * [MATRIX_OFFSET_X, MATRIX_OFFSET_X + PANEL_W[ de ce terrain.
 *
 * Modularité multi-matrices : pour ajouter un module, change juste
 * MATRIX_OFFSET_X (0, 64, 128, ...) sur chaque ESP32 — aucune autre
 * modification de code n'est nécessaire, tous reçoivent le même paquet.
 */

#include <Arduino.h>
#include <WiFi.h>
#include <WiFiUdp.h>
#include <esp_wifi.h>
#include <ESP32-HUB75-MatrixPanel-I2S-DMA.h>

// ─── Réseau ───────────────────────────────────────────────────────────────────
const char* WIFI_SSID = "TON_WIFI";
const char* WIFI_PASS = "TON_MOT_DE_PASSE";
const uint16_t UDP_PORT = 5005;
WiFiUDP udp;

// ─── Panneau & position dans le terrain virtuel ──────────────────────────────
#define PANEL_W   64
#define PANEL_H   64
#define PANEL_CHAIN 1
#define MATRIX_OFFSET_X 0   // ce module affiche [OFFSET_X, OFFSET_X+PANEL_W[

MatrixPanel_I2S_DMA *matrix = nullptr;

uint16_t C_BLACK, C_WHITE;

// ─── Protocole réseau (doit rester identique à pc/network.py STRUCT_FMT) ─────
#pragma pack(push, 1)
struct GamePacket {
    uint32_t seq;
    uint16_t canvasW, canvasH;
    float puckX, puckY;
    float hand1X, hand1Y; uint8_t hand1Present;
    float hand2X, hand2Y; uint8_t hand2Present;
    uint8_t score1, score2;
    uint8_t goalFlash;     // 0 none, 1 = but joueur1 (côté droit), 2 = but joueur2 (côté gauche)
    uint8_t bounceSide;    // 0 none, 1 = mur haut, 2 = mur bas
    float bounceX, bounceY;
    uint8_t bounceId;
};
#pragma pack(pop)

GamePacket pkt = {0};
unsigned long lastPacketMs = 0;
uint8_t lastBounceId = 0;

// ─── Buffers d'effets persistants ────────────────────────────────────────────
uint8_t lineFlashTop = 0, lineFlashBottom = 0;     // flash plein-bord, décroissance rapide
uint8_t remnantTop[PANEL_W]   = {0};               // pulsation rémanente locale (mur haut)
uint8_t remnantBottom[PANEL_W] = {0};              // idem mur bas
unsigned long goalFlashUntilMs = 0;
uint8_t goalFlashSide = 0;

// ─── Police 3x5 pour les chiffres du score ───────────────────────────────────
const uint8_t DIGIT_FONT[10][5] = {
    {0b111,0b101,0b101,0b101,0b111}, // 0
    {0b010,0b010,0b010,0b010,0b010}, // 1
    {0b111,0b001,0b111,0b100,0b111}, // 2
    {0b111,0b001,0b111,0b001,0b111}, // 3
    {0b101,0b101,0b111,0b001,0b001}, // 4
    {0b111,0b100,0b111,0b001,0b111}, // 5
    {0b111,0b100,0b111,0b101,0b111}, // 6
    {0b111,0b001,0b001,0b001,0b001}, // 7
    {0b111,0b101,0b111,0b101,0b111}, // 8
    {0b111,0b101,0b111,0b001,0b111}, // 9
};

// ─── Déclarations anticipées ──────────────────────────────────────────────────
void stampRemnant(uint8_t* buf, int cx);
void drawDigit(int x, int y, int digit, uint16_t color, int scale, bool rotated);

// ─── Helpers couleur ──────────────────────────────────────────────────────────
uint16_t colorScaled(uint8_t r, uint8_t g, uint8_t b, uint8_t intensity) {
    return matrix->color565(
        (uint16_t)r * intensity / 255,
        (uint16_t)g * intensity / 255,
        (uint16_t)b * intensity / 255
    );
}

uint8_t fadeDown(uint8_t v, float factor) {
    float nv = v * factor;
    return (uint8_t)(nv < 1.0f ? 0 : nv);
}

// ─── Réception UDP ────────────────────────────────────────────────────────────
void pollNetwork() {
    int len = udp.parsePacket();
    if (len > 0 && len != sizeof(GamePacket)) {
        Serial.printf("Paquet UDP de taille inattendue: recu=%d attendu=%d (rejete)\n", len, (int)sizeof(GamePacket));
    }
    if (len == sizeof(GamePacket)) {
        udp.read((uint8_t*)&pkt, sizeof(GamePacket));
        lastPacketMs = millis();

        static unsigned long lastLogMs = 0;
        if (millis() - lastLogMs > 500) {
            lastLogMs = millis();
            Serial.printf(
                "pkt seq=%lu puck=(%.1f,%.1f) hand1=%d(%.1f,%.1f) hand2=%d(%.1f,%.1f) score=%d-%d\n",
                pkt.seq, pkt.puckX, pkt.puckY,
                pkt.hand1Present, pkt.hand1X, pkt.hand1Y,
                pkt.hand2Present, pkt.hand2X, pkt.hand2Y,
                pkt.score1, pkt.score2
            );
        }

        if (pkt.bounceId != lastBounceId) {
            lastBounceId = pkt.bounceId;
            float bx = pkt.bounceX - MATRIX_OFFSET_X;
            if (bx >= -4 && bx < PANEL_W + 4) {
                int cx = constrain((int)bx, 0, PANEL_W - 1);
                if (pkt.bounceSide == 1) {
                    lineFlashTop = 255;
                    stampRemnant(remnantTop, cx);
                } else if (pkt.bounceSide == 2) {
                    lineFlashBottom = 255;
                    stampRemnant(remnantBottom, cx);
                }
            }
        }

        if (pkt.goalFlash != 0) {
            goalFlashSide = pkt.goalFlash;
            goalFlashUntilMs = millis() + 900;
        }
    }
}

void stampRemnant(uint8_t* buf, int cx) {
    for (int dx = -3; dx <= 3; dx++) {
        int x = cx + dx;
        if (x < 0 || x >= PANEL_W) continue;
        uint8_t v = (uint8_t)(255 * (1.0f - fabsf(dx) / 4.0f));
        if (v > buf[x]) buf[x] = v;
    }
}

// ─── Mise à jour des effets (décroissance) ───────────────────────────────────
void updateEffects() {
    lineFlashTop    = fadeDown(lineFlashTop, 0.80f);
    lineFlashBottom = fadeDown(lineFlashBottom, 0.80f);
    for (int x = 0; x < PANEL_W; x++) {
        remnantTop[x]    = fadeDown(remnantTop[x], 0.975f);   // ~ quelques secondes
        remnantBottom[x] = fadeDown(remnantBottom[x], 0.975f);
    }
}

// ─── Dessin : fumée douce autour d'une main ──────────────────────────────────
void drawHandSmoke(float gx, float gy, uint32_t phaseMs) {
    float lx = gx - MATRIX_OFFSET_X;
    if (lx < -8 || lx >= PANEL_W + 8) return;

    const int RADIUS = 6;
    for (int dy = -RADIUS; dy <= RADIUS; dy++) {
        for (int dx = -RADIUS; dx <= RADIUS; dx++) {
            float dist = sqrtf(dx * dx + dy * dy);
            if (dist > RADIUS) continue;

            // Volute : léger décalage angulaire animé selon la distance, façon fumée
            float angle = atan2f(dy, dx) + sinf(phaseMs * 0.002f + dist * 0.6f) * 0.6f;
            float swirl = 0.5f + 0.5f * sinf(angle * 2.0f + phaseMs * 0.003f);

            float falloff = 1.0f - (dist / RADIUS);
            falloff = falloff * falloff;
            uint8_t intensity = (uint8_t)(falloff * (130 + 90 * swirl));
            if (intensity < 6) continue;

            int x = (int)(lx + dx);
            int y = (int)(gy + dy);
            if (x < 0 || x >= PANEL_W || y < 0 || y >= PANEL_H) continue;

            // Fumée blanc-bleuté très douce
            uint16_t c = colorScaled(170, 200, 255, intensity);
            matrix->drawPixel(x, y, c);
        }
    }
}

// ─── Dessin : palet ───────────────────────────────────────────────────────────
void drawPuck(float gx, float gy) {
    float lx = gx - MATRIX_OFFSET_X;
    if (lx < -2 || lx >= PANEL_W + 2) return;
    int x = (int)lx, y = (int)gy;
    matrix->fillCircle(x, y, 1, C_WHITE);
    matrix->drawPixel(x, max(0, y - 2), colorScaled(255, 255, 255, 60));
}

// ─── Dessin : bords pulsants + rémanence ──────────────────────────────────────
void drawWalls(unsigned long nowMs) {
    float ambient = 40 + 25 * sinf(nowMs * 0.0015f);   // respiration douce permanente
    for (int x = 0; x < PANEL_W; x++) {
        uint8_t topI = (uint8_t)constrain((int)ambient + lineFlashTop + remnantTop[x], 0, 255);
        uint8_t botI = (uint8_t)constrain((int)ambient + lineFlashBottom + remnantBottom[x], 0, 255);
        matrix->drawPixel(x, 0,           colorScaled(120, 200, 255, topI));
        matrix->drawPixel(x, PANEL_H - 1, colorScaled(120, 200, 255, botI));
    }
}

// ─── Dessin : ligne de but + aura pulsante ───────────────────────────────────
void drawGoal(int globalEdgeX, uint16_t teamColor, unsigned long nowMs) {
    float lx = globalEdgeX - MATRIX_OFFSET_X;
    if (lx < -3 || lx >= PANEL_W + 3) return;
    int x = constrain((int)lx, 0, PANEL_W - 1);

    int half = PANEL_H / 4;   // GOAL_HEIGHT_RATIO = 0.5 -> moitié centrale
    int y0 = PANEL_H / 2 - half;
    int y1 = PANEL_H / 2 + half;

    float pulse = 0.5f + 0.5f * sinf(nowMs * 0.0025f);
    bool flashing = (millis() < goalFlashUntilMs);

    for (int y = y0; y <= y1; y++) {
        uint8_t base = (uint8_t)(60 + 80 * pulse);
        uint8_t intensity = flashing ? 255 : base;
        matrix->drawPixel(x, y, colorScaled(
            (teamColor >> 11) << 3, ((teamColor >> 5) & 0x3F) << 2, (teamColor & 0x1F) << 3,
            intensity));
        // léger halo vers l'intérieur du terrain
        int innerX = x + (globalEdgeX == 0 ? 1 : -1);
        if (innerX >= 0 && innerX < PANEL_W) {
            uint16_t halo = colorScaled((teamColor >> 11) << 3, ((teamColor >> 5) & 0x3F) << 2,
                                         (teamColor & 0x1F) << 3, intensity / 4);
            matrix->drawPixel(innerX, y, halo);
        }
    }
}

// ─── Dessin : un chiffre, normal ou rotation 180° ────────────────────────────
void drawDigit(int x, int y, int digit, uint16_t color, int scale, bool rotated) {
    if (digit < 0 || digit > 9) return;
    for (int row = 0; row < 5; row++) {
        for (int col = 0; col < 3; col++) {
            bool on = (DIGIT_FONT[digit][row] >> (2 - col)) & 0x1;
            if (!on) continue;
            int rr = rotated ? (4 - row) : row;
            int cc = rotated ? (2 - col) : col;
            matrix->fillRect(x + cc * scale, y + rr * scale, scale, scale, color);
        }
    }
}

void drawNumber(int rightX, int y, int value, uint16_t color, int scale, bool rotated) {
    // rightX = bord droit d'alignement (le nombre se construit vers la gauche)
    char buf[4];
    snprintf(buf, sizeof(buf), "%d", value);
    int len = strlen(buf);
    int digitW = 3 * scale + scale; // chiffre + espace
    for (int i = 0; i < len; i++) {
        int digit = buf[len - 1 - i] - '0';
        int x = rotated ? rightX - (len - 1 - i) * digitW - 3 * scale
                         : rightX - (i + 1) * digitW + scale;
        drawDigit(x, y, digit, color, scale, rotated);
    }
}

// ─── Dessin : score central, lisible dans les deux sens ─────────────────────
void drawScore() {
    int scale = 2;
    int centerX = PANEL_W / 2;

    // Copie normale (bas de l'écran, lue par un joueur regardant "vers le haut")
    drawNumber(centerX - 4, PANEL_H / 2 + 6, pkt.score1, C_WHITE, scale, false);
    drawNumber(centerX + 4 + 3 * scale, PANEL_H / 2 + 6, pkt.score2, C_WHITE, scale, false);

    // Copie tournée 180° (haut de l'écran, lue par le joueur en face)
    drawNumber(centerX + 4 + 3 * scale, PANEL_H / 2 - 6 - 5 * scale, pkt.score1, C_WHITE, scale, true);
    drawNumber(centerX - 4, PANEL_H / 2 - 6 - 5 * scale, pkt.score2, C_WHITE, scale, true);
}

// ─── Setup ────────────────────────────────────────────────────────────────────
void setup() {
    Serial.begin(115200);

    HUB75_I2S_CFG cfg(PANEL_W, PANEL_H, PANEL_CHAIN);
    cfg.gpio.e = 32;   // requis pour un panneau 64x64 (scan 1/32) — voir schéma de câblage
    cfg.i2sspeed = HUB75_I2S_CFG::HZ_8M;   // plus lent = plus tolérant aux interruptions WiFi
    cfg.double_buff = true;   // dessine dans un buffer caché puis bascule d'un coup :
                               // évite le déchirement d'image (tearing) pendant qu'on
                               // dessine beaucoup de pixels par frame (fumée, score...)
    cfg.latch_blanking = 4;   // masque le bruit de timing pendant les émissions radio
    matrix = new MatrixPanel_I2S_DMA(cfg);
    matrix->begin();
    matrix->setBrightness8(90);
    matrix->clearScreen();

    C_BLACK = matrix->color565(0, 0, 0);
    C_WHITE = matrix->color565(255, 255, 255);

    WiFi.mode(WIFI_STA);
    WiFi.setSleep(false);   // le mode veille du modem WiFi coupe périodiquement le CPU,
                             // ce qui dérègle le timing DMA de la matrice (scintillement,
                             // barres rouges) — désactivé pour un rendu stable.
    esp_wifi_set_ps(WIFI_PS_NONE);   // WiFi.setSleep(false) seul ne suffit pas toujours à
                                       // couper l'économie d'énergie radio au niveau IDF
    WiFi.begin(WIFI_SSID, WIFI_PASS);
    matrix->setTextColor(C_WHITE);
    matrix->setCursor(2, 28);
    matrix->print("WiFi...");
    while (WiFi.status() != WL_CONNECTED) {
        delay(300);
    }
    udp.begin(UDP_PORT);
    Serial.printf("WiFi connecte. IP de ce module: %s — port UDP: %d\n",
                  WiFi.localIP().toString().c_str(), UDP_PORT);
    Serial.println("Verifie que config.ESP32_IP cote Python correspond exactement a cette IP.");
    matrix->clearScreen();

    pkt.canvasW = PANEL_W;
    pkt.canvasH = PANEL_H;
    pkt.puckX = PANEL_W / 2.0f;
    pkt.puckY = PANEL_H / 2.0f;
}

// ─── Loop ─────────────────────────────────────────────────────────────────────
void loop() {
    pollNetwork();
    updateEffects();

    unsigned long nowMs = millis();
    matrix->clearScreen();

    drawWalls(nowMs);
    drawGoal(0,               matrix->color565(255, 90, 90), nowMs);   // but joueur2 (gauche)
    drawGoal(pkt.canvasW - 1, matrix->color565(90, 160, 255), nowMs);  // but joueur1 (droite)

    if (pkt.hand1Present) drawHandSmoke(pkt.hand1X, pkt.hand1Y, nowMs);
    if (pkt.hand2Present) drawHandSmoke(pkt.hand2X, pkt.hand2Y, nowMs);

    drawPuck(pkt.puckX, pkt.puckY);
    drawScore();

    // Signal de vie : si plus de paquet depuis 1.5s, écran tamisé (perte de liaison)
    if (millis() - lastPacketMs > 1500 && lastPacketMs != 0) {
        matrix->setBrightness8(20);
    } else {
        matrix->setBrightness8(90);
    }

    matrix->flipDMABuffer();   // bascule le buffer dessiné <-> affiché, sans déchirement

    delay(16); // ~60 fps
}
