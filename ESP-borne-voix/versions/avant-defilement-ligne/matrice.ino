// BORNE VOIX - matrice 64x64 (ESP32-S3, carte SEENGREAT v2) : affiche les images du jeu envoyées par le serveur.
// Carte : esp32:esp32:esp32s3. Bibliothèques : WebSockets (links2004), ESP32 HUB75 MatrixPanel DMA.
//
// Tout ce qui est animation est dessiné ICI, dans une tâche d'affichage à 50 images/s, indépendante du réseau :
//  - accueil (pas encore de serveur) : formes molles en dégradé ; à la connexion elles se synchronisent, puis des
//    ondes vertes disent que le débit est bon ;
//  - calque vocal (parler / IA qui réfléchit / résultat) : le serveur n'envoie que des ordres (mode, volume, texte),
//    la matrice assombrit le jeu et dessine le cube, l'orbite et le texte sur un fond sombre.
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

const bool USB = true;                             // true = branchée en USB sur le serveur (Raspberry/PC) : pas de WiFi ; false = WiFi + WebSocket
const long BAUD = 2000000;                         // vitesse de la liaison USB (même valeur que MATRICE_BAUD côté serveur)
const bool AFFICHAGE = true;                       // false = dalle non pilotée (pour tester le réseau seul)
const uint8_t LUMINOSITE = 200;                    // 0..255
const float DEBIT_BON = 15;                        // images/s à partir desquelles le débit est jugé bon (le serveur en envoie 20)

MatrixPanel_I2S_DMA* matrix;
WebSocketsClient ws;
SemaphoreHandle_t mtx;                             // protège img et msg (écrits par le réseau, lus par l'affichage)
uint16_t img[64 * 64];                             // dernière image du jeu reçue
uint16_t fb[64 * 64];                              // jeu + calque vocal
uint16_t an[64 * 64];                              // animation d'accueil

// Dernier ordre du calque reçu du serveur : [2, mode, volume, durée (dixièmes de s, 0xFFFF = aucune) x2,
// drapeaux (bit 0 = jeu démarré, bit 1 = l'IA travaille),
// "statut\0texte"]
struct Msg {
  uint8_t mode = 0;                                // 0 rien, 1 on parle, 2 transcription, 3 retour de l'IA, 4 phrase entendue (défile)
  uint8_t vol = 0;
  uint16_t dur = 0xFFFF;
  uint8_t demarre = 0;                             // 1 = un bouton du jeu a été pressé : fin de l'animation de connexion
  uint8_t ia = 0;                                  // 1 = l'IA travaille : pastille en haut à droite (le jeu reste jouable)
  char statut[24] = "";
  char texte[512] = "";                            // lignes séparées par \n (4 visibles, le reste défile)
} msg;

bool wifiOk = false, wsOk = false;
bool accueil = true;                               // true = animation de connexion par-dessus le jeu, jusqu'au premier appui
bool bon = false;                                  // débit actuellement bon
int debit = 0;                                     // images/s reçues, mesuré toutes les 0,5 s
uint32_t nbMesure = 0, tMesure = 0;
uint32_t tConnecte = 0;                            // moment de la dernière connexion au serveur
float tBon = 0;                                    // durée pendant laquelle les ondes sont pleinement visibles (s)
uint32_t nbAff = 0;                                // images affichées (pour les mesures)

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

// ---------- Outils de dessin RGB565 ----------
inline uint16_t scale565(uint16_t c, uint32_t f) {            // f : 0..256
  return (((c >> 11) * f >> 8) << 11) | ((((c >> 5) & 63) * f >> 8) << 5) | ((c & 31) * f >> 8);
}
inline uint16_t mix565(uint16_t a, uint16_t b, uint32_t w) {  // w : 0..256 = poids de a
  return scale565(a, w) + scale565(b, 256 - w);
}
inline uint16_t c565(float r, float g, float b) {             // 0..255 -> RGB565
  return ((int)constrain(r, 0.0f, 255.0f) & 0xF8) << 8 | ((int)constrain(g, 0.0f, 255.0f) & 0xFC) << 3 | ((int)constrain(b, 0.0f, 255.0f) >> 3);
}
inline void lisser(float& x, float cible, float vitesse, float dt) { x += (cible - x) * (1 - expf(-vitesse * dt)); }

// Police 3x5 : 15 points par caractère (ligne par ligne).
const char* LETTRES = "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789.,!?'-:/ ";
const char* GLYPHES[] = {
  "010101111101101", "110101110101110", "011100100100011", "110101101101110", "111100110100111", "111100110100100",
  "011100101101011", "101101111101101", "111010010010111", "001001001101010", "101101110101101", "100100100100111",
  "101111111101101", "110101101101101", "010101101101010", "110101110100100", "010101101110011", "110101110101101",
  "011100010001110", "111010010010010", "101101101101111", "101101101101010", "101101111111101", "101101010101101",
  "101101010010010", "111001010100111",
  "111101101101111", "010110010010111", "110001010100111", "110001010001110", "101101111001001", "111100110001110",
  "011100111101111", "111001010010010", "111101111101111", "111101111001110",
  "000000000000010", "000000000010100", "010010010000010", "110001010000010", "010010000000000", "000000111000000",
  "000010000010000", "001001010100100", "000000000000000"};

int largeur(const char* s) { return 4 * (int)strlen(s) - 1; }

int tyMin = 0, tyMax = 64;                         // lignes de pixels où le texte peut s'écrire (défilement dans une fenêtre)
void texteBuf(uint16_t* f, int x, int y, const char* s, uint16_t c) {   // texte opaque, 4 px par caractère
  for (int k = 0; s[k]; k++) {
    const char* p = strchr(LETTRES, s[k]);
    if (!p || !s[k]) continue;
    const char* g = GLYPHES[p - LETTRES];
    for (int i = 0; i < 15; i++) {
      int px = x + 4 * k + i % 3, py = y + i / 3;
      if (g[i] == '1' && (unsigned)px < 64 && py >= tyMin && py < tyMax) f[py * 64 + px] = c;
    }
  }
}

// Cadence + adresse du serveur, petites et discrètes en bas de l'accueil.
void infosAccueil(uint16_t* f, float alpha) {
  char s[16];
  uint16_t gris = c565(130 * alpha, 130 * alpha, 150 * alpha);
  if (wsOk) {
    snprintf(s, sizeof(s), "%d IMG/S", debit);
    texteBuf(f, (64 - largeur(s)) / 2 + 1, 53, s, 0);
    texteBuf(f, (64 - largeur(s)) / 2, 52, s, gris);
  }
  const char* lien = USB ? "USB" : SERVEUR;
  texteBuf(f, (64 - largeur(lien)) / 2 + 1, 59, lien, 0);
  texteBuf(f, (64 - largeur(lien)) / 2, 58, lien, gris);
}

// ---------- Animation d'accueil ----------
// Hors connexion : 4 formes molles de couleurs différentes se baladent. Teinte de fond = étape atteinte :
// violet = pas de WiFi, orange = WiFi OK sans serveur. À la connexion les formes convergent en une seule, de même
// couleur, qui pulse en phase, avec un éclat quand la synchro est faite ; si le débit est bon, des ondes vertes en
// partent (plus vite = plus de débit).
uint16_t TEINTE[64 * 64];                          // [teinte 0..63][clarté 0..63] -> RGB565
uint8_t DIST[64 * 64];                             // distance au centre x2
uint8_t SIN8[256];

uint16_t hsv565(float h, float v) {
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
  return c565(r * 255, g * 255, b * 255);
}

void initAccueil() {
  for (int h = 0; h < 64; h++)
    for (int v = 0; v < 64; v++) TEINTE[h * 64 + v] = hsv565(h / 64.0f, powf(v / 63.0f, 0.85f));
  for (int y = 0; y < 64; y++)
    for (int x = 0; x < 64; x++) DIST[y * 64 + x] = min(255, (int)(2 * sqrtf((x - 31.5f) * (x - 31.5f) + (y - 31.5f) * (y - 31.5f))));
  for (int i = 0; i < 256; i++) SIN8[i] = (uint8_t)(127.5f + 127.5f * sinf(i * 6.2831853f / 256));
}

void rendreAccueil(float t, float dt) {
  static const float BL_A[4] = {20, 18, 22, 16}, BL_B[4] = {14, 20, 12, 22}, BL_X[4] = {0.9f, 1.3f, 0.7f, 1.1f},
                     BL_Y[4] = {1.1f, 0.8f, 1.4f, 0.6f}, BL_P[4] = {0, 1.7f, 3.1f, 4.6f}, BL_R[4] = {9, 8, 10, 7},
                     BL_F[4] = {2.1f, 2.7f, 1.8f, 3.3f};
  static float sync = 0, hueBase = 0.78f, amp = 0, phase = 0, eclat = 0;
  static bool eclate = false;

  sync = constrain(sync + (wsOk ? dt / 1.4f : -dt / 0.8f), 0.0f, 1.0f);
  float s = sync * sync * (3 - 2 * sync);          // même convergence douce à l'aller et au retour
  if (sync >= 1 && !eclate) { eclate = true; eclat = 1; }   // synchro terminée : un anneau part du centre
  if (sync < 0.5f) eclate = false;
  eclat = max(0.0f, eclat - dt / 0.9f);

  float cible = !wifiOk ? 0.78f : !wsOk ? 1.07f : bon ? 1.40f : 1.0f;   // violet -> orange -> vert (ou rouge si débit faible)
  lisser(hueBase, cible, 3, dt);
  bool ondes = wsOk && sync >= 1 && bon;
  amp = constrain(amp + (ondes ? dt / 0.8f : -dt / 0.4f), 0.0f, 1.0f);
  phase = fmodf(phase + (6 + debit * 0.3f) * 25.6f * dt, 256.0f);   // ondes : ~10 px de longueur, vitesse selon le débit
  tBon = (amp >= 1) ? tBon + dt : 0;

  float bx[4], by[4], r2[4], off[4];
  float commun = 10 + 2.5f * sinf(t * 3.2f);       // pulsation commune une fois synchronisées
  for (int k = 0; k < 4; k++) {
    float x = 32 + BL_A[k] * sinf(t * BL_X[k] + BL_P[k]), y = 32 + BL_B[k] * sinf(t * BL_Y[k] + BL_P[k] * 0.7f);
    bx[k] = x + (32 - x) * s;
    by[k] = y + (32 - y) * s;
    float propre = BL_R[k] * (1 + 0.18f * sinf(t * BL_F[k] + BL_P[k]));   // chacune pulse à son rythme...
    float r = propre + (commun - propre) * s;                              // ...puis toutes au même
    r2[k] = r * r;
    off[k] = (k - 1.5f) / 3.0f;
  }
  float ecart = 0.55f * (1 - s);                   // écart de teinte entre formes : disparaît à la synchro

  int i = 0;
  for (int y = 0; y < 64; y++) {
    for (int x = 0; x < 64; x++, i++) {
      float tot = 0, num = 0;
      for (int k = 0; k < 4; k++) {
        float dx = x - bx[k], dy = y - by[k], w = r2[k] / (dx * dx + dy * dy + 2);
        tot += w; num += w * off[k];
      }
      float v = tot / (tot + 1.0f) * 63, h = hueBase + ecart * num / tot;
      if (amp > 0) {
        float w = SIN8[(DIST[i] * 6 - (int)phase) & 255] / 255.0f;
        v = v * (1 - 0.5f * amp) + amp * w * 34;
        h += amp * 0.06f * w;
      }
      if (eclat > 0) {
        float e = 1 - fabsf(DIST[i] * 0.5f - (1 - eclat) * 46) / 5;
        if (e > 0) v += e * eclat * 36;
      }
      an[i] = TEINTE[(((int)((h - floorf(h)) * 64)) & 63) * 64 + constrain((int)v, 0, 63)];
    }
  }
}

// ---------- Calque vocal (dessiné sur le jeu) ----------
int clipY = 64;                                    // les halos ne descendent pas sur le panneau de texte

inline void ajoute(uint16_t* f, int x, int y, const int* c) {   // ajout saturé de c = {r5, g6, b5}
  if ((unsigned)x >= 64 || y < 0 || y >= clipY) return;
  uint16_t p = f[y * 64 + x];
  int r = min(31, (p >> 11) + c[0]), g = min(63, ((p >> 5) & 63) + c[1]), b = min(31, (p & 31) + c[2]);
  f[y * 64 + x] = (r << 11) | (g << 5) | b;
}

void coul(int* c, const float* rgb, float inten) {
  inten = max(0.0f, inten);
  c[0] = (int)(rgb[0] * inten * 31 / 255); c[1] = (int)(rgb[1] * inten * 63 / 255); c[2] = (int)(rgb[2] * inten * 31 / 255);
}

void contour(uint16_t* f, int cx, int cy, int h, const int* c) {
  if (h <= 0) { ajoute(f, cx, cy, c); return; }
  for (int i = -h; i <= h; i++) { ajoute(f, cx + i, cy - h, c); ajoute(f, cx + i, cy + h, c); }
  for (int i = -h + 1; i < h; i++) { ajoute(f, cx - h, cy + i, c); ajoute(f, cx + h, cy + i, c); }
}

void contourF(uint16_t* f, int cx, int cy, float hs, const float* rgb, float inten) {   // taille fractionnaire : mouvement fluide
  int h0 = (int)floorf(hs);
  float w = hs - h0;
  int c[3];
  coul(c, rgb, inten * (1 - w)); contour(f, cx, cy, h0, c);
  coul(c, rgb, inten * w);       contour(f, cx, cy, h0 + 1, c);
}

void plein(uint16_t* f, int cx, int cy, float hs, const float* rgb, float inten) {
  int h0 = (int)floorf(hs), c[3];
  coul(c, rgb, inten);
  for (int y = cy - h0; y <= cy + h0; y++)
    for (int x = cx - h0; x <= cx + h0; x++) ajoute(f, x, y, c);
  coul(c, rgb, inten * (hs - h0));
  contour(f, cx, cy, h0 + 1, c);
}

void calque(uint16_t* f, const Msg& m, float dt, uint32_t now) {
  static float dim = 0, panel = 0, lisse = 0, taille = 8, phase = 0, vit = 4, force = 1, orb = 0;
  static float rgb[3] = {0, 215, 245};
  static uint8_t modePrec = 0, modeAff = 1;
  static uint32_t tMode = 0, tTexte = 0;
  static char texPrec[sizeof(msg.texte)] = "";
  static float pastille = 0;
  const float VIOLET[3] = {165, 105, 255}, CYAN[3] = {0, 215, 245}, VERT[3] = {0, 215, 110}, ROUGE[3] = {255, 70, 70}, ORANGE[3] = {255, 160, 40};
  float ts = now / 1000.0f;

  if (m.mode != modePrec) { if (m.mode == 2) tMode = now; modePrec = m.mode; tTexte = now; }
  if (strcmp(m.texte, texPrec)) { strcpy(texPrec, m.texte); tTexte = now; }   // nouveau texte : le défilement repart du début
  if (m.mode) modeAff = m.mode;

  const float* cc = CYAN;
  if (modeAff == 2 || modeAff == 4) cc = VIOLET;
  else if (modeAff == 3) cc = !strcmp(m.statut, "OK") ? VERT : !strncmp(m.statut, "ECHEC", 5) ? ROUGE : ORANGE;
  for (int k = 0; k < 3; k++) lisser(rgb[k], cc[k], 6, dt);

  lisser(dim, m.mode ? 1.0f : 0.0f, 7, dt);
  lisser(panel, m.mode >= 2 ? 1.0f : 0.0f, 5, dt);
  lisser(orb, m.mode == 2 ? 1.0f : 0.0f, 5, dt);
  lisser(force, modeAff == 1 ? 1.0f : modeAff == 2 ? 0.75f : 0.8f, 5, dt);
  float v = m.mode == 1 ? m.vol / 255.0f : 0.0f;   // volume de la voix : monte vite, redescend en douceur
  lisser(lisse, v, v > lisse ? 25 : 6, dt);
  float sv = sqrtf(lisse);
  float cibleTaille = taille, vTaille = 6;
  if (m.mode == 1)      { cibleTaille = 6 + 14 * sv + 1.2f * sinf(ts * 3); vTaille = 22; }   // le cube respire avec la voix
  else if (m.mode == 2) cibleTaille = 8 + 1.5f * sinf(ts * 2.5f);
  else if (m.mode >= 3) cibleTaille = 8;
  lisser(taille, cibleTaille, vTaille, dt);
  lisser(vit, m.mode == 1 ? 5 + 11 * sv : m.mode == 2 ? 4 : 6, 5, dt);
  phase = fmodf(phase + vit * dt, 14.0f);
  if (dim < 0.004f) dim = 0;
  if (panel < 0.004f) panel = 0;
  if (orb < 0.004f) orb = 0;

  int haut = 64 - (int)(32 * panel + 0.5f);        // haut du panneau de texte (il monte depuis le bas)
  clipY = haut;

  if (dim > 0) {                                   // le jeu s'assombrit ; le panneau est presque noir
    uint32_t f1 = (uint32_t)(256 * (1 - 0.75f * dim)), f2 = (uint32_t)(f1 * (1 - 0.9f * panel));
    for (int y = 0; y < 64; y++) {
      uint32_t ff = y >= haut ? f2 : f1;
      for (int x = 0; x < 64; x++) f[y * 64 + x] = scale565(f[y * 64 + x], ff);
    }
  }

  float cy = 32 - 16 * panel;                      // le cube monte quand le panneau arrive
  int icy = (int)(cy + 0.5f);
  float in = force * dim;
  if (dim > 0.02f) {
    float hs = taille / 2;
    plein(f, 32, icy, hs, rgb, 0.50f * in);
    plein(f, 32, icy, hs / 2, rgb, 0.28f * in);    // cœur un peu plus clair
    for (int k = 0; k < 4; k++) {                  // halos qui naissent du cube et s'estompent
      float r = fmodf(phase + k * 3.5f, 14.0f), fa = (1 - r / 14) * (1 - r / 14);
      float h = (taille + r * 3) / 2;
      contourF(f, 32, icy, h, rgb, 0.60f * fa * in);
      contourF(f, 32, icy, h + 0.5f, rgb, 0.35f * fa * in);
    }
  }
  if (orb > 0.02f) {                               // comète qui tourne autour du cube : l'IA travaille
    int c[3];
    float R = 18 - 6 * panel;
    for (int k = 0; k < 16; k++) {
      float a = ts * 3.4f - k * 0.2f, fa = powf(1 - k / 16.0f, 1.5f);
      int x = 32 + (int)lroundf(R * cosf(a)), y = icy + (int)lroundf(R * sinf(a));
      static const float G[4] = {1.0f, 0.7f, 0.7f, 0.5f};
      for (int j = 0; j < 4; j++) {
        coul(c, rgb, 0.8f * fa * G[j] * orb);
        ajoute(f, x + (j & 1), y + (j >> 1), c);
      }
    }
  }

  clipY = 64;
  if (panel > 0.05f) {                             // texte lisible sur le fond sombre
    char s[40];
    uint16_t clair = c565(235 * panel, 235 * panel, 245 * panel);
    if (modeAff == 2) {
      snprintf(s, sizeof(s), "%.1f S", (now - tMode) / 1000.0f);
      texteBuf(f, (65 - largeur(s) - 1) / 2, haut + 2, s, c565(170 * panel, 150 * panel, 235 * panel));
    } else if (m.dur == 0xFFFF) {
      snprintf(s, sizeof(s), "%s", m.statut);
      texteBuf(f, (65 - largeur(s) - 1) / 2, haut + 2, s, c565(rgb[0] * panel, rgb[1] * panel, rgb[2] * panel));
    } else {
      snprintf(s, sizeof(s), "%s %.1f S", m.statut, m.dur / 10.0f);
      texteBuf(f, (65 - largeur(s) - 1) / 2, haut + 2, s, c565(rgb[0] * panel, rgb[1] * panel, rgb[2] * panel));
    }
    int ls[32], n = 0;                             // début de chaque ligne du texte
    const char* t = m.texte;
    if (t[0]) ls[n++] = 0;
    for (int k = 0; t[k] && n < 32; k++)
      if (t[k] == '\n') ls[n++] = k + 1;
    // fenêtre de 4 lignes ; au-delà, pause 1,2 s puis défilement (8 px/s) jusqu'à la dernière ligne (le serveur compte la même durée)
    float off = n > 4 ? constrain((now - tTexte) / 1000.0f - 1.2f, 0.0f, 1e6f) * 8 : 0;
    off = min(off, 6.0f * (n > 4 ? n - 4 : 0));
    int y0 = haut + 9;
    tyMin = y0; tyMax = min(64, y0 + 24);
    for (int i = 0; i < n; i++) {
      char ln[20];
      int len = 0;
      while (t[ls[i] + len] && t[ls[i] + len] != '\n' && len < 19) len++;
      memcpy(ln, t + ls[i], len); ln[len] = 0;
      texteBuf(f, (65 - 4 * len) / 2, y0 + 6 * i - (int)off, ln, clair);
    }
    tyMin = 0; tyMax = 64;
  }

  // Pastille « l'IA travaille » en haut à droite : le jeu reste jouable pendant ce temps
  lisser(pastille, m.ia ? 1.0f : 0.0f, 8, dt);
  if (pastille < 0.004f) pastille = 0;
  if (pastille > 0.02f) {
    const int cx = 58, cy = 5;
    for (int y = -3; y <= 3; y++)
      for (int x = -3; x <= 3; x++) {
        float d = sqrtf((float)(x * x + y * y));
        if (d > 3.4f) continue;
        float a = pastille;
        f[(cy + y) * 64 + cx + x] = d > 2.3f ? c565(165 * a, 105 * a, 255 * a) : c565(30 * a, 15 * a, 60 * a);   // anneau violet, centre sombre
      }
    float ang = ts * 6.0f;                         // petit point clair qui tourne dans la pastille
    f[(cy + (int)lroundf(1.5f * sinf(ang))) * 64 + cx + (int)lroundf(1.5f * cosf(ang))] = c565(235 * pastille, 220 * pastille, 255 * pastille);
  }
}

// ---------- Tâche d'affichage : 50 images/s, jamais bloquée par le réseau ----------
void tacheAffichage(void*) {
  static Msg m;
  float mixA = 1;                                  // part d'accueil visible (fondu enchaîné avec le jeu)
  uint32_t prec = millis();
  TickType_t dernier = xTaskGetTickCount();
  for (;;) {
    uint32_t now = millis();
    float dt = constrain((now - prec) / 1000.0f, 0.001f, 0.1f);
    prec = now;
    xSemaphoreTake(mtx, portMAX_DELAY);
    m = msg;
    memcpy(fb, img, sizeof(fb));
    xSemaphoreGive(mtx);

    mixA = accueil ? min(1.0f, mixA + dt / 0.4f) : max(0.0f, mixA - dt / 0.7f);
    if (mixA > 0) {
      rendreAccueil(now / 1000.0f, dt);
      if (accueil && wsOk && m.demarre) accueil = false;   // premier appui sur le jeu : fondu vers le jeu
    }
    calque(fb, m, dt, now);

    uint16_t* out = fb;
    if (mixA >= 1) out = an;
    else if (mixA > 0) {
      uint32_t w = (uint32_t)(mixA * 256);
      for (int i = 0; i < 64 * 64; i++) fb[i] = mix565(an[i], fb[i], w);
    }
    if (mixA > 0) infosAccueil(out, mixA);

    matrix->drawRGBBitmap(0, 0, out, 64, 64);
    matrix->flipDMABuffer();
    nbAff++;
    vTaskDelayUntil(&dernier, pdMS_TO_TICKS(20));
  }
}

// ---------- Réseau ----------
uint32_t nbImages = 0, octets = 0, usDecode = 0;   // mesures affichées toutes les 2 s

void onWs(WStype_t type, uint8_t* data, size_t len) {
  switch (type) {
    case WStype_CONNECTED:
      Serial.println("Serveur : connecté ; animation de connexion jusqu'au premier appui sur le jeu");
      tConnecte = millis();
      wsOk = accueil = true; bon = false; debit = 0; nbMesure = 0; tMesure = tConnecte;
      break;
    case WStype_DISCONNECTED:
      if (USB) Serial.println("Serveur USB : plus rien reçu depuis 2 s - en attente...");
      else Serial.printf("Serveur : déconnecté après %lu s (WiFi %s, signal %d dBm, mémoire libre %u Ko, plus gros bloc %u Ko) - nouvel essai...\n",
                    (millis() - tConnecte) / 1000, WiFi.status() == WL_CONNECTED ? "OK" : "PERDU", WiFi.RSSI(),
                    (unsigned)(ESP.getFreeHeap() / 1024), (unsigned)(ESP.getMaxAllocHeap() / 1024));
      wsOk = false; accueil = true; bon = false;
      xSemaphoreTake(mtx, portMAX_DELAY); msg = Msg(); xSemaphoreGive(mtx);
      break;
    case WStype_BIN: {
      // Message = 1 octet de type + données. Type 0 : image brute (8192 octets). Type 1 : suites compressées
      // [nombre (1 octet), couleur RGB565 (2 octets)] : une image de jeu fait en général moins de 2 Ko.
      // Type 2 : ordre du calque vocal (voir Msg).
      if (len >= 6 && data[0] == 2) {
        xSemaphoreTake(mtx, portMAX_DELAY);
        msg.mode = data[1]; msg.vol = data[2]; msg.dur = data[3] | (data[4] << 8); msg.demarre = data[5] & 1; msg.ia = (data[5] >> 1) & 1;
        size_t n = len - 6, z = 0;
        while (z < n && data[6 + z]) z++;          // le statut s'arrête au premier \0, le texte suit
        size_t a = min(z, sizeof(msg.statut) - 1);
        memcpy(msg.statut, data + 6, a); msg.statut[a] = 0;
        size_t b = z + 1 < n ? min(n - z - 1, sizeof(msg.texte) - 1) : 0;
        if (b) memcpy(msg.texte, data + 6 + z + 1, b);
        msg.texte[b] = 0;
        xSemaphoreGive(mtx);
        break;
      }
      uint32_t t1 = micros();
      uint32_t p = 0;
      xSemaphoreTake(mtx, portMAX_DELAY);
      if (len == 1 + sizeof(img) && data[0] == 0) {
        memcpy(img, data + 1, sizeof(img));        // data peut être non aligné
        p = 64 * 64;
      } else if (len >= 4 && data[0] == 1) {
        for (size_t i = 1; i + 2 < len && p < 64 * 64; i += 3) {
          uint16_t c = data[i + 1] | (data[i + 2] << 8);
          for (uint8_t k = 0; k < data[i] && p < 64 * 64; k++) img[p++] = c;
        }
      }
      xSemaphoreGive(mtx);
      if (p != 64 * 64) {
        Serial.printf("Image invalide : %u octets, type %u\n", (unsigned)len, len ? data[0] : 255);
        break;
      }
      nbMesure++; nbImages++; octets += len; usDecode += micros() - t1;
      break;
    }
    default: break;
  }
}

// Liaison USB : même messages que le WebSocket, encadrés [A5 5A, longueur (2 octets), données, somme des données].
// Un message invalide est ignoré et on se resynchronise sur le prochain A5 5A.
uint32_t tUsb = 0;                                 // dernier message valide reçu

void lireUsb() {
  static uint8_t b[4 + 8200 + 1];
  static size_t n = 0, total = 0;
  int dispo;
  while ((dispo = Serial.available()) > 0) {
    if (n < 4) {                                   // en-tête, octet par octet
      uint8_t c = Serial.read();
      if (n == 0 && c != 0xA5) continue;
      if (n == 1 && c != 0x5A) { n = (c == 0xA5) ? 1 : 0; continue; }
      b[n++] = c;
      if (n == 4) {
        total = 4 + (b[2] | (b[3] << 8)) + 1;
        if (total < 6 || total > sizeof(b)) n = 0;
      }
      continue;
    }
    n += Serial.read(b + n, min((size_t)dispo, total - n));
    if (n < total) continue;
    uint8_t somme = 0;
    for (size_t i = 4; i < total - 1; i++) somme += b[i];
    if (somme == b[total - 1]) { tUsb = millis(); onWs(WStype_BIN, b + 4, total - 5); }
    else Serial.println("USB : message corrompu, ignoré");
    n = 0;
  }
}

void suivi() {                                     // débit mesuré + statistiques
  uint32_t now = millis();
  if (wsOk && now - tMesure >= 500) {              // débit = images reçues par seconde
    debit = (int)(nbMesure * 1000.0f / (now - tMesure) + 0.5f);
    bon = debit >= DEBIT_BON;
    nbMesure = 0; tMesure = now;
  }
  static uint32_t tStats = 0;
  if (now - tStats >= (USB ? 10000 : 2000)) {      // même si aucune image n'arrive (en USB : plus rare, le serveur recopie ces lignes dans son journal)
    uint32_t n = nbImages ? nbImages : 1;
    Serial.printf("stats : %u images reçues (%.1f/s), %u octets/image, décodage %u us | affichage %.1f/s | mémoire libre %u Ko\n",
                  (unsigned)nbImages, nbImages * 1000.0 / (now - tStats), (unsigned)(octets / n), (unsigned)(usDecode / n),
                  nbAff * 1000.0 / (now - tStats), (unsigned)(ESP.getFreeHeap() / 1024));
    nbImages = octets = usDecode = nbAff = 0;
    tStats = now;
  }
}

// La lecture USB a sa propre tâche sur l'autre coeur (le WiFi, absent ici, l'occuperait) : la tâche d'affichage, plus
// prioritaire, monopolise le coeur de loop() pendant l'animation, et le tampon série (16 Ko) débordait : images corrompues.
void tacheUsb(void*) {
  for (;;) {
    lireUsb();
    uint32_t now = millis();
    bool vivant = tUsb && now - tUsb < 2000;       // le serveur renvoie au moins un message par seconde
    if (vivant && !wsOk) onWs(WStype_CONNECTED, nullptr, 0);
    else if (!vivant && wsOk) onWs(WStype_DISCONNECTED, nullptr, 0);
    suivi();
    vTaskDelay(1);
  }
}

void setup() {
  if (USB) Serial.setRxBufferSize(16384);         // une image brute fait 8 Ko : le tampon doit tenir pendant que loop() est occupée
  Serial.begin(USB ? BAUD : 115200);
  delay(300);
  Serial.println("\nMatrice borne voix");
  Serial.printf("Dernier démarrage : %s\n", raisonReset());
  mtx = xSemaphoreCreateMutex();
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
    initAccueil();
    // Tâche d'affichage sur le même coeur que loop() mais prioritaire : même quand le WiFi bloque loop() pendant une
    // tentative de connexion au serveur, l'animation continue sans à-coup.
    xTaskCreatePinnedToCore(tacheAffichage, "affichage", 8192, NULL, 2, NULL, 1);
  }

  if (USB) {                                       // pas de WiFi : le serveur est au bout du câble
    wifiOk = true;
    xTaskCreatePinnedToCore(tacheUsb, "usb", 6144, NULL, 3, NULL, 0);
    return;
  }
  Serial.printf("WiFi : connexion à %s ", WIFI_SSID);
  WiFi.mode(WIFI_STA);
  WiFi.setSleep(false);                            // sans ça le WiFi s'endort entre deux balises : coupures et lenteurs
  WiFi.onEvent([](arduino_event_id_t e, arduino_event_info_t info) {
    if (e == ARDUINO_EVENT_WIFI_STA_DISCONNECTED) Serial.printf("WiFi perdu (raison %d)\n", info.wifi_sta_disconnected.reason);
  });
  WiFi.begin(WIFI_SSID, WIFI_PASS);
  while (WiFi.status() != WL_CONNECTED) { delay(300); Serial.print("."); }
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
  if (USB) { delay(1000); return; }                // tout se passe dans tacheUsb()
  ws.loop();
  suivi();
}

