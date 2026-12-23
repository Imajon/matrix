/*
 * SPACE INVADERS — Manette (ESP32 #2)
 *
 * Lit 5 boutons (avant, arriere, haut, bas, tir) et envoie leur etat en
 * broadcast ESP-NOW, ~50 fois/seconde, vers le module matrice qui fait
 * tourner tout le jeu. Aucun appairage MAC requis : envoi en broadcast,
 * les deux ESP32 doivent juste etre sur le meme canal WiFi (par defaut,
 * canal 1 tant qu'aucun des deux n'est connecte a un routeur).
 */

#include <Arduino.h>
#include <WiFi.h>
#include <esp_now.h>

// ─── Brochage boutons (chaque bouton relie la broche a la masse) ────────────
#define PIN_FORWARD 13   // avant
#define PIN_BACK    12   // arriere
#define PIN_UP      14   // haut
#define PIN_DOWN    27   // bas
#define PIN_FIRE    26   // tir

// ─── Paquet envoye (doit rester identique a ControlPacket cote matrice) ─────
#pragma pack(push, 1)
struct ControlPacket {
    uint32_t seq;
    uint8_t forward, back, up, down, fire;   // 0/1
};
#pragma pack(pop)

ControlPacket pkt = {0};
uint8_t broadcastAddr[6] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};

void setup() {
    Serial.begin(115200);

    pinMode(PIN_FORWARD, INPUT_PULLUP);
    pinMode(PIN_BACK,    INPUT_PULLUP);
    pinMode(PIN_UP,      INPUT_PULLUP);
    pinMode(PIN_DOWN,    INPUT_PULLUP);
    pinMode(PIN_FIRE,    INPUT_PULLUP);

    WiFi.mode(WIFI_STA);
    WiFi.disconnect();   // pas de routeur : ESP-NOW seul sur le canal courant

    if (esp_now_init() != ESP_OK) {
        Serial.println("Erreur init ESP-NOW");
        while (true) delay(1000);
    }

    esp_now_peer_info_t peer = {};
    memcpy(peer.peer_addr, broadcastAddr, 6);
    peer.channel = 0;    // 0 = canal WiFi courant du module
    peer.encrypt = false;
    if (esp_now_add_peer(&peer) != ESP_OK) {
        Serial.println("Erreur ajout peer broadcast");
    }

    Serial.print("Manette prete. MAC de ce module: ");
    Serial.println(WiFi.macAddress());
}

void loop() {
    // Boutons cables a la masse -> lecture LOW = appuye, d'ou l'inversion
    pkt.seq++;
    pkt.forward = !digitalRead(PIN_FORWARD);
    pkt.back    = !digitalRead(PIN_BACK);
    pkt.up      = !digitalRead(PIN_UP);
    pkt.down    = !digitalRead(PIN_DOWN);
    pkt.fire    = !digitalRead(PIN_FIRE);

    esp_now_send(broadcastAddr, (uint8_t*)&pkt, sizeof(pkt));

    delay(20);   // ~50 Hz, largement suffisant pour des boutons
}
