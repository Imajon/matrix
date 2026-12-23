/*
 * CARTES — MANETTE 2 : 5 boutons, pas de joystick.
 * ESP32 classique, FQBN esp32:esp32:esp32. Meme trame que cartes_manette / J_manette
 * (protocole "CJ", broadcast canal 1) : cartes.ino la reconnait par sa MAC (J1/J2).
 *
 * Boutons (un fil vers GND, pull-up interne). Le bit = le role cote matrice :
 *   bit0 GAUCHE  bit1 TIR  bit2 DROITE  bit3 HAUT  bit4 BAS
 * Mapping a remplir dans BTN[]. Le SCAN serie affiche toute broche qui passe a GND
 * (pour trouver le cablage : appuyer sur chaque bouton, lire le moniteur).
 */
#include <Arduino.h>
#include <WiFi.h>
#include <esp_now.h>
#include <esp_wifi.h>
#include <string.h>

#define RADIO_CHANNEL 1
#define SEND_HZ       50
#define CMAGIC        0x434A      // "CJ" : IDENTIQUE dans cartes.ino
#define CVER          1

struct BtnMap { uint8_t gpio; uint8_t bit; const char *nom; };
BtnMap BTN[] = { {255, 0, "GAUCHE"}, {255, 2, "DROITE"}, {255, 3, "HAUT"}, {255, 4, "BAS"}, {255, 1, "TIR"} };
#define NB (sizeof(BTN) / sizeof(BTN[0]))
// Broches sures avec pull-up interne (ni flash, ni UART, ni BOOT=0)
const uint8_t SCAN[] = {0, 34, 35, 36, 39, 4, 5, 12, 13, 14, 15, 16, 17, 18, 19, 21, 22, 23, 25, 26, 27, 32, 33};

typedef struct __attribute__((packed)) { uint16_t magic; uint8_t ver; uint8_t buttons; uint32_t seq; } PadPacket;
static const uint8_t BCAST[6] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
uint32_t seq = 0;
uint32_t prevScan = 0;

void setup() {
  Serial.begin(115200); delay(200);
  for (uint8_t g : SCAN) pinMode(g, INPUT_PULLUP);
  WiFi.mode(WIFI_STA); WiFi.disconnect();
  esp_wifi_set_ps(WIFI_PS_NONE);
  esp_wifi_set_channel(RADIO_CHANNEL, WIFI_SECOND_CHAN_NONE);
  if (esp_now_init() != ESP_OK) { Serial.println("[ESP-NOW] init KO"); return; }
  esp_now_peer_info_t peer = {};
  memcpy(peer.peer_addr, BCAST, 6); peer.channel = RADIO_CHANNEL; peer.encrypt = false;
  esp_now_add_peer(&peer);
  Serial.printf("[MANETTE 5 BOUTONS] canal %d  MAC %s\n", RADIO_CHANNEL, WiFi.macAddress().c_str());
  for (uint8_t i = 0; i < NB; i++) Serial.printf("   GPIO%-3d -> bit%d -> %s\n", BTN[i].gpio, BTN[i].bit, BTN[i].nom);
}

void loop() {
  uint32_t sc = 0;
  for (uint8_t i = 0; i < sizeof SCAN; i++) if (!digitalRead(SCAN[i])) sc |= 1u << i;
  for (uint8_t i = 0; i < sizeof SCAN; i++)
    if ((sc ^ prevScan) & (1u << i)) Serial.printf("[SCAN] GPIO%d %s\n", SCAN[i], (sc >> i) & 1 ? "ENFONCE" : "relache");
  prevScan = sc;

  uint8_t b = 0;
  for (uint8_t i = 0; i < NB; i++) if (BTN[i].gpio < 40 && !digitalRead(BTN[i].gpio)) b |= 1 << BTN[i].bit;
  PadPacket p = {CMAGIC, CVER, b, ++seq};
  esp_now_send(BCAST, (uint8_t *)&p, sizeof p);   // etat complet a chaque trame
  delay(1000 / SEND_HZ);
}
