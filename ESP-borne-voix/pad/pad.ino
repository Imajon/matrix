// BORNE VOIX - pad (ESP32 VROOM classique) : joystick 4 directions + 2 boutons + bouton PARLER + micro INMP441.
// Mêmes GPIO que J_manette pour le joystick et les 2 boutons. Envoie tout au serveur par WiFi.
// Carte : esp32:esp32:esp32. Bibliothèque : WebSockets (links2004).
//
// Contacts vers GND (pull-up interne). GPIO12 = broche de boot : ne pas appuyer sur le bouton A à l'allumage.
// Bouton PARLER = bouton supplémentaire GPIO27 -> GND (maintenu = on parle à l'IA).
// Micro INMP441 : VDD->3V3  GND->GND  SCK->GPIO26  WS->GPIO32  SD->GPIO33  L/R->GND
#include <WiFi.h>
#include <WebSocketsClient.h>
#include <ESP_I2S.h>

const char* WIFI_SSID = "TON_WIFI";
const char* WIFI_PASS = "TON_MOT_DE_PASSE";
const char* SERVEUR   = "192.168.1.25";            // IP du mini-serveur sur le même réseau
const int   PORT      = 8080;
const char* CHEMIN    = "/pad?k=A_REMPLIR";        // même TOKEN que sur le serveur

// bit envoyé au serveur : 0 gauche, 1 droite, 2 haut, 3 bas, 4 bouton A, 5 bouton B, 6 parler
// Directions inversées ? Échange les GPIO dans cette table.
const uint8_t BTN_GPIO[7] = {19, 21, 5, 18, 12, 13, 27};
const int GAIN_MICRO = 5;                          // INMP441 : monter si la voix est trop faible

I2SClass mic;
WebSocketsClient ws;

int canal = 0;       // 0 = gauche (L/R au GND), 1 = droit (L/R au 3V3) : détecté au démarrage
float dc = 0;        // décalage continu du micro, retiré du signal
bool parlait = false; // PARLER était déjà enfoncé au tour précédent

// Écoute les deux canaux 0,5 s et dit si le micro répond, et sur quel canal (donc selon le câblage de L/R).
// L'I2S démarre même sans micro branché : seul un signal qui varie prouve qu'il est là.
void testMicro() {
  static int32_t t[256];                           // 128 images (gauche, droite)
  int32_t mn[2] = {INT32_MAX, INT32_MAX}, mx[2] = {INT32_MIN, INT32_MIN};
  int64_t somme[2] = {0, 0};
  int total = 0;
  uint32_t chauffe = millis() + 500;               // l'INMP441 émet un pic au démarrage : on le jette
  while (millis() < chauffe) mic.readBytes((char*)t, sizeof(t));
  uint32_t fin = millis() + 500;
  while (millis() < fin) {
    size_t n = mic.readBytes((char*)t, sizeof(t)) / 8;
    for (size_t i = 0; i < n; i++) for (int c = 0; c < 2; c++) {
      int32_t v = t[2 * i + c] >> 8;               // 24 bits utiles
      mn[c] = min(mn[c], v); mx[c] = max(mx[c], v); somme[c] += v;
    }
    total += n;
  }
  if (total == 0) {
    Serial.println("MICRO ABSENT : aucune donnée I2S (vérifie SCK GPIO26 et WS GPIO32)");
    return;
  }
  int32_t ecart[2] = {mx[0] - mn[0], mx[1] - mn[1]};
  Serial.printf("Micro : %d images | gauche min %ld max %ld | droite min %ld max %ld\n", total,
                (long)mn[0], (long)mx[0], (long)mn[1], (long)mx[1]);
  canal = ecart[1] > ecart[0] ? 1 : 0;
  dc = (float)(somme[canal] / total);
  if (ecart[canal] < 50)
    Serial.printf("MICRO MUET : aucun signal (écart %ld). Vérifie SD GPIO33, VDD au 3V3, GND, SCK GPIO26, WS GPIO32.\n", (long)ecart[canal]);
  else
    Serial.printf("MICRO OK sur le canal %s (écart %ld)%s\n", canal ? "DROIT" : "GAUCHE", (long)ecart[canal],
                  canal ? " : L/R est au 3V3" : "");
}

// ---- MONITEUR : compteurs remis à zéro toutes les 5 s, affichés sur le port série ET envoyés au serveur (message [3, texte])
// pour que tout soit dans le même journal horodaté. Cherche : boucle lente, WiFi qui décroche, mémoire qui fond, envois lents.
struct { uint32_t boucles, maxBoucle, maxWs, maxEnvoi, envois, changements, deco; } st = {};
volatile uint8_t wifiRaison = 0; volatile uint32_t wifiDeco = 0;   // raison de la dernière coupure WiFi (voir esp_wifi_types.h : 2 AUTH_EXPIRE, 200 BEACON_TIMEOUT, 201 NO_AP_FOUND...)

void onWifi(arduino_event_id_t ev, arduino_event_info_t info) {
  if (ev == ARDUINO_EVENT_WIFI_STA_DISCONNECTED) { wifiRaison = info.wifi_sta_disconnected.reason; wifiDeco++; }
}

void moniteur() {
  static uint32_t t5 = 0;
  if (millis() - t5 < 5000) return;
  t5 = millis();
  char s[200];
  snprintf(s, sizeof(s), "MON %lus | %lu tours (max %lu us, ws.loop max %lu us, envoi max %lu us) | %lu envois %lu chgt | ws deco %lu | wifi deco %lu (raison %u) rssi %d | heap %u min %u",
           (unsigned long)(millis() / 1000), (unsigned long)st.boucles, (unsigned long)st.maxBoucle, (unsigned long)st.maxWs, (unsigned long)st.maxEnvoi,
           (unsigned long)st.envois, (unsigned long)st.changements, (unsigned long)st.deco, (unsigned long)wifiDeco, (unsigned)wifiRaison,
           WiFi.RSSI(), (unsigned)ESP.getFreeHeap(), (unsigned)ESP.getMinFreeHeap());
  Serial.println(s);
  if (ws.isConnected()) { uint8_t m[1 + 200] = {3}; size_t n = strlen(s); memcpy(m + 1, s, n); ws.sendBIN(m, 1 + n); }
  st.boucles = st.maxBoucle = st.maxWs = st.maxEnvoi = st.envois = st.changements = 0;   // st.deco (ws) cumulé : on garde le total
}

void onWs(WStype_t type, uint8_t*, size_t) {
  if (type == WStype_CONNECTED)    Serial.println("Serveur : connecté");
  if (type == WStype_DISCONNECTED) { st.deco++; Serial.printf("Serveur : déconnecté à %lus (nouvel essai...)\n", (unsigned long)(millis() / 1000)); }
}

void setup() {
  Serial.begin(115200);
  delay(300);
  Serial.println("\nPad borne voix");
  for (int i = 0; i < 7; i++) pinMode(BTN_GPIO[i], INPUT_PULLUP);
  mic.setPins(26, 32, -1, 33);                     // BCLK, WS, DOUT, DIN
  while (!mic.begin(I2S_MODE_STD, 16000, I2S_DATA_BIT_WIDTH_32BIT, I2S_SLOT_MODE_STEREO)) delay(100);   // on lit gauche ET droite
  Serial.println("I2S micro : démarré");
  testMicro();
  Serial.printf("WiFi : connexion à %s ", WIFI_SSID);
  WiFi.onEvent(onWifi);
  WiFi.setSleep(false);                            // pas d'économie d'énergie WiFi : elle ajoute des retards de 100-300 ms
  WiFi.begin(WIFI_SSID, WIFI_PASS);
  while (WiFi.status() != WL_CONNECTED) { delay(300); Serial.print("."); }
  Serial.print("\nWiFi OK, IP ");
  Serial.println(WiFi.localIP());
  Serial.printf("Serveur : %s:%d\n", SERVEUR, PORT);
  ws.begin(SERVEUR, PORT, CHEMIN);
  ws.onEvent(onWs);
  ws.setReconnectInterval(2000);
  ws.enableHeartbeat(15000, 3000, 2);
}

void loop() {
  uint32_t tTour = micros();
  ws.loop();
  st.maxWs = max(st.maxWs, (uint32_t)(micros() - tTour));
  uint8_t b = 0;
  for (int i = 0; i < 7; i++) if (!digitalRead(BTN_GPIO[i])) b |= 1 << i;

  static uint8_t dernier = 255;
  static uint32_t tEnvoi = 0;
  if (ws.isConnected() && (b != dernier || millis() - tEnvoi > 500)) {   // sur changement + toutes les 500 ms
    uint8_t m[2] = {1, b};
    uint32_t tE = micros();
    ws.sendBIN(m, 2);
    st.maxEnvoi = max(st.maxEnvoi, (uint32_t)(micros() - tE)); st.envois++;
    if (b != dernier) st.changements++;
    if (b != dernier) Serial.printf("Boutons : %d%d%d%d%d%d%d (parler, B, A, bas, haut, droite, gauche)\n",
                                    (b >> 6) & 1, (b >> 5) & 1, (b >> 4) & 1, (b >> 3) & 1, (b >> 2) & 1, (b >> 1) & 1, b & 1);
    dernier = b; tEnvoi = millis();
  }

  if ((b & 64) && ws.isConnected()) {              // PARLER maintenu : on envoie le micro
    static int32_t brut[512];                      // 256 images (gauche, droite)
    static uint8_t out[1 + 512];
    if (!parlait) {                                // début de parole : on jette l'audio périmé du tampon I2S
      for (int k = 0; k < 20; k++) {
        uint32_t t0 = micros();
        mic.readBytes((char*)brut, sizeof(brut));
        if (micros() - t0 > 8000) break;           // lecture lente = on est revenu au direct
      }
      dc = brut[2 * 255 + canal] >> 8;           // le décalage continu repart de la valeur actuelle
      parlait = true;
    }
    size_t n = mic.readBytes((char*)brut, sizeof(brut)) / 8;
    out[0] = 2;
    static int32_t pic = 0;
    static uint32_t tNiveau = 0;
    static size_t lus = 0;
    static int32_t rmn = INT32_MAX, rmx = INT32_MIN;   // valeurs brutes (24 bits) vues dans la fenêtre
    lus += n;
    for (size_t i = 0; i < n; i++) {
      int32_t s = brut[2 * i + canal] >> 8;        // 24 bits utiles, canal détecté au démarrage
      rmn = min(rmn, s); rmx = max(rmx, s);
      dc += (s - dc) / 256.0f;                     // retire le décalage continu
      int32_t v = (int32_t)(s - dc) / 64 * GAIN_MICRO;   // -> 16 bits
      v = constrain(v, -32768, 32767);
      pic = max(pic, abs(v));
      out[1 + 2 * i] = v & 0xFF;
      out[2 + 2 * i] = (v >> 8) & 0xFF;
    }
    if (n) ws.sendBIN(out, 1 + 2 * n);
    if (millis() - tNiveau > 500) {                // niveau de la voix envoyée, deux fois par seconde
      Serial.printf("Micro : pic %ld / 32767 | brut min %ld max %ld | %u échantillons\n",
                    (long)pic, (long)rmn, (long)rmx, (unsigned)lus);
      pic = 0; lus = 0; rmn = INT32_MAX; rmx = INT32_MIN; tNiveau = millis();
    }
  } else {
    parlait = false;
  }
  st.boucles++;
  st.maxBoucle = max(st.maxBoucle, (uint32_t)(micros() - tTour));
  moniteur();
}
