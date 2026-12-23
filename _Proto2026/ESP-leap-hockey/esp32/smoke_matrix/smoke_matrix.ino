/*
 * FUMÉE VIVANTE — rendu matrice LED, module ESP32
 * Librairie : ESP32-HUB75-MatrixPanel-I2S-DMA
 *
 * Concept : une fumée évolue en permanence par elle-même (champ de
 * mouvement animé par bruit), même sans main présente. Quand une main
 * apparaît au-dessus du capteur Leap Motion (PC -> UDP -> ce module), elle
 * injecte de la densité et "souffle" la fumée localement selon sa position
 * et son déplacement.
 *
 * Tout tourne ici : le PC ne fait que suivre la main et transmettre sa
 * position, aucune grille de pixels n'est envoyée sur le réseau.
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

// ─── Protocole réseau (doit rester identique à pc/network.py STRUCT_FMT) ─────
#pragma pack(push, 1)
struct HandPacket {
    uint32_t seq;
    uint16_t canvasW, canvasH;
    float handX, handY;
    uint8_t handPresent;
};
#pragma pack(pop)

HandPacket pkt = {0};
unsigned long lastPacketMs = 0;

float handXf = -1, handYf = -1;       // dernière position connue (pixels locaux), -1 = jamais vue
float handVelX = 0, handVelY = 0;     // vitesse estimée (pixels/frame)
bool  handWasPresent = false;

// ─── Grille de simulation (densité, double buffer) ───────────────────────────
static uint8_t densityA[PANEL_W][PANEL_H];
static uint8_t densityB[PANEL_W][PANEL_H];
uint8_t (*densityCur)[PANEL_H] = densityA;
uint8_t (*densityNext)[PANEL_H] = densityB;

// ─── Paramètres de la simulation ─────────────────────────────────────────────
#define FLOW_SPEED        0.9f     // vitesse d'écoulement ambiant (px/frame)
#define DECAY             0.985f   // dissipation de la fumée par frame
#define HAND_RADIUS       9.0f     // rayon d'influence de la main (px)
#define HAND_INJECT       230      // densité injectée sous la main
#define HAND_PUSH_GAIN    2.5f     // force du "souffle" proportionnel à la vitesse de la main

// ─── Bruit 2D bon marché (pas de vrai Perlin, juste des sinus combinés) ──────
float noise2(float x, float y) {
    return sinf(x * 0.13f + y * 0.07f) * 0.5f +
           sinf(x * 0.05f - y * 0.11f + 1.7f) * 0.5f;
}

void flowAt(float x, float y, float t, float &fx, float &fy) {
    float angle = noise2(x * 0.08f + t * 0.35f, y * 0.08f - t * 0.22f) * 3.14159f * 2.0f;
    fx = cosf(angle) * FLOW_SPEED;
    fy = sinf(angle) * FLOW_SPEED;
}

// ─── Champ d'écoulement précalculé sur grille grossière ──────────────────────
// Calculer sin/cos par pixel (4096x) est trop coûteux pour cohabiter avec le
// WiFi sans perturber le DMA de la matrice. On calcule le bruit sur une
// grille grossière (1 point tous les COARSE pixels) puis on interpole
// linéairement pour chaque pixel — visuellement quasi identique, beaucoup
// moins de trigonométrie.
#define COARSE 8
#define COARSE_NX (PANEL_W / COARSE + 2)
#define COARSE_NY (PANEL_H / COARSE + 2)
static float coarseFx[COARSE_NX][COARSE_NY];
static float coarseFy[COARSE_NX][COARSE_NY];

void buildCoarseFlow(float t) {
    for (int cx = 0; cx < COARSE_NX; cx++) {
        for (int cy = 0; cy < COARSE_NY; cy++) {
            flowAt(cx * COARSE, cy * COARSE, t, coarseFx[cx][cy], coarseFy[cx][cy]);
        }
    }
}

void flowAtFast(int x, int y, float &fx, float &fy) {
    float gx = (float)x / COARSE, gy = (float)y / COARSE;
    int cx0 = (int)gx, cy0 = (int)gy;
    int cx1 = cx0 + 1, cy1 = cy0 + 1;
    float tx = gx - cx0, ty = gy - cy0;

    fx = coarseFx[cx0][cy0] * (1 - tx) * (1 - ty) + coarseFx[cx1][cy0] * tx * (1 - ty)
       + coarseFx[cx0][cy1] * (1 - tx) * ty       + coarseFx[cx1][cy1] * tx * ty;
    fy = coarseFy[cx0][cy0] * (1 - tx) * (1 - ty) + coarseFy[cx1][cy0] * tx * (1 - ty)
       + coarseFy[cx0][cy1] * (1 - tx) * ty       + coarseFy[cx1][cy1] * tx * ty;
}

// Échantillonnage bilinéaire de la grille courante
float sampleDensity(float x, float y) {
    if (x < 0) x = 0;
    if (y < 0) y = 0;
    if (x > PANEL_W - 1.001f) x = PANEL_W - 1.001f;
    if (y > PANEL_H - 1.001f) y = PANEL_H - 1.001f;

    int x0 = (int)x, y0 = (int)y;
    int x1 = x0 + 1, y1 = y0 + 1;
    float tx = x - x0, ty = y - y0;

    float v00 = densityCur[x0][y0];
    float v10 = densityCur[x1][y0];
    float v01 = densityCur[x0][y1];
    float v11 = densityCur[x1][y1];

    float a = v00 * (1 - tx) + v10 * tx;
    float b = v01 * (1 - tx) + v11 * tx;
    return a * (1 - ty) + b * ty;
}

// ─── Réception UDP ────────────────────────────────────────────────────────────
void pollNetwork() {
    int len = udp.parsePacket();
    if (len == sizeof(HandPacket)) {
        udp.read((uint8_t*)&pkt, sizeof(HandPacket));
        lastPacketMs = millis();

        float lx = pkt.handX - MATRIX_OFFSET_X;
        float ly = pkt.handY;

        if (pkt.handPresent) {
            if (handWasPresent) {
                handVelX = lx - handXf;
                handVelY = ly - handYf;
            } else {
                handVelX = 0;
                handVelY = 0;
            }
            handXf = lx;
            handYf = ly;
        }
        handWasPresent = pkt.handPresent;
    }
}

// ─── Pas de simulation ────────────────────────────────────────────────────────
void stepSimulation(float t) {
    buildCoarseFlow(t);

    // Passe 1 : advection ambiante sur toute la grille, à partir du champ
    // précalculé (pas de trigonométrie par pixel ici).
    for (int x = 0; x < PANEL_W; x++) {
        for (int y = 0; y < PANEL_H; y++) {
            float fx, fy;
            flowAtFast(x, y, fx, fy);
            float val = sampleDensity(x - fx, y - fy) * DECAY;
            densityNext[x][y] = (uint8_t)(val > 255 ? 255 : val);
        }
    }

    // Naissance spontanée de fumée ambiante : quelques pixels aléatoires par
    // frame plutôt qu'un test de probabilité sur les 4096 pixels.
    for (int i = 0; i < 6; i++) {
        int x = random(PANEL_W), y = random(PANEL_H);
        int val = densityNext[x][y] + random(40, 120);
        densityNext[x][y] = (uint8_t)(val > 255 ? 255 : val);
    }

    // Passe 2 : la main ne perturbe qu'une petite zone locale autour d'elle
    // (pas besoin de retester les 4096 pixels pour une influence de rayon ~9px).
    bool handActive = handWasPresent && handXf >= -HAND_RADIUS && handXf < PANEL_W + HAND_RADIUS;
    if (handActive) {
        int x0 = max(0, (int)(handXf - HAND_RADIUS));
        int x1 = min(PANEL_W - 1, (int)(handXf + HAND_RADIUS));
        int y0 = max(0, (int)(handYf - HAND_RADIUS));
        int y1 = min(PANEL_H - 1, (int)(handYf + HAND_RADIUS));

        for (int x = x0; x <= x1; x++) {
            for (int y = y0; y <= y1; y++) {
                float dx = x - handXf, dy = y - handYf;
                float dist = sqrtf(dx * dx + dy * dy);
                if (dist >= HAND_RADIUS) continue;

                float falloff = 1.0f - (dist / HAND_RADIUS);
                float pushx = handVelX * HAND_PUSH_GAIN + (dist > 0.01f ? dx / dist : 0.0f) * 1.5f;
                float pushy = handVelY * HAND_PUSH_GAIN + (dist > 0.01f ? dy / dist : 0.0f) * 1.5f;
                float fx = pushx * falloff, fy = pushy * falloff;

                float val = sampleDensity(x - fx, y - fy) * DECAY;
                float inject = HAND_INJECT * falloff * falloff;
                if (inject > val) val = inject;

                densityNext[x][y] = (uint8_t)(val > 255 ? 255 : val);
            }
        }
    }

    // swap des buffers
    uint8_t (*tmp)[PANEL_H] = densityCur;
    densityCur = densityNext;
    densityNext = tmp;
}

// ─── Rendu ────────────────────────────────────────────────────────────────────
// Correction couleur par moitié : le panneau a une teinte légèrement
// différente entre le haut (plus bleu) et le bas (plus rouge) — probablement
// une différence de calibration entre les deux puces driver / lots de LED.
// Ajuste ces gains (0.0–1.5) à l'œil jusqu'à ce que les deux moitiés
// paraissent neutres.
#define TOP_R_GAIN 1.15f
#define TOP_G_GAIN 1.00f
#define TOP_B_GAIN 0.85f
#define BOT_R_GAIN 0.85f
#define BOT_G_GAIN 1.00f
#define BOT_B_GAIN 1.15f

void renderSmoke() {
    for (int x = 0; x < PANEL_W; x++) {
        for (int y = 0; y < PANEL_H; y++) {
            uint8_t d = densityCur[x][y];
            // Fumée blanc-bleuté froid : un peu de bleu même à faible densité
            float r = d;
            float g = d;
            float b = min(255, d + 35);

            if (y < PANEL_H / 2) {
                r *= TOP_R_GAIN; g *= TOP_G_GAIN; b *= TOP_B_GAIN;
            } else {
                r *= BOT_R_GAIN; g *= BOT_G_GAIN; b *= BOT_B_GAIN;
            }
            if (r > 255) r = 255;
            if (g > 255) g = 255;
            if (b > 255) b = 255;

            matrix->drawPixel(x, y, matrix->color565((uint8_t)r, (uint8_t)g, (uint8_t)b));
        }
    }
}

// ─── Setup ────────────────────────────────────────────────────────────────────
void setup() {
    Serial.begin(115200);
    delay(200);
    Serial.println("=== Boot smoke_matrix ===");
    randomSeed(esp_random());

    HUB75_I2S_CFG cfg(PANEL_W, PANEL_H, PANEL_CHAIN);
    cfg.gpio.e = 32;   // requis pour un panneau 64x64 (scan 1/32)
    cfg.i2sspeed = HUB75_I2S_CFG::HZ_8M;   // marge de timing supplémentaire face aux micro-coupures WiFi
    cfg.double_buff = true;
    matrix = new MatrixPanel_I2S_DMA(cfg);
    matrix->begin();
    matrix->setBrightness8(90);
    matrix->clearScreen();
    matrix->flipDMABuffer();

    memset(densityA, 0, sizeof(densityA));
    memset(densityB, 0, sizeof(densityB));

    Serial.println("Matrice initialisee. Connexion WiFi...");
    WiFi.mode(WIFI_STA);
    WiFi.setSleep(false);
    esp_wifi_set_ps(WIFI_PS_NONE);   // désactive aussi l'économie d'énergie au niveau bas (au-delà de WiFi.setSleep)
    WiFi.begin(WIFI_SSID, WIFI_PASS);
    matrix->setTextColor(matrix->color565(255, 255, 255));
    matrix->setCursor(2, 28);
    matrix->print("WiFi...");
    matrix->flipDMABuffer();   // sans ça, avec double_buff actif, ce texte ne s'affiche jamais

    unsigned long wifiStart = millis();
    while (WiFi.status() != WL_CONNECTED) {
        delay(300);
        Serial.print(".");
        if (millis() - wifiStart > 15000) {
            Serial.println("\nWiFi toujours pas connecte apres 15s — verifie SSID/mot de passe/portee.");
            wifiStart = millis();
        }
    }
    udp.begin(UDP_PORT);
    Serial.printf("\nWiFi connecte. IP de ce module: %s — port UDP: %d\n",
                  WiFi.localIP().toString().c_str(), UDP_PORT);
    matrix->clearScreen();
    matrix->flipDMABuffer();

    pkt.canvasW = PANEL_W;
    pkt.canvasH = PANEL_H;

    Serial.println("Setup termine, entree dans loop().");
}

// ─── Loop ─────────────────────────────────────────────────────────────────────
void loop() {
    pollNetwork();

    float t = millis() / 1000.0f;
    stepSimulation(t);
    renderSmoke();

    matrix->flipDMABuffer();
    delay(16); // ~60 fps
}
