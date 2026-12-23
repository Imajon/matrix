// Bricode : mixeur video plein ecran SYNCHRONISE entre toutes les consoles a portee (ESP-NOW).
// Meme firmware sur toutes les consoles, aucun reglage : la console a la plus petite adresse MAC est
// le chef. Il diffuse l'etat (video, effet, auto, horloge) 2 fois par seconde et a chaque changement ;
// toutes les autres affichent la meme image au meme moment. Un bouton presse sur n'importe quelle
// console agit sur tout le groupe. Une console qui arrive se cale en < 1 s ; si le chef disparait,
// le suivant (MAC la plus petite) prend le relais au bout de 3 s.
// Cablage standard : ecran SCLK4 MOSI6 CS7 DC5 RST10 ; boutons G=2 D=1 SAUT=3 (INPUT_PULLUP).
// Videos : MJPEG 320x240 dans la partition "vid" (gen_video.py -> vid.bin, 0x100000).
//
//  G / D       : video precedente / suivante (coupe)
//  SAUT court  : effet suivant
//  SAUT long   : mode AUTO (coupes et effets au rythme, BPM) <-> manuel
#include <Adafruit_GFX.h>
#include <Adafruit_ST7789.h>
#include <JPEGDEC.h>
#include <SPI.h>
#include <WiFi.h>
#include <esp_now.h>
#include <esp_wifi.h>
#include <esp_mac.h>
#include "esp_partition.h"

#define BPM 120
#define FPS 12
#define W 320
#define LONG_MS 600
#define BL 2
#define BR 1
#define BJ 3
#define FX_N 7
#define MAXP 8
#define PEER_MS 3000            // une console muette plus de 3 s n'existe plus
#define BEACON_MS 500

static const char *FXN[FX_N] = {"normal", "negatif", "rouge", "vert", "bleu", "miroir", "flash"};

Adafruit_ST7789 tft(&SPI, 7, 5, 10);
JPEGDEC jpg;
static const uint32_t *V;               // vid.bin mappe en memoire
static uint32_t nClips;

// ---- etat partage (le chef decide, les autres suivent) ----
static uint8_t clip = 0, fx = 0;
static bool autoMix = false, beat = false;
static uint32_t clipStart = 0;          // horloge partagee au debut de la video
static int32_t offset = 0;              // horloge partagee = millis() + offset (0 pour le chef)
static inline uint32_t sNow() { return millis() + offset; }

#pragma pack(push, 1)
struct Pkt { uint8_t magic, type, clip, fx, autoMix, ev; uint32_t tNow, clipStart; };   // type 0 = etat, 1 = commande
#pragma pack(pop)

static const uint8_t BCAST[6] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
static uint8_t selfMac[6];
static struct { uint8_t mac[6]; uint32_t seen; } peers[MAXP];
static volatile bool rxFlag = false;
static QueueHandle_t evq;               // evenements boutons pour le chef (locaux ou recus par radio)
static Pkt rxPkt;
static uint32_t ovUntil = 0;

enum { EV_L = 1, EV_R = 2, EV_JS = 4, EV_JL = 8 };

static void notePeer(const uint8_t *mac) {
  int free = -1, i;
  for (i = 0; i < MAXP; i++) {
    if (!memcmp(peers[i].mac, mac, 6)) { peers[i].seen = millis(); return; }
    if (free < 0 && (!peers[i].seen || millis() - peers[i].seen > PEER_MS)) free = i;
  }
  if (free >= 0) { memcpy(peers[free].mac, mac, 6); peers[free].seen = millis(); }
}

static const uint8_t *chef() {          // plus petite MAC parmi moi + consoles vues recemment
  const uint8_t *m = selfMac;
  for (int i = 0; i < MAXP; i++)
    if (peers[i].seen && millis() - peers[i].seen <= PEER_MS && memcmp(peers[i].mac, m, 6) < 0) m = peers[i].mac;
  return m;
}
static bool isChef() { return chef() == selfMac; }
static int nConsoles() {
  int n = 1;
  for (int i = 0; i < MAXP; i++) if (peers[i].seen && millis() - peers[i].seen <= PEER_MS) n++;
  return n;
}

static void onRecv(const esp_now_recv_info_t *info, const uint8_t *d, int len) {
  if (len != sizeof(Pkt) || d[0] != 'M') return;
  Pkt p; memcpy(&p, d, sizeof p);
  notePeer(info->src_addr);
  if (p.type == 1) {                              // commande : envoyee 3 fois (pas d'accuse en diffusion), tNow = numero unique
    static uint32_t seen[8]; static uint8_t si;
    for (int i = 0; i < 8; i++) if (seen[i] == p.tNow) return;
    seen[si++ & 7] = p.tNow;
    uint8_t e = p.ev;
    if (isChef()) xQueueSend(evq, &e, 0);
  }
  else if (!isChef() && !memcmp(info->src_addr, chef(), 6)) { rxPkt = p; rxFlag = true; }
}

static void sendPkt(uint8_t type, uint8_t ev) {
  Pkt p = {'M', type, clip, fx, (uint8_t)autoMix, ev, sNow(), clipStart};
  esp_now_send(BCAST, (uint8_t *)&p, sizeof p);
}

static uint8_t poll() {
  static bool pl, pr, pj, jl;
  static uint32_t tj, tev;
  uint32_t now = millis();
  bool l = !digitalRead(BL), r = !digitalRead(BR), j = !digitalRead(BJ);
  uint8_t ev = 0;
  if (now - tev >= 40) {                          // anti-rebond
    if (l && !pl) ev |= EV_L;
    if (r && !pr) ev |= EV_R;
    if (j && !pj) { tj = now; jl = false; }
    if (j && !jl && now - tj >= LONG_MS) { jl = true; ev |= EV_JL; }
    if (!j && pj && !jl) ev |= EV_JS;
    if (l != pl || r != pr || j != pj) tev = now;
  }
  pl = l; pr = r; pj = j;
  return ev;
}

// Boutons lus toutes les 4 ms dans leur propre tache : le decodage JPEG (~65 ms) ne fait plus rater d'appui.
static void btnTask(void *) {
  for (;;) {
    uint8_t ev = poll();
    if (ev) {
      if (isChef()) xQueueSend(evq, &ev, 0);
      else {
        Pkt p = {'M', 1, 0, 0, 0, ev, esp_random() | 1, 0};
        for (int i = 0; i < 3; i++) { esp_now_send(BCAST, (uint8_t *)&p, sizeof p); vTaskDelay(pdMS_TO_TICKS(8)); }
      }
    }
    vTaskDelay(pdMS_TO_TICKS(4));
  }
}

static inline uint16_t fxp(uint16_t p) {
  switch (fx) {
    case 1: return ~p;
    case 2: return p & 0xF800;
    case 3: return p & 0x07E0;
    case 4: return p & 0x001F;
    case 6: return beat ? ((p >> 1) & 0x7BEF) + 0x7BEF : p;   // blanchit sur le temps
    default: return p;
  }
}

static int drawCb(JPEGDRAW *d) {
  int n = d->iWidth * d->iHeight, x = d->x;
  uint16_t *p = d->pPixels;
  if (fx == 5) {                                  // miroir : chaque ligne du bloc retournee, bloc symetrique
    for (int r = 0; r < d->iHeight; r++) {
      uint16_t *a = p + r * d->iWidth, *b = a + d->iWidth - 1;
      while (a < b) { uint16_t t = *a; *a++ = *b; *b-- = t; }
    }
    x = W - d->x - d->iWidth;
  } else if (fx) for (int i = 0; i < n; i++) p[i] = fxp(p[i]);
  tft.setAddrWindow(x, d->y, d->iWidth, d->iHeight);
  tft.writePixels(p, n);
  return 1;
}

static void drawFrame(uint32_t fIdx) {
  uint32_t first = V[3 + 2 * clip], count = V[4 + 2 * clip];
  const uint32_t *offs = V + 3 + 2 * nClips;
  uint32_t k = first + fIdx % count;
  tft.startWrite();
  jpg.openFLASH((const uint8_t *)V + offs[k], offs[k + 1] - offs[k], drawCb);
  jpg.setPixelType(RGB565_LITTLE_ENDIAN);
  jpg.decode(0, 0, 0);
  jpg.close();
  tft.endWrite();
  if (millis() < ovUntil) {                       // bandeau d'info quelques instants
    char s[32];
    snprintf(s, sizeof s, " %d/%d %s%s %c%d ", clip + 1, (int)nClips, FXN[fx], autoMix ? " AUTO" : "", isChef() ? 'C' : 'S', nConsoles());
    tft.setTextSize(2); tft.setTextColor(0xFFFF, 0); tft.setCursor(4, 4); tft.print(s);
  }
}

// ---- actions (executees par le chef seulement) ----
static void cut(int d) { clip = (clip + nClips + d) % nClips; clipStart = sNow(); ovUntil = millis() + 1200; }
static void apply(uint8_t ev) {
  if (ev & EV_L) cut(-1);
  if (ev & EV_R) cut(1);
  if (ev & EV_JS) { fx = (fx + 1) % FX_N; ovUntil = millis() + 1200; }
  if (ev & EV_JL) { autoMix = !autoMix; ovUntil = millis() + 1200; }
  sendPkt(0, 0);                                  // tout le monde est prevenu tout de suite
}

void setup() {
  Serial.begin(115200);
  pinMode(BL, INPUT_PULLUP); pinMode(BR, INPUT_PULLUP); pinMode(BJ, INPUT_PULLUP);
  SPI.begin(4, -1, 6, 7);
  tft.init(240, 320);
  tft.setRotation(1);
  tft.setSPISpeed(80000000);
  tft.fillScreen(0);
  const esp_partition_t *part = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, (esp_partition_subtype_t)0x40, "vid");
  esp_partition_mmap_handle_t h;
  if (!part || esp_partition_mmap(part, 0, part->size, ESP_PARTITION_MMAP_DATA, (const void **)&V, &h) != ESP_OK || V[0] != 0x31444956) {
    tft.setTextColor(0xF800); tft.setTextSize(2); tft.println("vid.bin absent : flasher 0x100000");
    while (1) delay(1000);
  }
  nClips = V[1];
  jpg.setMaxOutputSize(32);

  WiFi.mode(WIFI_STA);
  WiFi.disconnect();
  esp_wifi_set_channel(1, WIFI_SECOND_CHAN_NONE);
  esp_read_mac(selfMac, ESP_MAC_WIFI_STA);
  bool ok = esp_now_init() == ESP_OK;
  esp_now_peer_info_t pi = {};
  memcpy(pi.peer_addr, BCAST, 6);
  ok = ok && esp_now_add_peer(&pi) == ESP_OK && esp_now_register_recv_cb(onRecv) == ESP_OK;
  Serial.printf("ESP-NOW %s, MAC %02X:%02X:%02X:%02X:%02X:%02X\n", ok ? "ok" : "ECHEC", selfMac[0], selfMac[1], selfMac[2], selfMac[3], selfMac[4], selfMac[5]);
  clipStart = sNow();
  ovUntil = millis() + 1500;
  evq = xQueueCreate(8, 1);
  xTaskCreate(btnTask, "btn", 3072, NULL, 2, NULL);
}

void loop() {
  static uint32_t t0 = millis(), n = 0, lastBeacon = 0, lastB = 0;
  static int lastN = 0;
  uint32_t now = millis();

  if (rxFlag) {                                   // etat du chef : on s'aligne
    Pkt p = rxPkt; rxFlag = false;
    offset = (int32_t)(p.tNow - now);
    if (p.clip < nClips && (p.clip != clip || p.clipStart != clipStart)) ovUntil = now + 1200;
    if (p.fx != fx || (bool)p.autoMix != autoMix) ovUntil = now + 1200;
    clip = p.clip % nClips; fx = p.fx % FX_N; autoMix = p.autoMix; clipStart = p.clipStart;
  }
  uint8_t ev;
  while (xQueueReceive(evq, &ev, 0)) if (isChef()) apply(ev);
  if (isChef()) {
    offset = 0;
    uint32_t b = sNow() * BPM / 60000;
    if (autoMix && b != lastB && b % 4 == 0) { cut(1); fx = random(FX_N); sendPkt(0, 0); }
    lastB = b;
  }
  if (now - lastBeacon >= BEACON_MS) { lastBeacon = now; sendPkt(0, 0); }
  int nc = nConsoles();
  if (nc != lastN) { lastN = nc; ovUntil = now + 1200; Serial.printf("%d console(s), %s\n", nc, isChef() ? "chef" : "suiveuse"); }

  uint32_t s = sNow();
  beat = (s * BPM % 60000) < 9000;                // premiers 15 % du temps
  int32_t d = (int32_t)(s - clipStart);
  uint32_t fIdx = d < 0 ? 0 : (uint32_t)d * FPS / 1000;
  drawFrame(fIdx);
  if (++n % 50 == 0) { Serial.printf("%.1f img/s\n", 50000.0 / (millis() - t0)); t0 = millis(); }

  uint32_t target = clipStart + (fIdx + 1) * 1000 / FPS;     // prochaine image sur l'horloge partagee
  while ((int32_t)(sNow() - target) < 0) {        // boutons et reseau surveilles pendant l'attente
    if (rxFlag || uxQueueMessagesWaiting(evq) || millis() - lastBeacon >= BEACON_MS) break;
    delay(1);
  }
}
