/*
 * DEMO VIDEOS ESP-NOW — TELECOMMANDE : N'IMPORTE QUEL des 7 boutons passe a la video
 * SUIVANTE de la matrice (boucle sur les 7). Recepteur : demo_videos_espnow.
 * ESP32 classique, FQBN esp32:esp32:esp32.
 *
 * Boutons (un fil vers GND, pull-up interne), tous equivalents :
 *   GPIO 12, 14, 27, 26, 23, 32, 33
 * GPIO 12 = broche de demarrage (MTDI) : ne pas la tirer a 3,3 V par une resistance
 * externe, sinon l'ESP32 ne demarre plus. Ici le bouton la met a GND : OK.
 *
 * Radio : STA, canal 1, broadcast ESP-NOW. Chaque appui est envoye 3 fois (meme seq,
 * le recepteur ecarte les doublons) pour absorber une trame perdue. Serie 115200.
 */
#include <Arduino.h>
#include <WiFi.h>
#include <esp_now.h>
#include <esp_wifi.h>
#include <string.h>

#define RADIO_CHANNEL 1
#define VMAGIC        0x5456      // "TV"
#define VVER          1
#define DEBOUNCE_MS   30

static const uint8_t BTN[] = {12, 14, 27, 26, 23, 32, 33};
#define NB (sizeof(BTN) / sizeof(BTN[0]))

typedef struct __attribute__((packed)) { uint16_t magic; uint8_t ver; uint8_t video; uint32_t seq; } VideoPacket;
static const uint8_t BCAST[6] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
#define NVIDEOS 7                 // = DEMO_COUNT du recepteur (demo_videos_espnow/videos.h)
uint8_t  curVideo = 0;            // la matrice demarre sur la video 0 : le 1er appui envoie la 1
uint32_t seq = 0;
bool     prev[NB];
uint32_t lastChange[NB];

void sendVideo(uint8_t v) {
  VideoPacket p = {VMAGIC, VVER, v, ++seq};
  for (int i = 0; i < 3; i++) { esp_now_send(BCAST, (uint8_t *)&p, sizeof p); delay(15); }
  Serial.printf("[TX] video %u (seq %lu)\n", v, (unsigned long)seq);
}

void setup() {
  Serial.begin(115200); delay(200);
  for (uint8_t i = 0; i < NB; i++) { pinMode(BTN[i], INPUT_PULLUP); prev[i] = true; }
  WiFi.mode(WIFI_STA); WiFi.disconnect();
  esp_wifi_set_ps(WIFI_PS_NONE);
  esp_wifi_set_channel(RADIO_CHANNEL, WIFI_SECOND_CHAN_NONE);
  if (esp_now_init() != ESP_OK) { Serial.println("[ESP-NOW] init KO"); return; }
  esp_now_peer_info_t peer = {};
  memcpy(peer.peer_addr, BCAST, 6); peer.channel = RADIO_CHANNEL; peer.encrypt = false;
  esp_now_add_peer(&peer);
  Serial.printf("[TELECOMMANDE] %u boutons prets, canal %d\n", (unsigned)NB, RADIO_CHANNEL);
}

void loop() {
  uint32_t now = millis();
  for (uint8_t i = 0; i < NB; i++) {
    bool level = digitalRead(BTN[i]);                       // HIGH = relache
    if (level != prev[i] && now - lastChange[i] > DEBOUNCE_MS) {
      lastChange[i] = now; prev[i] = level;
      if (!level) { curVideo = (curVideo + 1) % NVIDEOS; sendVideo(curVideo); }   // appui sur N'IMPORTE QUEL bouton = video suivante
    }
  }
  delay(2);
}
