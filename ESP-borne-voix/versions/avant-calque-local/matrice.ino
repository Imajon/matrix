// BORNE VOIX - matrice 64x64 (ESP32-S3, carte SEENGREAT v2) : affiche les images envoyées par le serveur.
// Carte : esp32:esp32:esp32s3. Bibliothèques : WebSockets (links2004), ESP32 HUB75 MatrixPanel DMA.
#include <WiFi.h>
#include <esp_wifi.h>
#include <driver/gpio.h>
#include <WebSocketsClient.h>
#include <ESP32-HUB75-MatrixPanel-I2S-DMA.h>

const char* WIFI_SSID = "TON_WIFI";
const char* WIFI_PASS = "TON_MOT_DE_PASSE";
const char* SERVEUR   = "192.168.1.25";            // IP du mini-serveur sur le même réseau
const int   PORT      = 8080;
const char* CHEMIN    = "/matrice?k=A_REMPLIR";    // même TOKEN que sur le serveur

MatrixPanel_I2S_DMA* matrix;
WebSocketsClient ws;
uint16_t img[64 * 64];                             // image RGB565 envoyée par le serveur

uint32_t tConnecte = 0;                            // moment de la dernière connexion au serveur

const char* raisonReset() {                        // pourquoi la carte a (re)démarré : BROWNOUT = alimentation trop faible
  switch (esp_reset_reason()) {
    case ESP_RST_POWERON:  return "mise sous tension";
    case ESP_RST_SW:       return "redémarrage logiciel";
    case ESP_RST_PANIC:    return "PLANTAGE du programme";
    case ESP_RST_INT_WDT:
    case ESP_RST_TASK_WDT:
    case ESP_RST_WDT:      return "chien de garde (programme bloqué)";
    case ESP_RST_BROWNOUT: return "BROWNOUT : chute de tension, alimentation insuffisante";
    default:               return "autre";
  }
}

const bool AFFICHAGE = true;                       // false = dalle non pilotée (pour tester le réseau seul)
const uint8_t LUMINOSITE = 200;                    // 0..255
const float DEBIT_BON = 15;                        // images/s à partir desquelles le débit est jugé bon (le serveur en envoie 20)

// ---------- Écran d'accueil (sans serveur, puis à la connexion) ----------
// Hors connexion : 4 formes molles de couleurs différentes se baladent. Teinte de fond = étape atteinte :
// violet = pas de WiFi, orange = WiFi OK sans serveur. À la connexion les formes convergent en une seule,
// de même couleur, qui pulse ; si le débit est bon, des ondes vertes en partent (plus vite = plus de débit)
// et le débit (images/s) s'affiche en chiffres. Quand c'est stable, le jeu prend la place.
bool wifiOk = false, wsOk = false;
bool accueil = true;                               // true = on dessine l'accueil, les images du jeu sont ignorées
bool bon = false;                                  // débit actuellement bon
int debit = 0;                                     // images/s reçues, mesuré toutes les 0,5 s
uint32_t nbMesure = 0, tMesure = 0;
float tBon = 0;                                    // durée pendant laquelle les ondes sont pleinement visibles (s)

uint16_t TEINTE[64 * 64];                          // [teinte 0..63][clarté 0..63] -> RGB565
uint8_t DIST[64 * 64];                             // distance au centre x2
uint8_t SIN8[256];

uint16_t hsv565(float h, float v) {                // saturation fixe 0,9 ; v plus fort = plus clair
  h -= floorf(h);
  float s = 0.95f - 0.35f * v * v * v;             // le cœur des formes blanchit un peu
  int i = (int)(h * 6);
  float f = h * 6 - i, p = v * (1 - s), q = v * (1 - f * s), t = v * (1 - (1 - f) * s), r, g, b;
  switch (i % 6) {
    case 0: r = v; g = t; b = p; break;
    case 1: r = q; g = v; b = p; break;
    case 2: r = p; g = v; b = t; break;
    case 3: r = p; g = q; b = v; break;
    case 4: r = t; g = p; b = v; break;
    default: r = v; g = p; b = q;
  }
  return ((int)(r * 255) & 0xF8) << 8 | ((int)(g * 255) & 0xFC) << 3 | ((int)(b * 255) >> 3);
}

void initAccueil() {
  for (int h = 0; h < 64; h++)
    for (int v = 0; v < 64; v++) TEINTE[h * 64 + v] = hsv565(h / 64.0f, powf(v / 63.0f, 0.85f));
  for (int y = 0; y < 64; y++)
    for (int x = 0; x < 64; x++) DIST[y * 64 + x] = min(255, (int)(2 * sqrtf((x - 31.5f) * (x - 31.5f) + (y - 31.5f) * (y - 31.5f))));
  for (int i = 0; i < 256; i++) SIN8[i] = (uint8_t)(127.5f + 127.5f * sinf(i * 6.2831853f / 256));
}

// Police 3x5 (4 px par caractère), centrée sur la ligne y, grise avec ombre noire : 12 caractères tiennent dans 64 px.
void petit(const char* s, int y) {
  static const char* LETTRES = "0123456789.IMGS/";
  static const char* GLYPHES[] = {"111101101101111", "010110010010111", "110001010100111", "110001010001110",
                                  "101101111001001", "111100110001110", "011100111101111", "111001010010010",
                                  "111101111101111", "111001001010010", "000000000000010", "111010010010111",
                                  "101111111101101", "011100101101011", "011100010001110", "001001010100100"};
  int x0 = (64 - (4 * (int)strlen(s) - 1)) / 2;
  for (int pass = 0; pass < 2; pass++) {           // passe 0 : ombre décalée, passe 1 : texte
    uint16_t c = pass ? matrix->color565(130, 130, 150) : 0;
    for (int k = 0; s[k]; k++) {
      const char* p = strchr(LETTRES, s[k]);
      if (!p || !s[k]) continue;                   // espace ou caractère inconnu : on saute
      const char* g = GLYPHES[p - LETTRES];
      for (int i = 0; i < 15; i++)
        if (g[i] == '1') matrix->drawPixel(x0 + 4 * k + i % 3 + 1 - pass, y + i / 3 + 1 - pass, c);
    }
  }
}

void rendreAccueil() {
  if (!AFFICHAGE) return;
  static const float BL_A[4] = {20, 18, 22, 16}, BL_B[4] = {14, 20, 12, 22}, BL_X[4] = {0.9f, 1.3f, 0.7f, 1.1f},
                     BL_Y[4] = {1.1f, 0.8f, 1.4f, 0.6f}, BL_P[4] = {0, 1.7f, 3.1f, 4.6f}, BL_R[4] = {9, 8, 10, 7};
  static float sync = 0, hueBase = 0.78f, amp = 0, phase = 0;
  static uint32_t tPrec = millis();
  uint32_t now = millis();
  float t = now / 1000.0f, dt = (now - tPrec) / 1000.0f;
  tPrec = now;

  sync = constrain(sync + (wsOk ? 0.035f : -0.06f), 0.0f, 1.0f);
  float cible = !wifiOk ? 0.78f : !wsOk ? 1.07f : bon ? 1.40f : 1.0f;   // violet -> orange -> vert (ou rouge si débit faible)
  hueBase += (cible - hueBase) * 0.06f;
  bool ondes = wsOk && sync > 0.9f && bon;
  amp = constrain(amp + (ondes ? 0.03f : -0.06f), 0.0f, 1.0f);
  phase += (6 + debit * 0.3f) * 25.6f * dt;        // ondes : ~10 px de longueur, vitesse selon le débit
  tBon = (amp >= 1) ? tBon + dt : 0;

  float bx[4], by[4], r2[4], off[4];
  float pulse = 10 + 2.5f * sinf(t * 3.2f);
  for (int k = 0; k < 4; k++) {
    float x = 32 + BL_A[k] * sinf(t * BL_X[k] + BL_P[k]), y = 32 + BL_B[k] * sinf(t * BL_Y[k] + BL_P[k] * 0.7f);
    bx[k] = x + (32 - x) * sync;
    by[k] = y + (32 - y) * sync;
    float r = BL_R[k] + (pulse - BL_R[k]) * sync;      // à la synchro : même rayon, qui pulse pour tous
    r2[k] = r * r;
    off[k] = (k - 1.5f) / 3.0f;
  }
  float ecart = 0.55f * (1 - sync);                // écart de teinte entre formes : disparaît à la synchro

  int i = 0;
  for (int y = 0; y < 64; y++) {
    for (int x = 0; x < 64; x++, i++) {
      float tot = 0, num = 0;
      for (int k = 0; k < 4; k++) {
        float dx = x - bx[k], dy = y - by[k], s = r2[k] / (dx * dx + dy * dy + 2);
        tot += s; num += s * off[k];
      }
      float v = tot / (tot + 1.0f) * 63, h = hueBase + ecart * num / tot;
      if (amp > 0) {
        float w = SIN8[(DIST[i] * 6 - (int)phase) & 255] / 255.0f;
        v = v * (1 - 0.5f * amp) + amp * w * 34;
        h += amp * 0.06f * w;
      }
      img[i] = TEINTE[(((int)((h - floorf(h)) * 64)) & 63) * 64 + constrain((int)v, 0, 63)];
    }
  }
  matrix->drawRGBBitmap(0, 0, img, 64, 64);
  if (wsOk) {                                      // cadence, petite et discrète, en bas
    char s[16];
    snprintf(s, sizeof(s), "%d IMG/S", debit);
    petit(s, 52);
  }
  petit(SERVEUR, 58);                              // adresse du serveur visé
  matrix->flipDMABuffer();
}

uint32_t nbImages = 0, octets = 0, usDecode = 0, usDessin = 0, usFlip = 0;   // mesures affichées toutes les 2 s

void onWs(WStype_t type, uint8_t* data, size_t len) {
  switch (type) {
    case WStype_CONNECTED:
      Serial.println("Serveur : connecté");
      tConnecte = millis();
      wsOk = accueil = true; bon = false; debit = 0; nbMesure = 0; tMesure = tConnecte;
      break;
    case WStype_DISCONNECTED:
      Serial.printf("Serveur : déconnecté après %lu s (WiFi %s, signal %d dBm, mémoire libre %u Ko, plus gros bloc %u Ko) - nouvel essai...\n",
                    (millis() - tConnecte) / 1000, WiFi.status() == WL_CONNECTED ? "OK" : "PERDU", WiFi.RSSI(),
                    (unsigned)(ESP.getFreeHeap() / 1024), (unsigned)(ESP.getMaxAllocHeap() / 1024));
      wsOk = false; accueil = true; bon = false;
      break;
    case WStype_BIN: {
      // Message = 1 octet de type + données. Type 0 : image brute (8192 octets). Type 1 : suites compressées
      // [nombre (1 octet), couleur RGB565 (2 octets)] : une image de jeu fait en général moins de 2 Ko.
      uint32_t t1 = micros();
      uint32_t p = 0;
      if (len == 1 + sizeof(img) && data[0] == 0) {
        memcpy(img, data + 1, sizeof(img));        // data peut être non aligné
        p = 64 * 64;
      } else if (len >= 4 && data[0] == 1) {
        for (size_t i = 1; i + 2 < len && p < 64 * 64; i += 3) {
          uint16_t c = data[i + 1] | (data[i + 2] << 8);
          for (uint8_t k = 0; k < data[i] && p < 64 * 64; k++) img[p++] = c;
        }
      }
      if (p != 64 * 64) {
        Serial.printf("Image invalide : %u octets, type %u\n", (unsigned)len, len ? data[0] : 255);
        break;
      }
      uint32_t t2 = micros();
      nbMesure++;
      if (AFFICHAGE && !accueil) matrix->drawRGBBitmap(0, 0, img, 64, 64);   // pendant l'accueil, l'image est seulement comptée
      uint32_t t3 = micros();
      if (AFFICHAGE && !accueil) matrix->flipDMABuffer();
      uint32_t t4 = micros();
      nbImages++; octets += len; usDecode += t2 - t1; usDessin += t3 - t2; usFlip += t4 - t3;
      break;
    }
    default: break;
  }
}

void setup() {
  Serial.begin(115200);
  delay(300);
  Serial.println("\nMatrice borne voix");
  Serial.printf("Dernier démarrage : %s\n", raisonReset());
  HUB75_I2S_CFG cfg(64, 64, 1);
  cfg.gpio.r1 = 18; cfg.gpio.g1 = 8;  cfg.gpio.b1 = 17;   // brochage SEENGREAT v2 (obligatoire, sinon écran noir)
  cfg.gpio.r2 = 16; cfg.gpio.g2 = 1;  cfg.gpio.b2 = 15;
  cfg.gpio.a  = 7;  cfg.gpio.b  = 48; cfg.gpio.c  = 6;
  cfg.gpio.d  = 47; cfg.gpio.e  = 2;
  cfg.gpio.clk = 5; cfg.gpio.lat = 21; cfg.gpio.oe = 4;
  cfg.i2sspeed = HUB75_I2S_CFG::HZ_8M;
  cfg.double_buff = true;
  if (AFFICHAGE) {
    matrix = new MatrixPanel_I2S_DMA(cfg);
    matrix->begin();
    matrix->setBrightness8(LUMINOSITE);
    // Fronts moins raides sur les fils de la dalle : moins de bruit radio sur l'antenne WiFi voisine
    const uint8_t pinsDalle[] = {18, 8, 17, 16, 1, 15, 7, 48, 6, 47, 2, 5, 21, 4};
    for (uint8_t p : pinsDalle) gpio_set_drive_capability((gpio_num_t)p, GPIO_DRIVE_CAP_0);
  }

  initAccueil();
  Serial.printf("WiFi : connexion à %s ", WIFI_SSID);
  WiFi.mode(WIFI_STA);
  WiFi.setSleep(false);                            // sans ça le WiFi s'endort entre deux balises : coupures et lenteurs
  WiFi.onEvent([](arduino_event_id_t e, arduino_event_info_t info) {
    if (e == ARDUINO_EVENT_WIFI_STA_DISCONNECTED) Serial.printf("WiFi perdu (raison %d)\n", info.wifi_sta_disconnected.reason);
  });
  WiFi.begin(WIFI_SSID, WIFI_PASS);
  for (uint32_t n = 0; WiFi.status() != WL_CONNECTED; n++) {
    rendreAccueil();
    delay(33);
    if (n % 9 == 0) Serial.print(".");
  }
  wifiOk = true;
  Serial.print("\nWiFi OK, IP ");
  Serial.println(WiFi.localIP());
  esp_wifi_set_ps(WIFI_PS_NONE);                   // économie d'énergie coupée APRÈS la connexion (sinon elle peut être réactivée)
  wifi_ps_type_t ps; esp_wifi_get_ps(&ps);
  Serial.printf("WiFi : économie d'énergie %s, canal %d, signal %d dBm\n", ps == WIFI_PS_NONE ? "coupée" : "ACTIVE", WiFi.channel(), WiFi.RSSI());
  Serial.printf("Serveur : %s:%d\n", SERVEUR, PORT);

  ws.begin(SERVEUR, PORT, CHEMIN);
  ws.onEvent(onWs);
  ws.setReconnectInterval(2000);
  ws.enableHeartbeat(20000, 8000, 3);              // tolérant : un flux d'images chargé ne doit pas passer pour une panne
}

void loop() {
  ws.loop();
  uint32_t now = millis();
  if (wsOk && now - tMesure >= 500) {              // débit = images reçues par seconde
    debit = (int)(nbMesure * 1000.0f / (now - tMesure) + 0.5f);
    bon = debit >= DEBIT_BON;
    nbMesure = 0; tMesure = now;
  }
  if (accueil) {
    static uint32_t tAnim = 0;
    if (now - tAnim >= 33) {                       // ~30 images/s d'animation locale
      tAnim = now;
      rendreAccueil();
      if (wsOk && (tBon > 2.5f || now - tConnecte > 12000)) accueil = false;   // stable (ou trop long) : place au jeu
    }
  }
  static uint32_t tStats = 0;
  if (millis() - tStats >= 2000) {                 // toutes les 2 s, même si aucune image n'arrive
    uint32_t n = nbImages ? nbImages : 1;
    Serial.printf("2 s : %u images (%.1f/s), %u octets/image, décodage %u us, dessin %u ms, flip %u ms | mémoire libre %u Ko\n",
                  (unsigned)nbImages, nbImages * 1000.0 / (millis() - tStats), (unsigned)(octets / n),
                  (unsigned)(usDecode / n), (unsigned)(usDessin / n / 1000), (unsigned)(usFlip / n / 1000),
                  (unsigned)(ESP.getFreeHeap() / 1024));
    nbImages = octets = usDecode = usDessin = usFlip = 0;
    tStats = millis();
  }
}
