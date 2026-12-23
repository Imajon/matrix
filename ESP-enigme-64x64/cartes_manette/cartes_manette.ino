/*
 * CARTES — MANETTE du jeu de tir (scene Space Invaders de cartes/).
 * ESP32 classique, FQBN esp32:esp32:esp32. Meme principe que T_manette (matrice-duel) :
 * l'etat des boutons est diffuse en ESP-NOW ~50 fois/s (broadcast, canal 1).
 *
 * Boutons (un fil vers GND, pull-up interne) :
 *   GPIO 12 = GAUCHE (bit0)   GPIO 14 = TIR (bit1)   GPIO 27 = DROITE (bit2)
 * GPIO 12 = broche de demarrage (MTDI) : pas de resistance vers 3,3 V, sinon plus de boot.
 * Pour reorganiser : modifier la table BTN[] (le bit = le role cote matrice).
 */
#include <Arduino.h>
#include <WiFi.h>
#include <esp_now.h>
#include <esp_wifi.h>
#include <string.h>

#define RADIO_CHANNEL 1
#define SEND_HZ       50
#define CMAGIC        0x434A      // "CJ" (Cartes Jeu) : protocole IDENTIQUE dans cartes.ino
#define CVER          1

struct BtnMap { uint8_t gpio; uint8_t bit; const char *nom; };
BtnMap BTN[] = { {12, 0, "GAUCHE"}, {14, 1, "TIR"}, {27, 2, "DROITE"} };
#define NB (sizeof(BTN) / sizeof(BTN[0]))

typedef struct __attribute__((packed)) { uint16_t magic; uint8_t ver; uint8_t buttons; uint32_t seq; } PadPacket;
static const uint8_t BCAST[6] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
uint32_t seq = 0;
uint8_t  lastSent = 0xFF;

void setup() {
  Serial.begin(115200); delay(200);
  for (uint8_t i = 0; i < NB; i++) pinMode(BTN[i].gpio, INPUT_PULLUP);
  WiFi.mode(WIFI_STA); WiFi.disconnect();
  esp_wifi_set_ps(WIFI_PS_NONE);
  esp_wifi_set_channel(RADIO_CHANNEL, WIFI_SECOND_CHAN_NONE);
  if (esp_now_init() != ESP_OK) { Serial.println("[ESP-NOW] init KO"); return; }
  esp_now_peer_info_t peer = {};
  memcpy(peer.peer_addr, BCAST, 6); peer.channel = RADIO_CHANNEL; peer.encrypt = false;
  esp_now_add_peer(&peer);
  Serial.printf("[MANETTE CARTES] canal %d\n", RADIO_CHANNEL);
  for (uint8_t i = 0; i < NB; i++) Serial.printf("   GPIO%-2d -> bit%d -> %s\n", BTN[i].gpio, BTN[i].bit, BTN[i].nom);
}

void loop() {
  uint8_t b = 0;
  for (uint8_t i = 0; i < NB; i++) if (!digitalRead(BTN[i].gpio)) b |= 1 << BTN[i].bit;
  PadPacket p = {CMAGIC, CVER, b, ++seq};
  esp_now_send(BCAST, (uint8_t *)&p, sizeof p);   // etat complet a chaque trame : une perte ne coute rien
  if (b != lastSent) { Serial.printf("[TX] boutons %u%u%u\n", b & 1, (b >> 1) & 1, (b >> 2) & 1); lastSent = b; }
  delay(1000 / SEND_HZ);
}
