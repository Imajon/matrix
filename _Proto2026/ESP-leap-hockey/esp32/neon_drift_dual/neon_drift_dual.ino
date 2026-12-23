/*
 * NEON DRIFT — DEUX panneaux 64x64 chaines sur le MEME ESP32
 * Librairies : ESP32-HUB75-MatrixPanel-I2S-DMA + esp_now (WiFi ESP32 natif)
 *
 * Variante de neon_drift.ino pour un canvas 128x64 (deux panneaux chaines,
 * comme space_invaders_matrix_dual.ino : sortie donnees du panneau 1 ->
 * entree du panneau 2, un seul ESP32 suffit). Meme manette/protocole que
 * Space Invaders (voir esp32/space_invaders_controller/) — inchangee.
 *
 * Volontairement PAS retro : pas de grille de sprites carres, pas de
 * deplacement case par case. Le vaisseau a une inertie (acceleration +
 * friction) au lieu d'un mouvement instantane, laisse une trainee qui
 * s'estompe, les ennemis sont des orbes lumineux (glow radial, pas des
 * carres pleins), les impacts declenchent des explosions de particules, et
 * les couleurs derivent en continu sur un cycle de teinte (HSV) plutot que
 * des couleurs fixes. Fond d'etoiles qui defile lentement pour la profondeur.
 */

#include <Arduino.h>
#include <WiFi.h>
#include <esp_now.h>
#include <esp_wifi.h>
#include <ESP32-HUB75-MatrixPanel-I2S-DMA.h>

// ─── Panneaux ─────────────────────────────────────────────────────────────────
#define PANEL_W 64        // largeur d'UN panneau physique
#define PANEL_H 64
#define PANEL_CHAIN 2     // deux panneaux chaines sur le meme bus
#define CANVAS_W (PANEL_W * PANEL_CHAIN)   // 128 — largeur totale du jeu

MatrixPanel_I2S_DMA *matrix = nullptr;

// ─── Protocole ESP-NOW (identique a space_invaders_controller.ino) ──────────
#pragma pack(push, 1)
struct ControlPacket {
    uint32_t seq;
    uint8_t forward, back, up, down, fire;
};
#pragma pack(pop)

volatile ControlPacket ctrl = {0};
volatile unsigned long lastRecvMs = 0;

void onDataRecv(const uint8_t *mac_addr, const uint8_t *data, int len) {
    if (len != sizeof(ControlPacket)) return;
    memcpy((void*)&ctrl, data, sizeof(ControlPacket));
    lastRecvMs = millis();
}

// ─── Couleur : conversion HSV -> RGB565 pour un cycle de teintes continu ────
uint16_t hsv565(float hueDeg, float sat, float val) {
    hueDeg = fmodf(hueDeg, 360.0f);
    if (hueDeg < 0) hueDeg += 360.0f;
    float c = val * sat;
    float x = c * (1 - fabsf(fmodf(hueDeg / 60.0f, 2.0f) - 1));
    float m = val - c;
    float r, g, b;
    if      (hueDeg < 60)  { r = c; g = x; b = 0; }
    else if (hueDeg < 120) { r = x; g = c; b = 0; }
    else if (hueDeg < 180) { r = 0; g = c; b = x; }
    else if (hueDeg < 240) { r = 0; g = x; b = c; }
    else if (hueDeg < 300) { r = x; g = 0; b = c; }
    else                    { r = c; g = 0; b = x; }
    return matrix->color565((uint8_t)((r + m) * 255), (uint8_t)((g + m) * 255), (uint8_t)((b + m) * 255));
}

// dessine un point avec un halo doux (glow radial), pas un carre plein
void drawGlow(float cx, float cy, float radius, float hue, float brightness) {
    int r = (int)ceilf(radius) + 1;
    for (int dy = -r; dy <= r; dy++) {
        for (int dx = -r; dx <= r; dx++) {
            float dist = sqrtf((float)(dx * dx + dy * dy));
            if (dist > radius + 1.5f) continue;
            float falloff = 1.0f - constrain(dist / (radius + 1.5f), 0.0f, 1.0f);
            falloff = falloff * falloff;
            float v = brightness * falloff;
            if (v < 0.04f) continue;
            int x = (int)(cx + dx), y = (int)(cy + dy);
            if (x < 0 || x >= CANVAS_W || y < 0 || y >= PANEL_H) continue;
            matrix->drawPixel(x, y, hsv565(hue, 0.85f, v));
        }
    }
}

// ─── Joueur : mouvement a inertie (acceleration + friction), pas instantane ─
float px = CANVAS_W / 2.0f, py = PANEL_H / 2.0f;
float pvx = 0, pvy = 0;
const float ACCEL = 0.35f;
const float FRICTION = 0.90f;
const float MAX_SPEED = 2.2f;
float playerHue = 195; // cyan-bleu de depart, derive lentement

#define TRAIL_LEN 10
struct TrailPt { float x, y; bool used; };
TrailPt trail[TRAIL_LEN];
int trailHead = 0;
unsigned long lastTrailMs = 0;

// ─── Tirs joueur : plusieurs simultanes, streak lumineux dans le sens du mouvement ─
#define MAX_BULLETS 6
struct Bullet { bool active; float x, y, vx, vy; float hue; };
Bullet bullets[MAX_BULLETS];
unsigned long lastFireMs = 0;
const unsigned long FIRE_COOLDOWN_MS = 160;

// ─── Ennemis : orbes lumineux qui derivent vers le joueur ────────────────────
#define MAX_ORBS 16       // canvas 2x plus large -> plus d'orbes simultanes possibles
struct Orb { bool active; float x, y, vx, vy, radius, hue; };
Orb orbs[MAX_ORBS];
unsigned long lastSpawnMs = 0;

// ─── Particules d'explosion ───────────────────────────────────────────────────
#define MAX_PARTICLES 110
struct Particle { bool active; float x, y, vx, vy, life, hue; };
Particle particles[MAX_PARTICLES];

// ─── Etoiles de fond (parallaxe) ──────────────────────────────────────────────
#define STAR_COUNT 70     // canvas 2x plus large -> plus d'etoiles pour garder la meme densite
struct Star { float x, y; float speed; uint8_t brightness; };
Star stars[STAR_COUNT];

// ─── Etat de jeu ──────────────────────────────────────────────────────────────
enum GameState { STATE_PLAY, STATE_GAME_OVER };
GameState state = STATE_PLAY;
unsigned long stateChangedAtMs = 0;
uint16_t score = 0;
uint8_t lives = 3;
unsigned long hitFlashUntilMs = 0;
float knockbackVx = 0, knockbackVy = 0;

// ─── Police 3x5 minimaliste (score, coin de l'ecran) ─────────────────────────
const uint8_t DIGIT_FONT[10][5] = {
    {0b111,0b101,0b101,0b101,0b111}, {0b010,0b010,0b010,0b010,0b010},
    {0b111,0b001,0b111,0b100,0b111}, {0b111,0b001,0b111,0b001,0b111},
    {0b101,0b101,0b111,0b001,0b001}, {0b111,0b100,0b111,0b001,0b111},
    {0b111,0b100,0b111,0b101,0b111}, {0b111,0b001,0b001,0b001,0b001},
    {0b111,0b101,0b111,0b101,0b111}, {0b111,0b101,0b111,0b001,0b111},
};
void drawDigit(int x, int y, int digit, uint16_t color, float alpha) {
    for (int row = 0; row < 5; row++)
        for (int col = 0; col < 3; col++)
            if ((DIGIT_FONT[digit][row] >> (2 - col)) & 0x1) {
                if (alpha >= 0.999f) matrix->drawPixel(x + col, y + row, color);
                else matrix->drawPixel(x + col, y + row, hsv565(0, 0, alpha)); // utilise pour le fade game-over
            }
}
void drawNumber(int x, int y, int value, uint16_t color, float alpha = 1.0f) {
    char buf[6];
    snprintf(buf, sizeof(buf), "%d", value);
    for (int i = 0; buf[i]; i++) drawDigit(x + i * 4, y, buf[i] - '0', color, alpha);
}

// ─── Helpers ──────────────────────────────────────────────────────────────────
float distanceOf(float ax, float ay, float bx, float by) {
    return sqrtf((ax - bx) * (ax - bx) + (ay - by) * (ay - by));
}

void spawnParticleBurst(float x, float y, float hue, int count) {
    int spawned = 0;
    for (int i = 0; i < MAX_PARTICLES && spawned < count; i++) {
        if (particles[i].active) continue;
        float ang = random(0, 360) * DEG_TO_RAD;
        float spd = 0.4f + (random(0, 100) / 100.0f) * 1.6f;
        particles[i].active = true;
        particles[i].x = x; particles[i].y = y;
        particles[i].vx = cosf(ang) * spd;
        particles[i].vy = sinf(ang) * spd;
        particles[i].life = 1.0f;
        particles[i].hue = hue + random(-20, 20);
        spawned++;
    }
}

void spawnOrb() {
    int slot = -1;
    for (int i = 0; i < MAX_ORBS; i++) if (!orbs[i].active) { slot = i; break; }
    if (slot < 0) return;

    // apparait sur un bord aleatoire, vise approximativement vers le joueur
    int edge = random(4);
    float x, y;
    if (edge == 0)      { x = -3;            y = random(0, PANEL_H); }
    else if (edge == 1) { x = CANVAS_W + 3;   y = random(0, PANEL_H); }
    else if (edge == 2) { x = random(0, CANVAS_W); y = -3; }
    else                 { x = random(0, CANVAS_W); y = PANEL_H + 3; }

    float ang = atan2f(py - y, px - x) + ((random(0, 100) / 100.0f) - 0.5f) * 0.8f; // vise approx + bruit
    float spd = 0.45f + (score / 400.0f);
    spd = min(spd, 1.4f);

    orbs[slot].active = true;
    orbs[slot].x = x; orbs[slot].y = y;
    orbs[slot].vx = cosf(ang) * spd;
    orbs[slot].vy = sinf(ang) * spd;
    orbs[slot].radius = 1.5f + random(0, 100) / 60.0f;
    orbs[slot].hue = random(0, 360);
}

void startNewGame() {
    score = 0;
    lives = 3;
    px = CANVAS_W / 2.0f; py = PANEL_H / 2.0f;
    pvx = pvy = 0;
    for (int i = 0; i < MAX_BULLETS; i++) bullets[i].active = false;
    for (int i = 0; i < MAX_ORBS; i++) orbs[i].active = false;
    for (int i = 0; i < MAX_PARTICLES; i++) particles[i].active = false;
    for (int i = 0; i < TRAIL_LEN; i++) trail[i].used = false;
    lastSpawnMs = millis();
    state = STATE_PLAY;
}

// ─── Entrees manette : acceleration continue, pas de saut de position ───────
void applyControls() {
    if (millis() - lastRecvMs > 800) return;   // manette injoignable -> le vaisseau derive juste sur son inertie

    ControlPacket c;
    memcpy(&c, (const void*)&ctrl, sizeof(c));

    if (c.forward) pvx += ACCEL;
    if (c.back)    pvx -= ACCEL;
    if (c.up)      pvy -= ACCEL;
    if (c.down)    pvy += ACCEL;

    if (c.fire && millis() - lastFireMs > FIRE_COOLDOWN_MS) {
        // direction de tir = direction du mouvement courant, sinon vers le haut par defaut
        float speed = sqrtf(pvx * pvx + pvy * pvy);
        float dx = (speed > 0.15f) ? pvx / speed : 0;
        float dy = (speed > 0.15f) ? pvy / speed : -1;
        for (int i = 0; i < MAX_BULLETS; i++) {
            if (bullets[i].active) continue;
            bullets[i].active = true;
            bullets[i].x = px; bullets[i].y = py;
            bullets[i].vx = dx * 3.2f; bullets[i].vy = dy * 3.2f;
            bullets[i].hue = playerHue;
            lastFireMs = millis();
            break;
        }
    }
}

// ─── Mise a jour ──────────────────────────────────────────────────────────────
void updatePlayer() {
    pvx += knockbackVx; pvy += knockbackVy;
    knockbackVx = knockbackVy = 0;

    pvx *= FRICTION; pvy *= FRICTION;
    float speed = sqrtf(pvx * pvx + pvy * pvy);
    if (speed > MAX_SPEED) { pvx = pvx / speed * MAX_SPEED; pvy = pvy / speed * MAX_SPEED; }

    px += pvx; py += pvy;
    px = constrain(px, 1.0f, (float)(CANVAS_W - 2));
    py = constrain(py, 1.0f, (float)(PANEL_H - 2));

    playerHue += 0.4f;   // derive lente de teinte, jamais figee

    if (millis() - lastTrailMs > 40) {
        lastTrailMs = millis();
        trail[trailHead] = { px, py, true };
        trailHead = (trailHead + 1) % TRAIL_LEN;
    }
}

void updateBullets() {
    for (int i = 0; i < MAX_BULLETS; i++) {
        if (!bullets[i].active) continue;
        bullets[i].x += bullets[i].vx;
        bullets[i].y += bullets[i].vy;
        if (bullets[i].x < -2 || bullets[i].x > CANVAS_W + 2 || bullets[i].y < -2 || bullets[i].y > PANEL_H + 2) {
            bullets[i].active = false;
            continue;
        }
        for (int o = 0; o < MAX_ORBS; o++) {
            if (!orbs[o].active) continue;
            if (distanceOf(bullets[i].x, bullets[i].y, orbs[o].x, orbs[o].y) < orbs[o].radius + 1.2f) {
                spawnParticleBurst(orbs[o].x, orbs[o].y, orbs[o].hue, 10 + (int)(orbs[o].radius * 4));
                score += (uint16_t)(10 + orbs[o].radius * 6);
                orbs[o].active = false;
                bullets[i].active = false;
                break;
            }
        }
    }
}

void updateOrbs(unsigned long nowMs) {
    unsigned long spawnInterval = max(220, 900 - (int)score);   // s'accelere avec le score
    if (nowMs - lastSpawnMs > spawnInterval) {
        spawnOrb();
        lastSpawnMs = nowMs;
    }

    for (int i = 0; i < MAX_ORBS; i++) {
        if (!orbs[i].active) continue;
        orbs[i].x += orbs[i].vx;
        orbs[i].y += orbs[i].vy;

        if (orbs[i].x < -8 || orbs[i].x > CANVAS_W + 8 || orbs[i].y < -8 || orbs[i].y > PANEL_H + 8) {
            orbs[i].active = false;
            continue;
        }

        if (distanceOf(orbs[i].x, orbs[i].y, px, py) < orbs[i].radius + 1.5f) {
            spawnParticleBurst(px, py, playerHue, 22);
            orbs[i].active = false;
            lives--;
            hitFlashUntilMs = nowMs + 250;
            // petit recul pour ressentir l'impact (feel plus "moderne" qu'un simple flash)
            float ang = atan2f(py - orbs[i].y, px - orbs[i].x);
            knockbackVx = cosf(ang) * 2.5f;
            knockbackVy = sinf(ang) * 2.5f;
            if (lives == 0) {
                state = STATE_GAME_OVER;
                stateChangedAtMs = nowMs;
            }
        }
    }
}

void updateParticles() {
    for (int i = 0; i < MAX_PARTICLES; i++) {
        if (!particles[i].active) continue;
        particles[i].x += particles[i].vx;
        particles[i].y += particles[i].vy;
        particles[i].vx *= 0.92f; particles[i].vy *= 0.92f;
        particles[i].life -= 0.045f;
        if (particles[i].life <= 0) particles[i].active = false;
    }
}

void updateStars() {
    for (int i = 0; i < STAR_COUNT; i++) {
        stars[i].y += stars[i].speed * 0.15f;
        if (stars[i].y > PANEL_H) { stars[i].y = 0; stars[i].x = random(0, CANVAS_W); }
    }
}

// ─── Rendu ────────────────────────────────────────────────────────────────────
void drawStars() {
    for (int i = 0; i < STAR_COUNT; i++)
        matrix->drawPixel((int)stars[i].x, (int)stars[i].y, matrix->color565(stars[i].brightness, stars[i].brightness, stars[i].brightness));
}

void drawTrail() {
    for (int i = 0; i < TRAIL_LEN; i++) {
        int idx = (trailHead + i) % TRAIL_LEN;   // du plus vieux au plus recent
        if (!trail[idx].used) continue;
        float age = (float)i / (float)TRAIL_LEN;   // 0 = vieux, 1 = recent
        drawGlow(trail[idx].x, trail[idx].y, 0.8f, playerHue, age * 0.35f);
    }
}

void drawBullets() {
    for (int i = 0; i < MAX_BULLETS; i++)
        if (bullets[i].active)
            drawGlow(bullets[i].x, bullets[i].y, 1.1f, bullets[i].hue, 0.9f);
}

void drawOrbs() {
    for (int i = 0; i < MAX_ORBS; i++)
        if (orbs[i].active)
            drawGlow(orbs[i].x, orbs[i].y, orbs[i].radius, orbs[i].hue, 0.95f);
}

void drawParticles() {
    for (int i = 0; i < MAX_PARTICLES; i++)
        if (particles[i].active)
            drawGlow(particles[i].x, particles[i].y, 0.6f + particles[i].life, particles[i].hue, particles[i].life);
}

void drawPlayer(unsigned long nowMs) {
    bool flashing = nowMs < hitFlashUntilMs;
    float hue = flashing ? 0 : playerHue;         // flash rouge bref a l'impact
    drawGlow(px, py, 2.2f, hue, 1.0f);
    drawGlow(px, py, 1.0f, hue, 1.0f);            // coeur plus lumineux
}

void drawHud() {
    drawNumber(1, 1, score, matrix->color565(255, 255, 255));
    for (int i = 0; i < lives; i++)
        drawGlow(CANVAS_W - 3 - i * 4, 3, 1.3f, playerHue + 40, 0.9f);
}

// ─── Setup ────────────────────────────────────────────────────────────────────
void setup() {
    Serial.begin(115200);
    randomSeed(esp_random());

    HUB75_I2S_CFG cfg(PANEL_W, PANEL_H, PANEL_CHAIN);
    cfg.gpio.e = 32;
    cfg.i2sspeed = HUB75_I2S_CFG::HZ_8M;
    cfg.double_buff = true;
    cfg.latch_blanking = 1;
    matrix = new MatrixPanel_I2S_DMA(cfg);
    matrix->begin();
    matrix->setBrightness8(90);
    matrix->clearScreen();

    for (int i = 0; i < STAR_COUNT; i++) {
        stars[i].x = random(0, CANVAS_W);
        stars[i].y = random(0, PANEL_H);
        stars[i].speed = 1 + random(0, 3);
        stars[i].brightness = 25 + random(0, 40);
    }

    WiFi.mode(WIFI_STA);
    WiFi.disconnect();
    WiFi.setSleep(false);
    esp_wifi_set_ps(WIFI_PS_NONE);
    if (esp_now_init() != ESP_OK) Serial.println("Erreur init ESP-NOW");
    esp_now_register_recv_cb(onDataRecv);

    Serial.print("MAC de ce module (matrice): ");
    Serial.println(WiFi.macAddress());
    Serial.println("Neon Drift pret. En attente de la manette (ESP-NOW broadcast)...");

    startNewGame();
}

// ─── Loop ─────────────────────────────────────────────────────────────────────
void loop() {
    unsigned long nowMs = millis();
    bool linkOk = (lastRecvMs != 0 && nowMs - lastRecvMs <= 800);

    if (state == STATE_PLAY) {
        applyControls();
        updatePlayer();
        updateBullets();
        updateOrbs(nowMs);
        updateParticles();
    } else if (state == STATE_GAME_OVER) {
        updateParticles();   // laisse les explosions en cours se terminer proprement
        if (nowMs - stateChangedAtMs > 2600) startNewGame();
    }
    updateStars();

    // ─── Rendu (fondu additif implicite : on ne clear pas entre les glows superposes) ───
    matrix->clearScreen();
    drawStars();
    drawParticles();

    if (state == STATE_PLAY) {
        drawTrail();
        drawOrbs();
        drawBullets();
        drawPlayer(nowMs);
        drawHud();
    } else {
        // game over : fondu doux, pas de clignotement agressif
        float t = constrain((nowMs - stateChangedAtMs) / 2600.0f, 0.0f, 1.0f);
        float alpha = 1.0f - fabsf(t - 0.5f) * 1.4f;   // monte puis redescend
        alpha = constrain(alpha, 0.0f, 1.0f);
        drawNumber(CANVAS_W / 2 - 6, PANEL_H / 2 - 3, score, matrix->color565(255,255,255), alpha);
    }

    matrix->setBrightness8(linkOk ? 90 : 20);
    matrix->flipDMABuffer();
    delay(16);   // ~60 fps
}
