/*
 * MATRICE EFFETS — recepteur HUB75, pilote sans fil par un autre ESP32
 * Version : 20  (voir CHANGELOG.md ; sauvegardes dans versions/)
 *
 * Cet ESP ne fait QUE deux choses : afficher un effet plein ecran sur une
 * matrice HUB75 (64x64 par defaut), et ecouter une manette deportee en
 * ESP-NOW (voir manette_capteurs.ino). La manette possede des boutons et des
 * capteurs resistifs :
 *
 *   - un bouton par effet : CARRE (LED parcourant des carres concentriques),
 *     ONDE (cercles concentriques depuis le centre), VERTICAL (bandes qui
 *     defilent) ;
 *   - un capteur resistif regle la VITESSE de l'animation ;
 *   - un capteur resistif regle la COULEUR (teinte de base) et, pour l'effet
 *     VERTICAL, l'epaisseur des bandes.
 *
 * Les effets CARRE et ONDE sont portes des sketches de la simulation
 * "matrix squares" (squares_64x64 et l'effet "Ondes" du simulateur).
 *
 * ── Pourquoi ESP-NOW ────────────────────────────────────────────────────────
 *   Trame 802.11 brute, sans box, sans association, sans pile IP : 2 a 5 ms
 *   d'un ESP a l'autre, une coupure se rattrape a la trame suivante. Comme
 *   l'effet est un ETAT (quel effet, quelle vitesse, quelle couleur) et non un
 *   flux d'evenements, on renvoie l'etat complet ~50 fois par seconde : une
 *   trame perdue est sans consequence, la suivante remet tout d'aplomb.
 *
 * ── Sans manette ────────────────────────────────────────────────────────────
 *   Si aucune manette n'est entendue, l'installation ne reste pas noire : les
 *   trois effets defilent tout seuls a vitesse et couleur moyennes (mode demo).
 *
 * Carte : ESP32-S3 + adaptateur Seengreat RGB Matrix Adapter Board (E).
 * Librairies : ESP32-HUB75-MatrixPanel-I2S-DMA (par mrfaptastic / ESP32-HUB75).
 */

#include <Arduino.h>
#include <ESP32-HUB75-MatrixPanel-I2S-DMA.h>
#include <math.h>
#include <string.h>

// RADIO_ENABLE 0 : on retire tout le WiFi/ESP-NOW (reception manette). L'ecran
// tourne alors en demo seule, la RAM DMA n'est plus disputee par la radio.
// Repasser a 1 pour reactiver la manette. C'est le SEUL reglage a toucher.
#define RADIO_ENABLE 1

#if RADIO_ENABLE
#include <WiFi.h>
#include <esp_now.h>
#include <esp_wifi.h>
#endif
#include "visage.h"          // silhouette de profil (bitmap 64x64) pour l'effet VISAGE
#include "bird_frames.h"     // 80 frames 64x64 (silhouette 1 bit) pour l'effet OISEAU
#include "logo.h"            // logo 40 ANS eps (bitmap 64x64) pour l'effet LOGO (demo)

// ═══════════════════════════════════════════════════════════════════════════
//  REGLAGES
// ═══════════════════════════════════════════════════════════════════════════
#define SEENGREAT_VERSION 2      // revision de l'adaptateur Seengreat : 1 ou 2
#define GLOBAL_BRIGHTNESS 200     // 0..255
#define MIN_REFRESH_HZ    100
#define COLOR_DEPTH_BITS  6
#define I2S_FAST          false

// Sens d'affichage : selon le montage des panneaux, retourner l'image.
#define FLIP_X false             // miroir gauche/droite
#define FLIP_Y false             // miroir haut/bas

// ─── Radio ───────────────────────────────────────────────────────────────────
#define RADIO_CHANNEL      1     // DOIT etre identique dans manette_capteurs.ino
#define REMOTE_TIMEOUT_MS  400   // au-dela, la manette est declaree perdue

// ─── Mode demo (aucune manette) ──────────────────────────────────────────────
#define DEMO_CYCLE_MS      180000 // duree d'un effet avant de passer au suivant (3 min)
#define DEMO_SPEED         150   // vitesse « capteur » simulee (0..255)
#define DEMO_COLOR_DRIFT   true  // la teinte de base derive lentement en demo
#define DEMO_LOGO_PERIOD_MS 120000 // le logo revient environ toutes les 2 min...
#define DEMO_LOGO_MS        8000    // ...et reste affiche ce temps (8 s), quel que
                                    // soit l'effet en cours (il l'interrompt puis reprend)

// ─── Rendu ───────────────────────────────────────────────────────────────────
// Monochrome : tous les effets rendent en blanc teintable (adapte a une
// illustration de musique electronique). Le capteur couleur decale alors une
// teinte peu saturee (0 = blanc pur). Mettre false pour revenir a l'arc-en-ciel.
#define MONOCHROME  true
#define MONO_SAT    0            // 0 = BLANC pur (tous les effets monochromes par defaut) ; >0 = teinte

#define LOG_SERIAL         true

// ─── Ruban LED WS2812 (cadre synchronise avec l'image) ────────────────────────
// Un cadre de 36 LED (9 par cote : GAUCHE / HAUT / DROITE / BAS) cable EN SERIE
// autour de la matrice. Les LED ne font pas un decor a part : elles REFLETENT les
// bords de l'image. A chaque frame on echantillonne les bandes de bord du
// framebuffer (deja rempli par l'effet) et on les projette sur les LED :
//   - un effet qui touche un bord (ONDE, VERTICAL, ZONES, POINTS...) allume les
//     LED de ce bord ; un effet centre (CARRE, BOULE) laisse le cadre sombre ;
//   - le SENS de l'effet se retrouve dans le cadre (une bande qui descend a
//     l'ecran descend sur les LED du bord).
// Pilote via RMT (FastLED), INDEPENDANT du I2S/DMA du HUB75 -> aucun conflit.
//   Cablage : DATA sur LED_STRIP_PIN (GPIO libre sur S3 : 9/10/11/12/13),
//   +5V et GND sur une ALIM DEDIEE (≈60 mA/LED en blanc plein), GND COMMUN avec
//   l'ESP. Une resistance ~330 Ω en serie sur la data fiabilise le signal.
#define LED_STRIP_ENABLE   1        // 0 = compiler sans le ruban (aucune dependance FastLED)
#define LED_STRIP_PIN      9        // GPIO data du ruban (libre : 9/10/11/12/13)
#define LED_PER_SIDE       9        // LED par cote (4 cotes -> 36 au total)
#define LED_STRIP_COUNT    (LED_PER_SIDE * 4)  // total en serie (cadre complet)
#define LED_STRIP_TYPE     WS2812B  // WS2812B / WS2811 / SK6812 ...
#define LED_STRIP_ORDER    GRB      // ordre des couleurs (GRB pour la plupart des WS2812)
#define LED_STRIP_BRIGHT   60       // luminosite max du ruban (0..255)
#define LED_EDGE_DEPTH     6        // profondeur d'echantillonnage depuis le bord (px)
#define LED_STRIP_GAIN     140      // gain de reactivite (0..255 : 128 = doux, 200 = vif)
// ─ Mapping du cablage EN SERIE (a ajuster apres un test visuel) ───────────────
// Cotes dans l'ORDRE ou le fil DATA les parcourt depuis le DIN, et si chaque
// cote est pris a l'ENVERS de son sens naturel. Sens naturel : GAUCHE/DROITE =
// haut->bas ; HAUT/BAS = gauche->droite. Defaut = boucle horaire depuis le coin
// haut-gauche : HAUT (g->d), DROITE (h->b), BAS (d->g, inverse), GAUCHE (b->h,
// inverse). Si un bord defile a l'envers, basculer son 0/1 dans LED_SIDE_REVERSE.
#define LED_SIDE_ORDER     { SIDE_TOP, SIDE_RIGHT, SIDE_BOTTOM, SIDE_LEFT }
#define LED_SIDE_REVERSE   {    0,        0,          1,          1      }
// ═══════════════════════════════════════════════════════════════════════════

// ─── Panneau ─────────────────────────────────────────────────────────────────
// PANEL_RES_X = largeur d'UN module (64 pour un 64x64). PANEL_CHAIN = nombre de
// modules chaines. Largeur totale = PANEL_RES_X * PANEL_CHAIN.
//   1 panneau 64x64          -> RES_X 64,  CHAIN 1  (cas actuel)
//   2 panneaux 64x64 chaines -> RES_X 64,  CHAIN 2  (128x64)
//   1 panneau 128x64         -> RES_X 128, CHAIN 1
#define PANEL_RES_X 64
#define PANEL_RES_Y 64
#define PANEL_CHAIN 1
#define PANEL_W (PANEL_RES_X * PANEL_CHAIN)
#define PANEL_H PANEL_RES_Y

MatrixPanel_I2S_DMA *matrix = nullptr;

// ─── Ruban WS2812 (globals) ───────────────────────────────────────────────────
#if LED_STRIP_ENABLE
#include <FastLED.h>
CRGB gStrip[LED_STRIP_COUNT];
#endif

// ─── Effets ──────────────────────────────────────────────────────────────────
// 7 effets, un par bouton de la manette. CARRE et ONDE sont portes de la
// simulation "matrix squares" ; VERTICAL en est la version lineaire verticale ;
// OSCILLO / SPECTRE / TUNNEL / STROBE sont des effets monochromes penses pour
// illustrer une musique electronique.
// Effets ACTIFS en premier (indices 0..EFF_ACTIVE-1), puis les reserves.
// L'ordre DOIT etre identique cote manette (l'index d'effet est transmis tel quel).
// CARRE retire de la rotation (garde en reserve, comme TUNNEL/STROBE).
// Les 6 versions de la fenetre sont des effets DISTINCTS dans la liste principale.
enum Effect { EFF_ONDE = 0, EFF_VERTICAL, EFF_OSCILLO, EFF_SPECTRE,
              EFF_ECLAIRS, EFF_ZONES, EFF_VISAGE, EFF_CIEL,
              EFF_VBLOCKS, EFF_POINTS,
              EFF_FEN_CONTOURS, EFF_FEN_NAPPES, EFF_FEN_GRILLE, EFF_FEN_THRESH,
              EFF_VIE, EFF_CUBE, EFF_LIGNE, EFF_CADRE, EFF_FORME,
              EFF_CARACT, EFF_MOTS,
              EFF_BOULE, EFF_QCARRES, EFF_OISEAU,
              EFF_CARRE, EFF_TUNNEL, EFF_STROBE, EFF_LOGO, EFF_COUNT };
const char *EFF_NAME[EFF_COUNT] = {
    "ONDE", "VERTICAL", "OSCILLO", "SPECTRE",
    "ECLAIRS", "ZONES", "VISAGE", "CIEL",
    "VCARRES", "POINTS",
    "CONTOURS", "NAPPES", "GRILLE", "THRESH",
    "VIE", "CUBE", "LIGNE", "CADRE", "FORME",
    "CARACT", "MOTS",
    "BOULE", "QCARRES", "OISEAU",
    "CARRE", "TUNNEL", "STROBE", "LOGO" };

// Effets en service (bouton SUIVANT + demo). CARRE/TUNNEL/STROBE restent codes
// mais hors service. DOIT etre identique cote manette.
#define EFF_ACTIVE 24

// Activation par effet : 1 = propose (rotation SUIVANT/PRECEDENT + demo), 0 =
// desactive. Mets 0 en face d'un effet pour le RETIRER sans toucher a l'ordre ni
// a EFF_ACTIVE. A GARDER IDENTIQUE cote manette. Les reserves (>= EFF_ACTIVE)
// restent a 0.
const uint8_t EFF_ON[EFF_COUNT] = {
//  ONDE VERT OSC  SPEC
      1,   1,   1,   0,
//  ECLR ZONE VISG CIEL
      1,   1,   0,   1,   // VISAGE retire de la rotation (0)
//  VCAR PTS
      1,   1,
//  CONT NAP  GRIL THR
      0,   1,   0,   1,
//  VIE  CUBE LIGN CADR FORM
      1,   1,   1,   1,   1,
//  CARACT MOTS
      1,     1,
//  BOULE QCARRES OISEAU
      1,     1,      1,
//  reserves : CARRE TUNNEL STROBE (toujours 0)
      0,      0,     0,
//  LOGO : hors rotation SUIVANT/PRECEDENT, insere par la demo uniquement
      0
};
// Effet actif suivant (dir=+1) ou precedent (dir=-1) en SAUTANT les desactives.
uint8_t nextEnabled(uint8_t cur, int dir) {
    for (int i = 0; i < EFF_ACTIVE; i++) {
        cur = (uint8_t)((cur + dir + EFF_ACTIVE) % EFF_ACTIVE);
        if (EFF_ON[cur]) return cur;
    }
    return cur;   // aucun effet actif -> on reste
}

// ─── HSV -> RGB ──────────────────────────────────────────────────────────────
// Teinte 0..255 (roue complete), saturation et valeur 0..255. Conversion en
// entiers, assez rapide pour la faire par pixel sans peser sur l'affichage.
void hsv(uint8_t h, uint8_t s, uint8_t v, uint8_t &r, uint8_t &g, uint8_t &b) {
    uint8_t region = h / 43;            // 6 secteurs de 43 (~256/6)
    uint8_t rem    = (h - region * 43) * 6;
    uint8_t p = (uint16_t)v * (255 - s) / 255;
    uint8_t q = (uint16_t)v * (255 - ((uint16_t)s * rem) / 255) / 255;
    uint8_t t = (uint16_t)v * (255 - ((uint16_t)s * (255 - rem)) / 255) / 255;
    switch (region) {
        case 0:  r = v; g = t; b = p; break;
        case 1:  r = q; g = v; b = p; break;
        case 2:  r = p; g = v; b = t; break;
        case 3:  r = p; g = q; b = v; break;
        case 4:  r = t; g = p; b = v; break;
        default: r = v; g = p; b = q; break;
    }
}

// Tampon d'image RGB : les effets dessinent dedans, puis present() l'envoie au
// panneau. C'est ce qui rend le glitch "decalage en X" possible (on relit les
// lignes deja dessinees pour les decaler), ce qu'un dessin direct au DMA ne
// permet pas.
uint8_t FBr[PANEL_W * PANEL_H];
uint8_t FBg[PANEL_W * PANEL_H];
uint8_t FBb[PANEL_W * PANEL_H];

// Rotation 90° HORAIRE optionnelle, par effet (panneau carre). Un effet la
// demande en mettant gRot=true le temps de son rendu ; putPixel fait tourner les
// coordonnees pour tout ce qu'il dessine (putV/putG/plot/ring... y passent tous).
bool gRot = false;

// Ecriture d'un pixel dans le tampon (avec rotation, sens d'affichage + clip).
inline void putPixel(int x, int y, uint8_t r, uint8_t g, uint8_t b) {
    if (gRot) { int nx = PANEL_W - 1 - y; y = x; x = nx; }   // 90° horaire (W==H)
#if FLIP_X
    x = PANEL_W - 1 - x;
#endif
#if FLIP_Y
    y = PANEL_H - 1 - y;
#endif
    if (x < 0 || x >= PANEL_W || y < 0 || y >= PANEL_H) return;
    int i = y * PANEL_W + x;
    FBr[i] = r; FBg[i] = g; FBb[i] = b;
}
inline void clearFB() {
    memset(FBr, 0, sizeof(FBr));
    memset(FBg, 0, sizeof(FBg));
    memset(FBb, 0, sizeof(FBb));
}

// ─── Table de sinus (pour le plasma ZONES) ───────────────────────────────────
int8_t sinLut[256];
void buildSinLut() { for (int i = 0; i < 256; i++) sinLut[i] = (int8_t)lroundf(127.0f * sinf(2.0f * PI * i / 256.0f)); }
inline int8_t sinL(int a) { return sinLut[(uint8_t)a]; }

// ─── Entrees fusionnees ──────────────────────────────────────────────────────
// Le rendu ne lit QUE ces variables : il ne sait pas si l'ordre vient de la
// manette ou du mode demo.
volatile uint8_t curEffect = EFF_ONDE;   // effet a afficher
uint8_t inSpeed   = 128;                  // 0..255 : vitesse d'animation (capteur A)
uint8_t inColor   = 96;                   // 0..255 : teinte / parametre (capteur B)
uint8_t inVariant = 0;                    // compteur de variante (bouton PIN5)
uint8_t inPot     = 128;                  // 0..255 : potentiometre (3e reglage effet)
bool    glitchOn  = false;                // surcouche glitch active (bouton dedie)
uint8_t glitchAmt = 0;                    // intensite des glitchs (potard quand actif)

// ─── Protocole ESP-NOW (copie conforme cote manette) ────────────────────────
// Toute modification ici doit etre reportee a l'identique dans
// manette_capteurs.ino AVEC increment de PROTO_VER : le recepteur rejette les
// versions qu'il ne connait pas, ce qui evite des ordres incoherents.
#define PROTO_MAGIC 0x4D45      // "EM" (Effets Matrice)
#define PROTO_VER   2

typedef struct __attribute__((packed)) {
    uint16_t magic;
    uint8_t  ver;
    uint8_t  variant;   // compteur de variante (bouton PIN5, +1 par appui)
    uint32_t seq;
    uint8_t  effect;    // 0..6 : effet courant (etat latche)
    uint8_t  buttons;   // bitmap des boutons enfonces (diagnostic)
    uint8_t  sensorA;   // capteur resistif -> vitesse (0..255)
    uint8_t  sensorB;   // capteur resistif -> couleur / parametre (0..255)
    uint8_t  flags;     // bit0 = capteurs valides, bit1 = potentiometre valide
    uint8_t  pot;       // potentiometre -> 3e reglage (0..255)
} CtrlPacket;

typedef struct __attribute__((packed)) {
    uint16_t magic;
    uint8_t  ver;
    uint8_t  kind;      // 1 = accuse de reception
} PongPacket;

portMUX_TYPE remoteMux = portMUX_INITIALIZER_UNLOCKED;
CtrlPacket   remotePkt;
uint32_t     remoteAtMs   = 0;
uint32_t     remoteSeq    = 0;
uint8_t      remoteMac[6] = {0};
bool         remoteMacNew = false;
bool         remotePeerOk = false;
bool         remoteSeen   = false;
bool         remoteLive   = false;
uint32_t     lastPongAt   = 0;

// Callback radio : execute dans la tache WiFi, PAS dans loop(). On y fait le
// minimum (verifier, recopier) et aucun appel graphique ni add_peer().
#if RADIO_ENABLE
#if ESP_ARDUINO_VERSION_MAJOR >= 3
void onRemoteRecv(const esp_now_recv_info_t *info, const uint8_t *data, int len) {
    const uint8_t *mac = info->src_addr;
#else
void onRemoteRecv(const uint8_t *mac, const uint8_t *data, int len) {
#endif
    if (len < (int)sizeof(CtrlPacket)) return;
    CtrlPacket p;
    memcpy(&p, data, sizeof(p));
    if (p.magic != PROTO_MAGIC || p.ver != PROTO_VER) return;

    portENTER_CRITICAL(&remoteMux);
    // L'air est un canal desordonne : on ne rejoue pas une trame plus ancienne.
    // (Un redemarrage de la manette, seq qui repart a 1, est rattrape par
    // l'ecart superieur a 1000.)
    if (p.seq > remoteSeq || (remoteSeq - p.seq) > 1000) {
        remoteSeq  = p.seq;
        remotePkt  = p;
        remoteAtMs = millis();
        if (memcmp(remoteMac, mac, 6) != 0) { memcpy(remoteMac, mac, 6); remoteMacNew = true; }
    }
    portEXIT_CRITICAL(&remoteMux);
}
#endif // RADIO_ENABLE (callback)

void remoteInit() {
#if RADIO_ENABLE
    // Station NON associee : la radio est active mais ne cherche aucun reseau.
    WiFi.mode(WIFI_STA);
    WiFi.disconnect();
    esp_wifi_set_ps(WIFI_PS_NONE);
    esp_wifi_set_channel(RADIO_CHANNEL, WIFI_SECOND_CHAN_NONE);
    Serial.print("[SANS FIL] MAC du recepteur : "); Serial.println(WiFi.macAddress());

    if (esp_now_init() != ESP_OK) {
        Serial.println("[SANS FIL] init ESP-NOW impossible - mode demo uniquement");
        return;
    }
    esp_now_register_recv_cb(onRemoteRecv);
    Serial.printf("[SANS FIL] a l'ecoute sur le canal %d (appairage automatique)\n", RADIO_CHANNEL);
#else
    Serial.println("[SANS FIL] radio desactivee (RADIO_ENABLE 0) - demo uniquement");
#endif
}

// Accuse de reception periodique : sert a allumer la LED « lien etabli » de la
// manette. Deux trames par seconde, indolore pour la radio.
void remotePong() {
#if RADIO_ENABLE
    if (!remotePeerOk) return;
    PongPacket p = { PROTO_MAGIC, PROTO_VER, 1 };
    esp_now_send(remoteMac, (uint8_t *)&p, sizeof(p));
#endif
}

// Fusion des entrees : une fois par image. Recupere la derniere trame, gere
// l'appairage (dans loop, jamais dans le callback) et bascule en demo si la
// manette se tait.
void mergeInputs() {
    CtrlPacket p;
    uint32_t at;
    bool macNew;
    portENTER_CRITICAL(&remoteMux);
    p = remotePkt; at = remoteAtMs; macNew = remoteMacNew; remoteMacNew = false;
    portEXIT_CRITICAL(&remoteMux);

    // Appairage : le premier emetteur valide entendu devient LA manette.
#if RADIO_ENABLE
    if (macNew) {
        esp_now_peer_info_t peer = {};
        memcpy(peer.peer_addr, remoteMac, 6);
        peer.channel = RADIO_CHANNEL;
        peer.encrypt = false;
        esp_now_del_peer(remoteMac);
        remotePeerOk = (esp_now_add_peer(&peer) == ESP_OK);
        Serial.printf("[SANS FIL] manette %02X:%02X:%02X:%02X:%02X:%02X %s\n",
                      remoteMac[0], remoteMac[1], remoteMac[2],
                      remoteMac[3], remoteMac[4], remoteMac[5],
                      remotePeerOk ? "appairee" : "non appairee");
    }
#else
    (void)macNew;
#endif

    bool wasLive = remoteLive;
    remoteLive = remoteSeen && (millis() - at) < REMOTE_TIMEOUT_MS;
    if (!remoteSeen && at != 0) {
        remoteSeen = true;
        remoteLive = true;
        if (LOG_SERIAL) Serial.println("[SANS FIL] manette en ligne");
    }
    if (wasLive && !remoteLive && LOG_SERIAL) Serial.println("[SANS FIL] manette perdue -> demo");

    if (remoteLive) {
        // EFF_ON = source unique de verite : un effet a 0 est ignore meme s'il
        // arrive de la manette (bouton direct PCF, etc.) -> il ne reapparait pas.
        if (p.effect < EFF_COUNT && EFF_ON[p.effect]) curEffect = p.effect;
        inVariant = p.variant;               // etat : la variante suit la manette
        // Capteurs : si la manette signale qu'ils sont valides on les prend,
        // sinon on garde des valeurs medianes (manette sans capteur cable).
        if (p.flags & 0x01) { inSpeed = p.sensorA; inColor = p.sensorB; }
        glitchOn = (p.flags & 0x04);
        if (p.flags & 0x02) {                  // potentiometre valide
            if (glitchOn) glitchAmt = p.pot;   // glitch actif -> le potard = intensite du glitch
            else          inPot     = p.pot;   // sinon -> il regle l'effet (fige pendant le glitch)
        }
    } else {
        // Manette perdue : on ne laisse pas le glitch (ni un potard) figes sur
        // leur derniere valeur, sinon la demo tourne avec des glitchs fantomes.
        glitchOn = false;
        glitchAmt = 0;
    }
}

// ═══════════════════════════════════════════════════════════════════════════
//  EFFETS
// ═══════════════════════════════════════════════════════════════════════════
// Phase d'animation : un accumulateur qui avance d'autant plus vite que le
// capteur de vitesse est haut. On garde une phase flottante commune pour que le
// changement d'effet ne provoque pas de saut.
uint8_t baseHue = 0;             // teinte de base (mode couleur), derive en demo
float   cubePh  = 0;             // phase du CUBE (declaree tot : le ruban lit son halo)
// BOULE / QCARRES : un accumulateur de phase PAR frequence, borne a [0, 2π) chaque
// frame. Sans ca, une phase unique qui grandit sans fin finit par ralentir sinf()
// (reduction d'argument couteuse pour les grands nombres) ET perd en precision ->
// l'effet perd du framerate au bout d'un moment. Wrapper garde le cout CONSTANT et
// ne cree AUCUNE discontinuite (sin est 2π-periodique).
const float bFreq[6] = { 0.73f, 1.13f, 0.47f, 1.61f, 1.90f, 0.50f };   // BOULE
float       bPh[6]   = { 0, 0, 0, 0, 0, 0 };
const float qFX[4]   = { 1.00f, 0.80f, 1.30f, 0.60f };                  // QCARRES (X)
const float qFY[4]   = { 1.40f, 1.10f, 0.70f, 1.20f };                  // QCARRES (Y)
float       qPhX[4]  = { 0, 0, 0, 0 };
float       qPhY[4]  = { 0, 0, 0, 0 };
void initBoule()   { for (int i = 0; i < 6; i++) bPh[i] = 0; }
void initQCarres() { for (int i = 0; i < 4; i++) { qPhX[i] = 0; qPhY[i] = 0; } }
uint8_t motStripState = 0;       // ruban en effet MOTS : 0 = ecriture (cote debut), 1 = mot fini (cote oppose)

// Vitesse d'animation commune a tous les effets (capteur A, 0..255 -> ~0.3..3.3).
float globalSpeed() { return 0.3f + (inSpeed / 255.0f) * 3.0f; }

float frand(float lo, float hi) { return lo + (hi - lo) * (random(0, 10001) / 10000.0f); }
float wrapf(float v, float size) { v = fmodf(v, size); if (v < 0) v += size; return v; }

const float CX = (PANEL_W - 1) / 2.0f;   // centre geometrique (31.5 sur 64 px)
const float CY = (PANEL_H - 1) / 2.0f;

// Couleur de sortie unifiee. En monochrome, tous les effets rendent en blanc
// teintable (le capteur couleur decale une teinte peu saturee) ; sinon,
// arc-en-ciel : le parametre `hue` n'agit qu'en mode couleur.
void shade(uint8_t hue, uint8_t intensity, uint8_t &r, uint8_t &g, uint8_t &b) {
#if MONOCHROME
    hsv(inColor, MONO_SAT, intensity, r, g, b);
#else
    hsv((uint8_t)(hue + baseHue + inColor), 255, intensity, r, g, b);
#endif
}

// Depose un point attenue par f (0..1). Attenuation quadratique = fondu doux
// (comme le "plot" de squares_64x64).
#define HEAD_LEVEL 255
void plot(float x, float y, uint8_t hue, float f) {
    int xi = (int)lroundf(x), yi = (int)lroundf(y);
    if (xi < 0 || xi >= PANEL_W || yi < 0 || yi >= PANEL_H) return;
    float ff = f * f;
    uint8_t r, g, b;
    shade(hue, (uint8_t)(HEAD_LEVEL * ff), r, g, b);
    putPixel(xi, yi, r, g, b);
}

// Depose un point d'intensite fixe (pour les contours de carres et les motifs pleins).
inline void putV(int x, int y, uint8_t v) {
    uint8_t r, g, b; shade(0, v, r, g, b); putPixel(x, y, r, g, b);
}
// Depose un point en NIVEAU DE GRIS PUR (blanc teinte 0), sans la teinte MONO_SAT.
// Pour les effets voulus strictement gris/blancs (SPECTRE, VCARRES, VISAGE).
inline void putG(int x, int y, uint8_t v) { putPixel(x, y, v, v, v); }

// ─── Particules (partagees par l'effet VERTICAL) ─────────────────────────────
#define MAX_PARTICLES 12
#define NUM_PARTICLES 10
#define TRAIL_SAMPLES 12
#define TRAIL_STEP    0.55f

struct Particle { float side, pos, spread, x, y; int dir; uint8_t hue; };
Particle P[MAX_PARTICLES];

// ─── Effet 1 : CARRE (carres a motifs) ───────────────────────────────────────
// Trois carres concentriques de TAILLES DIFFERENTES. Chacun est trace en
// contour puis rempli d'un MOTIF (points, lignes, damier, carres imbriques)
// dont la DENSITE respire lentement (le pas du motif oscille). Les motifs se
// SUCCEDENT dans le temps, decales d'un carre a l'autre, donc chaque carre a sa
// propre densite. Volontairement calme : des formes stables scintillent
// beaucoup moins qu'une particule rapide qui file (l'ancien comportement).
#define CARRE_N    3
#define CARRE_SETS 4
// Variante (bouton PIN5) = jeu de tailles des 3 carres concentriques.
const int CARRE_SIDE_SET[CARRE_SETS][CARRE_N] = {
    { 18, 38, 58 },
    { 12, 32, 58 },
    { 24, 46, 62 },
    { 14, 40, 64 },
};
enum Motif { MO_VIDE, MO_POINTS, MO_LIGNES, MO_DAMIER, MO_NESTED, MO_COUNT };

uint8_t  carreMotif[CARRE_N];
float    carreDensPh[CARRE_N];        // phase de "respiration" de la densite
uint32_t carreSwitchAt[CARRE_N];      // date du prochain changement de motif

const int CCX = PANEL_W / 2;          // centre entier (carres nets, sans demi-pixel)
const int CCY = PANEL_H / 2;

void squareOutline(int cx, int cy, int side, uint8_t v) {
    if (side < 1) return;
    int h = side / 2, l = cx - h, r = cx + h, t = cy - h, b = cy + h;
    for (int x = l; x <= r; x++) { putV(x, t, v); putV(x, b, v); }
    for (int y = t; y <= b; y++) { putV(l, y, v); putV(r, y, v); }
}

// Remplit l'interieur d'un carre avec un motif. `step` = pas du motif : petit =
// dense, grand = clairseme. C'est lui qui porte la densite variable.
void motifFill(int cx, int cy, int side, int motif, int step, uint8_t v) {
    int h = side / 2, l = cx - h, r = cx + h, t = cy - h, b = cy + h;
    if (step < 2) step = 2;
    switch (motif) {
        case MO_POINTS:
            for (int y = t + step; y < b; y += step)
                for (int x = l + step; x < r; x += step) putV(x, y, v);
            break;
        case MO_LIGNES:
            for (int y = t + step; y < b; y += step)
                for (int x = l + 1; x < r; x++) putV(x, y, v);
            break;
        case MO_DAMIER:
            for (int y = t + 1; y < b; y++)
                for (int x = l + 1; x < r; x++)
                    if (((((x - l) / step) + ((y - t) / step)) & 1) == 0) putV(x, y, v);
            break;
        case MO_NESTED:
            for (int k = step; k < h; k += step) squareOutline(cx, cy, side - 2 * k, v);
            break;
        default: break;   // MO_VIDE : contour seul
    }
}

void initCarre() {
    for (int i = 0; i < CARRE_N; i++) {
        carreMotif[i]    = (uint8_t)random(MO_COUNT);
        carreDensPh[i]   = frand(0, 6.2831853f);
        carreSwitchAt[i] = 0;                       // premier changement decale par carre
    }
}

void renderCarre() {
    uint32_t now = millis();
    float sp = globalSpeed();
    const int *sides = CARRE_SIDE_SET[inVariant % CARRE_SETS];   // variante = tailles
    // Le potard fait FORTEMENT evoluer l'effet : densite sur une large plage ET
    // vitesse de succession des motifs.
    int   potBias    = (inPot * 9) / 255;                        // 0..9 : dense -> tres clairseme
    uint32_t potHold = 900 + (uint32_t)(255 - inPot) * 12;       // pot haut = motifs plus rapides
    for (int i = 0; i < CARRE_N; i++) {
        // Respiration de la densite, biaisee par le potard.
        carreDensPh[i] += sp * 0.02f;
        int step = 2 + potBias + (int)((sinf(carreDensPh[i]) * 0.5f + 0.5f) * 3.0f);

        // Les motifs se succedent, decales d'un carre a l'autre.
        if (now >= carreSwitchAt[i]) {
            if (carreSwitchAt[i] != 0) carreMotif[i] = (carreMotif[i] + 1) % MO_COUNT;
            carreSwitchAt[i] = now + potHold + (uint32_t)i * 400 + (uint32_t)random(0, 900);
        }

        squareOutline(CCX, CCY, sides[i], 220);
        motifFill(CCX, CCY, sides[i], carreMotif[i], step, 170);
    }
}

// ─── Effet 2 : ONDE (porte de l'effet "Ondes" du simulateur) ─────────────────
// Des anneaux naissent au centre et s'etendent vers les bords en s'estompant ;
// la teinte suit le rayon, le capteur couleur decale l'ensemble.
float ondesPhase = 0;

void ring(float cx, float cy, float rad, uint8_t r, uint8_t g, uint8_t b) {
    if (rad < 0.5f) return;
    int steps = (int)(rad * 6.5f) + 8;                       // assez dense pour un trait plein
    for (int s = 0; s < steps; s++) {
        float a = 2.0f * PI * s / steps;
        putPixel((int)lroundf(cx + cosf(a) * rad),
                 (int)lroundf(cy + sinf(a) * rad), r, g, b);
    }
}

void renderOnde() {
    const float Rmax = 46.0f;
    const float spacing = 12.0f;                            // nombre d'anneaux fixe
    // Le potard regle la VITESSE, dans une gamme LENTE (l'onde etait trop rapide).
    float spd = 0.03f + (inPot / 255.0f) * 0.35f;          // 0.03..0.38 px/frame
    float dir = (inVariant & 1) ? -1.0f : 1.0f;            // variante = sens (dedans/dehors)
    ondesPhase += spd * dir;
    int nRings = (int)ceilf(Rmax / spacing) + 2;
    for (int k = 0; k < nRings; k++) {
        float rad = fmodf(ondesPhase + k * spacing, Rmax + spacing);
        if (rad < 0) rad += Rmax + spacing;
        if (rad < 0.5f) continue;
        float f = fmaxf(0.0f, 1.0f - rad / Rmax);           // s'estompe vers le bord
        uint8_t v = (uint8_t)(255 * f);
        ring(CX, CY, rad, v, v, v);                         // monochrome (gris pur)
    }
}

// ─── Effet 3 : VERTICAL (porte de squares_64x64, mouvement lineaire vertical) ─
// Des particules montent et descendent sur des colonnes fixes, chacune avec sa
// vitesse et son sens, laissant une trainee qui s'estompe ; enroulement torique
// (elles ressortent en haut/bas). C'est le VERTICAL de la simulation, pas des
// bandes de couleur.
void initVertical() {
    int n = NUM_PARTICLES;
    for (int i = 0; i < n; i++) {
        Particle &p = P[i];
        p.spread = 1.0f + 0.6f * ((float)i / (n - 1) - 0.5f) * 2.0f;
        p.dir    = (i % 2 == 0) ? +1 : -1;
        p.hue    = (uint8_t)(i * 255 / n);
        p.x      = floorf(frand(0, PANEL_W));   // colonne fixe
        p.y      = frand(0, PANEL_H);
    }
}

void renderVertical() {
    float sp = globalSpeed();
    bool horiz = (inVariant & 1);                    // variante = axe (vertical/horizontal)
    int  nAct  = 3 + (inPot * (NUM_PARTICLES - 3)) / 255;   // pot = nombre de particules
    for (int i = 0; i < nAct; i++) {
        Particle &p = P[i];
        if (horiz) {
            p.x = wrapf(p.x + p.dir * sp * p.spread, PANEL_W);
            for (int k = TRAIL_SAMPLES; k >= 0; k--) {
                float tx = wrapf(p.x - p.dir * (k * TRAIL_STEP), PANEL_W);
                plot(tx, p.y, p.hue, 1.0f - (float)k / (TRAIL_SAMPLES + 1));
            }
        } else {
            p.y = wrapf(p.y + p.dir * sp * p.spread, PANEL_H);
            for (int k = TRAIL_SAMPLES; k >= 0; k--) {
                float ty = wrapf(p.y - p.dir * (k * TRAIL_STEP), PANEL_H);
                plot(p.x, ty, p.hue, 1.0f - (float)k / (TRAIL_SAMPLES + 1));
            }
        }
    }
}

// ═══════════════════════════════════════════════════════════════════════════
//  EFFETS MONOCHROMES POUR MUSIQUE ELECTRONIQUE
// ═══════════════════════════════════════════════════════════════════════════
// Tous pilotes par les memes capteurs : A = vitesse, B = un parametre propre a
// l'effet (amplitude, taille de case...). En MONOCHROME=true ils rendent en
// blanc teintable, ce qui donne l'aspect "ecran de synthe".

// ─── OSCILLO : forme d'onde qui vibre ────────────────────────────────────────
// Une ligne continue dont la hauteur suit une somme de sinus (fondamentale +
// harmonique), animee dans le temps. Capteur B = amplitude.
float oscPhase = 0;
void renderOscillo() {
    oscPhase += globalSpeed() * 0.09f;
    float amp  = 6.0f + (inColor / 255.0f) * 20.0f;   // capteur B = amplitude
    float harm = inPot / 255.0f;                       // pot = quantite d'harmonique
    int   wf   = inVariant % 4;                         // variante = forme d'onde
    int prevY = -1;
    for (int x = 0; x < PANEL_W; x++) {
        float u = (float)x / PANEL_W * 6.2831853f;
        float a = u * 2.0f + oscPhase;                  // fondamentale
        float base;
        switch (wf) {
            case 1:  base = (sinf(a) >= 0) ? 1.0f : -1.0f; break;              // carre
            case 2:  base = (fmodf(a, 6.2831853f) / 3.14159265f) - 1.0f; break; // dent de scie
            case 3:  base = sinf(a) + 0.3f * sinf(a * 7.0f + 1.0f); break;      // riche
            default: base = sinf(a); break;                                     // sinus
        }
        float s = base + harm * 0.6f * sinf(u * 5.0f - oscPhase * 1.7f);
        int y = (int)lroundf(CY + s * amp * 0.6f);
        int y0 = (prevY < 0) ? y : prevY;                 // relier au point precedent
        int lo = min(y0, y), hi = max(y0, y);
        for (int yy = lo; yy <= hi; yy++) {
            float d = (yy == y) ? 1.0f : 0.4f;            // tete plus vive que le trait
            uint8_t r, g, b; shade(0, (uint8_t)(255 * d), r, g, b);
            putPixel(x, yy, r, g, b);
        }
        prevY = y;
    }
}

// ─── SPECTRE : egaliseur a barres ────────────────────────────────────────────
// 16 colonnes qui montent et retombent, attaque vive et chute lente (comme un
// VU-metre), avec un capuchon lumineux en haut de chaque barre.
#define SPEC_BARS 16
float specH[SPEC_BARS];
float specPhase = 0;
void initSpectre() { for (int i = 0; i < SPEC_BARS; i++) specH[i] = frand(0.1f, 0.6f); }
void renderSpectre() {
    specPhase += globalSpeed() * 0.16f;
    int bw = PANEL_W / SPEC_BARS;
    for (int i = 0; i < SPEC_BARS; i++) {
        // Cible pseudo-musicale : produit de deux sinus a frequences distinctes.
        float target = fabsf(sinf(specPhase * (0.6f + 0.12f * i) + i * 1.7f)
                           * sinf(specPhase * 0.31f + i));
        if (target > specH[i]) specH[i] += (target - specH[i]) * 0.6f;   // attaque
        else                   specH[i] += (target - specH[i]) * 0.12f;  // chute
        float scale = 0.4f + (inPot / 255.0f) * 0.6f;   // pot = hauteur globale
        bool  mir   = (inVariant & 1);                   // variante = miroir depuis le centre
        int h = (int)(specH[i] * (PANEL_H - 2) * scale) + 1;
        for (int x = 0; x < bw - 1; x++) {
            int px = i * bw + x;
            if (mir) {
                int half = h / 2;
                for (int y = 0; y <= half; y++) {
                    float d = 0.45f + 0.55f * (float)y / (half + 1);
                    putG(px, CCY - y, (uint8_t)(255 * d));               // niveau de gris pur
                    putG(px, CCY + y, (uint8_t)(255 * d));
                }
            } else {
                for (int y = 0; y < h; y++) {
                    float d = 0.45f + 0.55f * (float)y / h;              // plus clair vers le haut
                    putG(px, PANEL_H - 1 - y, (uint8_t)(255 * d));
                }
                putG(px, PANEL_H - 1 - h, 255);                          // capuchon
            }
        }
    }
}

// ─── TUNNEL : points fonçant du centre vers les bords ────────────────────────
// Effet "starfield" : chaque etoile file radialement, grossit et s'eclaircit en
// approchant du bord, puis renait au centre. Sensation d'acceleration.
#define NUM_STARS 52
struct Star { float ang, rad, spd; };
Star stars[NUM_STARS];
void initTunnel() {
    for (int i = 0; i < NUM_STARS; i++) {
        stars[i].ang = frand(0, 6.2831853f);
        stars[i].rad = frand(0.5f, 44.0f);
        stars[i].spd = frand(0.4f, 1.0f);
    }
}
void renderTunnel() {
    float sp = globalSpeed();
    bool  inward = (inVariant & 1);                 // variante bit0 = sens (dedans/dehors)
    bool  spiral = (inVariant & 2);                 // variante bit1 = spirale
    int   nAct   = 10 + (inPot * (NUM_STARS - 10)) / 255;   // pot = nombre d'etoiles
    float dir    = inward ? -1.0f : 1.0f;
    for (int i = 0; i < nAct; i++) {
        Star &s = stars[i];
        s.rad += s.spd * sp * 0.5f * dir;
        if (spiral) s.ang += 0.02f * sp;
        if (dir > 0 && s.rad > 46.0f) { s.rad = frand(0.5f, 3.0f);  s.ang = frand(0, 6.2831853f); s.spd = frand(0.4f, 1.0f); }
        if (dir < 0 && s.rad < 0.5f)  { s.rad = frand(42.0f, 46.0f); s.ang = frand(0, 6.2831853f); s.spd = frand(0.4f, 1.0f); }
        // Une etoile proche du bord est plus vive ; proche du centre, plus faible.
        float bright = fminf(1.0f, fmaxf(0.05f, s.rad / 40.0f));
        for (int k = 0; k < 3; k++) {                       // courte trainee radiale
            float rr = s.rad - k * 1.5f * dir;              // trainee derriere le mouvement
            if (rr < 0) break;
            uint8_t r, g, b; shade(0, (uint8_t)(255 * bright * (1.0f - k * 0.3f)), r, g, b);
            putPixel((int)lroundf(CX + cosf(s.ang) * rr),
                     (int)lroundf(CY + sinf(s.ang) * rr), r, g, b);
        }
    }
}

// ─── STROBE : damier qui pulse ───────────────────────────────────────────────
// Un damier dont les deux jeux de cases s'allument en alternance au rythme
// regle par le capteur vitesse. Capteur B = taille des cases. Franc et techno.
float strobePhase = 0;
void renderStrobe() {
    strobePhase += globalSpeed() * 0.11f;
    // Pot = rapport cyclique (duree du flash) : exposant de la pulsation.
    float sharp = 1.5f + (inPot / 255.0f) * 5.0f;
    float e = powf(0.5f + 0.5f * sinf(strobePhase * 6.2831853f), sharp);
    int cell = 4 + (int)((inColor / 255.0f) * 8.0f);
    int pat  = inVariant % 4;                        // variante = motif de base
    for (int y = 0; y < PANEL_H; y++)
        for (int x = 0; x < PANEL_W; x++) {
            bool on;
            switch (pat) {
                case 1:  on = ((y / cell) & 1) == 0; break;             // bandes horizontales
                case 2:  on = ((x / cell) & 1) == 0; break;             // bandes verticales
                case 3: {                                               // anneaux
                    int dx = x - CCX, dy = y - CCY;
                    on = (((int)(sqrtf((float)(dx * dx + dy * dy)) / cell)) & 1) == 0;
                    break;
                }
                default: on = (((x / cell) + (y / cell)) & 1) == 0; break;  // damier
            }
            float v = on ? e : (1.0f - e);
            if (v < 0.04f) continue;
            uint8_t r, g, b; shade(0, (uint8_t)(255 * v), r, g, b);
            putPixel(x, y, r, g, b);
        }
}

// ═══════════════════════════════════════════════════════════════════════════
//  EFFETS SUPPLEMENTAIRES
// ═══════════════════════════════════════════════════════════════════════════

// Helpers monochromes.
void discFill(int cx, int cy, int r, uint8_t v) {
    for (int y = -r; y <= r; y++)
        for (int x = -r; x <= r; x++)
            if (x * x + y * y <= r * r) putV(cx + x, cy + y, v);
}
void ringMono(int cx, int cy, float rad, uint8_t v) {
    uint8_t r, g, b; shade(0, v, r, g, b); ring(cx, cy, rad, r, g, b);
}

// ─── ECLAIRS ─────────────────────────────────────────────────────────────────
// Un eclair jaillit de temps en temps : un (parfois deux) canal principal en
// zigzag pleine hauteur, d'ou partent un NOMBRE ALEATOIRE de PETITES branches
// COURTES (quelques pixels), a des endroits et dans des sens aleatoires. Un flash
// de fond retombe. Vitesse = frequence des rafales.
#define MAX_TWIGS   18
#define TWIG_MAXLEN 8
int      boltX[PANEL_H], boltX2[PANEL_H];
struct Twig { uint8_t n, x[TWIG_MAXLEN], y[TWIG_MAXLEN]; };
Twig     twigs[MAX_TWIGS];
int      nTwigs = 0, burstLeft = 0;
bool     hasBolt2 = false;
uint8_t  boltAge = 99, flashLvl = 0;
uint32_t nextBolt = 0;

void genJag(int *arr) {                                 // trajet vertical en zigzag
    int x = random(PANEL_W / 6, PANEL_W - PANEL_W / 6);
    for (int y = 0; y < PANEL_H; y++) { arr[y] = x; x += random(-2, 3); x = constrain(x, 1, PANEL_W - 2); }
}
// Ajoute une petite branche COURTE qui part du canal `chan` a une hauteur au
// hasard, part en diagonale (sens au hasard) sur quelques pixels avec un peu de
// gigue, puis s'arrete. Descend ou monte legerement selon `diry`.
void addTwig(const int *chan) {
    if (nTwigs >= MAX_TWIGS) return;
    int sy   = random(4, PANEL_H - 4);
    int dirx = random(2) ? 1 : -1;
    int diry = random(4) ? 1 : -1;                      // surtout vers le bas, parfois vers le haut
    int len  = random(3, TWIG_MAXLEN + 1);              // COURTE
    int cx = chan[sy], cy = sy;
    Twig &w = twigs[nTwigs]; w.n = 0;
    for (int i = 0; i < len; i++) {
        if (cx < 0 || cx >= PANEL_W || cy < 0 || cy >= PANEL_H) break;
        w.x[w.n] = (uint8_t)cx; w.y[w.n] = (uint8_t)cy; w.n++;
        cx += dirx; if (random(3) == 0) cx += (random(2) ? 1 : -1);   // diagonale + gigue
        cy += diry;
    }
    if (w.n >= 2) nTwigs++;                             // ignore les branches trop courtes
}
void spawnBolt() {
    genJag(boltX);
    hasBolt2 = (random(100) < 35);                      // parfois UN canal, parfois DEUX
    if (hasBolt2) do { genJag(boltX2); } while (abs(boltX2[0] - boltX[0]) < PANEL_W / 5);

    nTwigs = 0;
    int want = random(5, 13);                           // NOMBRE ALEATOIRE de petites branches
    for (int t = 0; t < want; t++)
        addTwig((hasBolt2 && random(2)) ? boltX2 : boltX);

    boltAge = 0; flashLvl = hasBolt2 ? 235 : 185;
}
void drawBolt(const int *arr, uint8_t v) {
    for (int y = 0; y < PANEL_H; y++) { putV(arr[y], y, v); putV(arr[y] + 1, y, v / 2); }
}
void renderEclairs() {
    uint32_t now = millis();
    // Apparition PAR A-COUPS : des rafales de coups rapproches, puis une pause.
    if (now >= nextBolt) {
        spawnBolt();
        if (burstLeft > 0) { burstLeft--; nextBolt = now + random(45, 160); }   // dans la rafale
        else {
            burstLeft = random(0, 4);                   // taille de la prochaine rafale
            long g = (long)random(500, 1900) - (long)(globalSpeed() * 60);
            nextBolt = now + (uint32_t)max(200L, g);    // longue pause entre rafales
        }
    }
    if (flashLvl > 0) {                                 // flash de fond
        uint8_t bg = flashLvl / 9;
        if (bg) for (int y = 0; y < PANEL_H; y++) for (int x = 0; x < PANEL_W; x++) putV(x, y, bg);
        flashLvl = (flashLvl > 16) ? flashLvl - 16 : 0;
    }
    if (boltAge < 14) {                                 // l'eclair s'estompe
        uint8_t v = 255 - boltAge * 16;
        drawBolt(boltX, v);                             // canal principal
        if (hasBolt2) drawBolt(boltX2, (uint8_t)(v * 0.9f));            // second canal (parfois)
        uint8_t tv = (uint8_t)(v * 0.72f);              // petites branches, un peu plus faibles
        for (int i = 0; i < nTwigs; i++)
            for (int k = 0; k < twigs[i].n; k++) putV(twigs[i].x[k], twigs[i].y[k], tv);
        boltAge++;
    }
}

// ─── ZONES (plasma base sur un NOISE : zones d'intensite qui evoluent) ────────
// Un value-noise (bruit lisse) anime dans le temps. Le potard regle le ZOOM
// (frequence spatiale) : pot bas = grandes nappes, pot haut = grain fin.
// Hash entier -> 0..255 sur une grille, interpole en bilineaire (+ lissage), et
// un 2e octet superpose pour le detail.
inline uint8_t nhash(int x, int y, int z) {
    uint32_t h = (uint32_t)(x * 374761393 + y * 668265263 + z * 1274126177);
    h = (h ^ (h >> 13)) * 1274126177u;
    return (uint8_t)((h >> 16) & 0xFF);
}
inline float smooth(float t) { return t * t * (3.0f - 2.0f * t); }
float vnoise2(float fx, float fy, int z) {          // bruit sur une tranche z
    int x0 = (int)floorf(fx), y0 = (int)floorf(fy);
    float tx = smooth(fx - x0), ty = smooth(fy - y0);
    float a = nhash(x0, y0, z),     b = nhash(x0 + 1, y0, z);
    float c = nhash(x0, y0 + 1, z), d = nhash(x0 + 1, y0 + 1, z);
    float ab = a + (b - a) * tx, cd = c + (d - c) * tx;
    return ab + (cd - ab) * ty;                     // 0..255
}
float vnoise3(float fx, float fy, float fz) {       // + interpolation dans le temps
    int z0 = (int)floorf(fz); float tz = smooth(fz - z0);
    float n0 = vnoise2(fx, fy, z0), n1 = vnoise2(fx, fy, z0 + 1);
    return n0 + (n1 - n0) * tz;
}
float zonesPh = 0;
void renderZones() {
    zonesPh += globalSpeed() * 0.06f;
    const float f = 0.12f;                            // zoom fixe (nappes moyennes)
    float contrast = 0.8f + (inPot / 255.0f) * 6.0f; // pot = CONTRASTE (encore plus tranche)
    for (int y = 0; y < PANEL_H; y++) {
        float dy = y - CY;
        float sy = 128.0f + dy * f;                 // echelle CENTREE sur le milieu
        for (int x = 0; x < PANEL_W; x++) {
            float dx = x - CX;
            float sx = 128.0f + dx * f;
            float d  = sqrtf(dx * dx + dy * dy);
            // Les nappes NAISSENT AU CENTRE et se propagent vers les bords.
            float zt = zonesPh - d * 0.10f;
            float n = vnoise3(sx, sy, zt) * 0.65f
                    + vnoise3(sx * 2.1f, sy * 2.1f, zt * 1.4f) * 0.35f;
            // Contraste autour du gris moyen : pot bas = plat, pot haut = tranche.
            float c = (n - 128.0f) * contrast + 128.0f;
            uint8_t v = (uint8_t)constrain(c * 0.8f, 0.0f, 168.0f);   // -20% de luminosite
            putPixel(x, y, v, v, v);
        }
    }
}

// ─── VISAGE (fixe) ───────────────────────────────────────────────────────────
// Un visage stylise immobile (cligne parfois des yeux). Sans interet seul :
// c'est le support des glitchs — active le glitch (bouton dedie) pour le voir
// se dechirer.
void initVisage() {}
void renderVisage() {
    // Blit du bitmap 1-bit centre sur le panneau (le glitch le dechire ensuite).
    const int bpr = (VISAGE_W + 7) / 8;
    const int ox = (PANEL_W - VISAGE_W) / 2, oy = (PANEL_H - VISAGE_H) / 2;
    for (int y = 0; y < VISAGE_H; y++) {
        int row = y * bpr;
        for (int x = 0; x < VISAGE_W; x++) {
            uint8_t b = pgm_read_byte(&VISAGE_BITS[row + (x >> 3)]);
            if (b & (0x80 >> (x & 7))) putG(x + ox, y + oy, 235);   // visage blanc (gris pur)
        }
    }
}

// ─── LOGO 40 ANS eps (insere par la demo tous les 2 effets) ──────────────────
// Blit du bitmap 1-bit (LOGO_BITS) centre, avec FONDU d'entree/sortie et GLITCH
// furtif par rafales (bandes decalees en X + carres de couleur clignotants, dans
// l'esprit de l'effet OISEAU). Le glitch ne joue qu'en dehors des fondus, pour
// que l'apparition et la disparition du logo restent nettes.
#define LOGO_FADE_MS   900          // duree du fondu d'entree comme de sortie (ms)
uint32_t logoStartMs = 0;
void initLogo() { logoStartMs = millis(); }
void renderLogo() {
    uint32_t now = millis();
    uint32_t el  = now - logoStartMs;               // temps ecoule depuis l'apparition

    // Luminosite du fondu : 0 -> 255 a l'entree, 255 -> 0 a la sortie.
    uint8_t bright = 255;
    if (el < LOGO_FADE_MS) {
        bright = (uint8_t)((uint32_t)el * 255 / LOGO_FADE_MS);
    } else if (el + LOGO_FADE_MS >= DEMO_LOGO_MS) {
        uint32_t rem = (el >= DEMO_LOGO_MS) ? 0 : (DEMO_LOGO_MS - el);
        bright = (uint8_t)((uint32_t)rem * 255 / LOGO_FADE_MS);
    }

    // Bloc logo (40 ANS + eps) + "1986-2026" centres verticalement en un groupe.
    const int GAP = 4;                              // espace entre le logo et l'annee
    int groupH = LOGO_H + GAP + 7;                  // 7 = hauteur d'un glyphe 5x7
    int oy = (PANEL_H - groupH) / 2; if (oy < 0) oy = 0;

    // Bloc logo, en blanc attenue par le fondu.
    const int bpr = (LOGO_W + 7) / 8;
    const int ox = (PANEL_W - LOGO_W) / 2;
    for (int y = 0; y < LOGO_H; y++) {
        int row = y * bpr;
        for (int x = 0; x < LOGO_W; x++) {
            uint8_t b = pgm_read_byte(&LOGO_BITS[row + (x >> 3)]);
            if (b & (0x80 >> (x & 7))) putG(x + ox, y + oy, bright);   // logo blanc (gris pur)
        }
    }

    // "1986-2026" redessine en police nette 5x7, centre, sous le logo.
    const char *year = "1986-2026";
    int n = (int)strlen(year);
    int tw = n * 6 - 1;                             // largeur : 5px/glyphe + 1px d'espace
    int tx = (PANEL_W - tw) / 2, ty = oy + LOGO_H + GAP;
    for (int i = 0; i < n; i++) drawChar(tx + i * 6, ty, year[i], bright);

    // Glitch furtif par rafales, seulement une fois le logo bien present (pas
    // pendant les fondus). Rafale courte (~80-220 ms) toutes les ~1.5-2.7 s.
    static uint32_t lgNext = 0, lgUntil = 0;
    if (el > LOGO_FADE_MS && el + LOGO_FADE_MS < DEMO_LOGO_MS) {
        if (lgNext == 0 || now >= lgNext) { lgUntil = now + 80 + random(140); lgNext = now + 1500 + random(1200); }
        if (now < lgUntil && random(100) < 60) {           // ~1 frame sur 2 -> scintillement
            int bn = 1 + random(3);                        // 1-3 bandes decalees en X
            for (int bi = 0; bi < bn; bi++) {
                int by = random(PANEL_H), bh = 1 + random(4), dx = random(-8, 9);
                for (int y = by; y < by + bh && y < PANEL_H; y++) {
                    if (y < 0) continue;
                    uint8_t tr[PANEL_W], tg[PANEL_W], tb[PANEL_W];
                    for (int x = 0; x < PANEL_W; x++) {
                        int s = x - dx;
                        if (s < 0 || s >= PANEL_W) { tr[x] = tg[x] = tb[x] = 0; }
                        else { int j = y * PANEL_W + s; tr[x] = FBr[j]; tg[x] = FBg[j]; tb[x] = FBb[j]; }
                    }
                    for (int x = 0; x < PANEL_W; x++) { int j = y * PANEL_W + x; FBr[j] = tr[x]; FBg[j] = tg[x]; FBb[j] = tb[x]; }
                }
            }
            int sn = 1 + random(2);                        // 1-2 carres de couleur clignotants
            for (int si = 0; si < sn; si++) {
                int sx = random(PANEL_W - 3), sy = random(PANEL_H - 3), ss = 2 + random(3);
                uint8_t r, g, b; hsv(random(256), 255, 255, r, g, b);
                for (int yy = sy; yy < sy + ss && yy < PANEL_H; yy++)
                    for (int xx = sx; xx < sx + ss && xx < PANEL_W; xx++) {
                        int j = yy * PANEL_W + xx; FBr[j] = r; FBg[j] = g; FBb[j] = b;
                    }
            }
        }
    }
}

// ─── CIEL ETOILE + ETOILES FILANTES ─────────────────────────────────────────
#define NUM_SKY 64
struct SkyStar { uint8_t x, y, ph; };
SkyStar sky[NUM_SKY];
float    shX, shY, shVX, shVY;
int      shLife = 0;
uint32_t nextShoot = 0;
void initCiel() {
    for (int i = 0; i < NUM_SKY; i++) { sky[i].x = random(PANEL_W); sky[i].y = random(PANEL_H); sky[i].ph = random(256); }
    shLife = 0; nextShoot = 0;
}
void renderCiel() {
    uint32_t now = millis();
    int nAct = 15 + (inPot * (NUM_SKY - 15)) / 255;              // pot = nombre d'etoiles
    static uint8_t tw = 0; tw += 2 + (uint8_t)globalSpeed();
    for (int i = 0; i < nAct; i++) {
        uint8_t b = 60 + (uint8_t)((sinL(sky[i].ph + tw) + 127) / 2);   // scintillement
        putV(sky[i].x, sky[i].y, b);
    }
    if (shLife <= 0 && now >= nextShoot) {                       // naissance d'une filante
        shX = random(PANEL_W); shY = random(PANEL_H / 2);
        shVX = frand(2.5f, 4.5f); shVY = frand(1.0f, 2.2f); shLife = 40;
        nextShoot = now + random(1500, 5000);
    }
    if (shLife > 0) {
        shX += shVX; shY += shVY; shLife--;
        for (int k = 0; k < 9; k++) {                           // tete + trainee
            int xx = (int)(shX - shVX * k), yy = (int)(shY - shVY * k);
            putV(xx, yy, (uint8_t)max(0, 255 - k * 28));
        }
        if (shX >= PANEL_W || shY >= PANEL_H) shLife = 0;
    }
}

// ─── VCARRES (vertical a blocs pleins) ───────────────────────────────────────
// Comme VERTICAL mais des blocs pleins avec courte trainee. Les colonnes sont
// TOUJOURS reparties sur toute la largeur ; le POT regle la LARGEUR des blocs
// (largeur de ligne), pas leur nombre.
void blockN(int x, int y, int w, uint8_t v) {
    for (int j = 0; j < w; j++) for (int i = 0; i < w; i++) putG(x + i, y + j, v);   // gris pur
}
void initVBlocks() {
    int n = NUM_PARTICLES;
    for (int i = 0; i < n; i++) {
        Particle &p = P[i];
        p.spread = 1.0f + 0.6f * ((float)i / (n - 1) - 0.5f) * 2.0f;
        p.dir    = (i % 2 == 0) ? +1 : -1;
        p.x      = (i + 0.5f) * PANEL_W / n;      // centre de colonne, reparti sur la largeur
        p.y      = frand(0, PANEL_H);
    }
}
void renderVBlocks() {
    float sp = globalSpeed();
    int n    = NUM_PARTICLES;                       // toujours toute la largeur
    int wmax = PANEL_W / n; if (wmax < 3) wmax = 3;
    int w    = 2 + (inPot * (wmax - 2)) / 255;      // pot = largeur de ligne (2..wmax)
    for (int i = 0; i < n; i++) {
        Particle &p = P[i];
        p.y = wrapf(p.y + p.dir * sp * p.spread, PANEL_H);
        int x = (int)(p.x - w / 2.0f);
        for (int k = 0; k < 3; k++) {               // bloc de tete + 2 de trainee
            float by = wrapf(p.y - p.dir * (k * (w + 1)), PANEL_H);
            blockN(x, (int)by - w / 2, w, (uint8_t)max(20, 235 - k * 90));
        }
    }
}

// ─── POINTS (points fixes + quelques mobiles rectilignes) ────────────────────
// Des points MOBILES vifs circulent en ligne droite entre des points FIXES, avec
// une courte trainee. Le BOUTON 3 (variante) donne acces a plusieurs VERSIONS :
//   v0 = grille reguliere + mobiles strictement H/V (entre les points) ;
//   v1 = grille reguliere + mobiles diagonaux (enroulement) ;
//   v2 = constellation aleatoire + mobiles rectilignes libres ;
//   v3 = va-et-vient horizontal sur plusieurs rangees, a la meme vitesse.
// Pot = espacement de la grille (v0/v1/v3) ou densite du fond (v2).
#define PT_FIXED_MAX 90
#define PT_MOVE_MAX   6
#define PT_TRAIL      6
#define PT_VERSIONS   4
struct FixedPt { uint8_t x, y, lvl; };
struct MovePt  { float x, y, vx, vy; };
FixedPt ptFixed[PT_FIXED_MAX];
MovePt  ptMove[PT_MOVE_MAX];
float   ptPh = 0;                             // phase temporelle commune aux mobiles

void initPoints() {
    ptPh = 0;
    for (int i = 0; i < PT_FIXED_MAX; i++) {
        ptFixed[i].x   = random(PANEL_W);
        ptFixed[i].y   = random(PANEL_H);
        ptFixed[i].lvl = random(35, 105);
    }
    for (int i = 0; i < PT_MOVE_MAX; i++) {   // mobiles libres (v2)
        MovePt &m = ptMove[i];
        m.x = frand(0, PANEL_W);
        m.y = frand(0, PANEL_H);
        float ang = frand(0, 6.2831853f), v = frand(0.45f, 0.9f);
        m.vx = cosf(ang) * v; m.vy = sinf(ang) * v;
    }
}

// Onde triangulaire 0..amp (va-et-vient) a partir d'une phase.
static inline float triWave(float ph, float amp) {
    float p = fmodf(ph, 2.0f); if (p < 0) p += 2.0f;
    return (p < 1.0f ? p : 2.0f - p) * amp;
}

// Trainee d'un mobile a partir d'une tete (hx,hy) et d'un pas unitaire (dx,dy).
static inline void ptTrail(float hx, float hy, float dx, float dy, bool wrap) {
    for (int k = PT_TRAIL; k >= 0; k--) {
        float f = 1.0f - (float)k / (PT_TRAIL + 1);
        float px = hx - dx * k, py = hy - dy * k;
        if (wrap) plot(wrapf(px, PANEL_W), wrapf(py, PANEL_H), 0, f);
        else      plot(px, py, 0, f);
    }
}

void renderPoints() {
    ptPh += globalSpeed();
    int ver = inVariant % PT_VERSIONS;

    if (ver == 2) {                            // constellation libre
        int nFixed = 8 + (inPot * (PT_FIXED_MAX - 8)) / 255;
        for (int i = 0; i < nFixed; i++) putV(ptFixed[i].x, ptFixed[i].y, ptFixed[i].lvl);
        for (int i = 0; i < 4; i++) {
            MovePt &m = ptMove[i];
            float hx = wrapf(m.x + m.vx * ptPh, PANEL_W);
            float hy = wrapf(m.y + m.vy * ptPh, PANEL_H);
            ptTrail(hx, hy, m.vx, m.vy, true);
        }
        return;
    }

    // v0/v1 : grille reguliere de points fixes, seuls et separes.
    int gsp = 6 + (inPot * 10) / 255;          // pot = espacement (6..16)
    int off = gsp / 2, mid = off + gsp / 2;
    for (int y = off; y < PANEL_H; y += gsp)
        for (int x = off; x < PANEL_W; x += gsp) putV(x, y, 60);

    if (ver == 0) {                            // mobiles strictement H/V, entre les points
        static const int8_t MV[6][3] = { {0,0,1},{0,3,-1},{1,1,1},{1,4,-1},{0,6,1},{1,7,-1} };
        for (int i = 0; i < 6; i++) {
            int axis = MV[i][0];
            int len  = axis ? PANEL_H : PANEL_W;
            int perp = axis ? PANEL_W : PANEL_H;
            float line = wrapf(mid + MV[i][1] * gsp, perp);
            float spd  = MV[i][2] * (0.6f + 0.12f * i);
            float head = wrapf(spd * ptPh, len);
            float step = (spd > 0) ? 1.0f : -1.0f;
            for (int k = PT_TRAIL; k >= 0; k--) {
                float f = 1.0f - (float)k / (PT_TRAIL + 1);
                float p = wrapf(head - step * k, len);
                if (axis) plot(line, p, 0, f); else plot(p, line, 0, f);
            }
        }
    } else if (ver == 1) {                     // v1 : mobiles diagonaux (enroulement)
        static const float DV[4][2] = { {0.7f,0.5f},{-0.6f,0.6f},{0.5f,-0.7f},{-0.7f,-0.4f} };
        for (int i = 0; i < 4; i++) {
            float vx = DV[i][0], vy = DV[i][1];
            float hx = wrapf((i * PANEL_W) / 4.0f + vx * ptPh, PANEL_W);
            float hy = wrapf((i * PANEL_H) / 4.0f + vy * ptPh, PANEL_H);
            ptTrail(hx, hy, vx, vy, true);
        }
    } else {                                   // v3 : va-et-vient horizontal, plusieurs rangees
        float speed = 0.02f;                    // MEME vitesse pour toutes les rangees
        int r = 0;
        for (int y = off; y < PANEL_H; y += gsp, r++) {
            float phase = speed * ptPh + r * 0.35f;        // meme vitesse, phase decalee par rangee
            float hx    = triWave(phase, PANEL_W - 1);
            float dir   = (fmodf(phase, 2.0f) < 1.0f) ? 1.0f : -1.0f;   // sens courant du va-et-vient
            for (int k = PT_TRAIL; k >= 0; k--) {
                float f = 1.0f - (float)k / (PT_TRAIL + 1);
                plot(hx - dir * k, y, 0, f);
            }
        }
    }
}

// ─── FENETRE (la matrice comme fenetre sur une surface plus grande) ───────────
// Une surface infinie DEFILE en translation derriere la fenetre. Le BOUTON 3
// (variante) donne acces a plusieurs VERSIONS du motif ; pas de glitch integre
// (le bouton GLITCH general reste libre de l'ajouter par-dessus).
//   v0 = contours organiques (bruit lisse, lignes topographiques) ;
//   v1 = nappes organiques pleines (bruit seuille, bords doux) ;
//   v2 = diagonales ; v3 = damier ; v4 = grille de points (geometriques) ;
//   v5 = bruit THRESHOLD deux-tons, mouvement ERRATIQUE, zone en carres, flou par moments.
// Pot = taille des nappes (organique) / de la tuile (geometrique).
#define FEN_VERSIONS 6
float fenOX = 0, fenOY = 0;                 // offset de la surface sous la fenetre
float fenEX = 0, fenEY = 0, fenVX = 0.6f, fenVY = 0.2f;    // offset + vitesse erratiques (v5)
uint32_t fenDirNext = 0, fenBlurUntil = 0, fenBlurNext = 0;

// Motif geometrique dans l'espace-monde -> intensite 0..255. `s` = tuile.
uint8_t fenPatternGeo(int wx, int wy, int motif, int s) {
    if (s < 3) s = 3;
    int mx = ((wx % s) + s) % s, my = ((wy % s) + s) % s, h = s / 2;
    switch (motif) {
        case 0: { int d = (((wx + wy) % s) + s) % s; return d < 2 ? 210 : 0; }   // diagonales
        case 1:  return (((wx / s) + (wy / s)) & 1) ? 200 : 22;                   // damier
        default: if (mx == h && my == h) return 255; return (mx == h || my == h) ? 18 : 0; // grille de points
    }
}

// Rendu FENETRE pour une VERSION donnee (chaque version est un effet a part dans
// la liste principale). Monochrome (gris pur). ver : 0=contours, 1=nappes,
// 2=diagonales, 3=damier, 4=grille, 5=threshold erratique.
void fenRender(int ver) {
    float sp = globalSpeed();
    fenOX += sp * 0.6f;
    fenOY += sp * 0.6f * 0.35f;

    if (ver <= 1) {                          // versions ORGANIQUES (bruit qui defile)
        float zoom = 0.05f + (inPot / 255.0f) * 0.10f;   // pot = taille des nappes
        float ofac = (ver == 0) ? 0.5f : 1.0f;           // CONTOURS deux fois plus lent
        for (int y = 0; y < PANEL_H; y++)
            for (int x = 0; x < PANEL_W; x++) {
                float wx = (x + fenOX * ofac) * zoom, wy = (y + fenOY * ofac) * zoom;
                float n = vnoise2(wx, wy, 0) * 0.65f
                        + vnoise2(wx * 2.1f + 5, wy * 2.1f + 9, 7) * 0.35f;   // 0..255
                float nn = n / 255.0f;
                uint8_t v;
                if (ver == 0) {              // contours topographiques
                    float lv = nn * 6.0f, dd = fabsf(lv - roundf(lv));
                    v = (dd < 0.09f) ? 210 : (nn > 0.62f ? 30 : 0);
                } else {                     // nappes pleines seuillees, bords doux
                    v = (nn > 0.55f) ? (uint8_t)constrain((nn - 0.55f) * 500.0f, 30.0f, 200.0f) : 0;
                }
                if (v) putG(x, y, v);
            }
    } else {
        // ver 4 (GRILLE), 5 (THRESHOLD) : meme MOUVEMENT ERRATIQUE +
        // FLOU DE BOUGE. Direction tiree au sort par a-coups, derive + gigue, et
        // par moments une accumulation le long du deplacement (flou de bouge).
        uint32_t now = millis();
        if (now >= fenDirNext) {             // nouvelle direction erratique
            fenVX = frand(-1.2f, 1.2f); fenVY = frand(-1.2f, 1.2f);
            fenDirNext = now + random(150, 650);
        }
        fenEX += fenVX * sp + frand(-0.4f, 0.4f);      // derive erratique + gigue
        fenEY += fenVY * sp + frand(-0.4f, 0.4f);
        if (now >= fenBlurNext) {            // flou de bouge par moments
            fenBlurUntil = now + random(120, 350);
            fenBlurNext  = now + random(2000, 5000);
        }
        bool blur = now < fenBlurUntil;
        int steps = blur ? 4 : 1;            // flou = accumulation le long du mouvement

        if (ver == 5) {                      // bruit THRESHOLD deux-tons, zone en carres
            float zoom = 0.05f + (inPot / 255.0f) * 0.10f;
            // Variante (bouton 3) : plus le numero monte, plus les zones blanches
            // sont PETITES et RONDES (tuile plus fine + seuil plus haut).
            int vv = inVariant % 4;
            int   B   = (vv == 0) ? 4 : (vv == 1) ? 3 : (vv == 2) ? 2 : 1;   // 1 = pas de zonage -> rond
            float thr = 0.5f + vv * 0.06f;
            for (int y = 0; y < PANEL_H; y++)
                for (int x = 0; x < PANEL_W; x++) {
                    int bx = (x / B) * B + B / 2, by = (y / B) * B + B / 2;   // centre de zone carree
                    uint8_t v = 0;
                    for (int s = 0; s < steps; s++) {
                        float sm = (float)s / steps;
                        float wx = (bx + fenEX - fenVX * sm * 6.0f) * zoom;
                        float wy = (by + fenEY - fenVY * sm * 6.0f) * zoom;
                        float n = vnoise2(wx, wy, 0) * 0.65f + vnoise2(wx * 2.1f + 5, wy * 2.1f + 9, 7) * 0.35f;
                        if (n / 255.0f > thr) { uint8_t iv = (uint8_t)((255 - s * 50) * 0.5f); if (iv > v) v = iv; }  // -50% lumiere
                    }
                    if (v) putG(x, y, v);
                }
        } else {                             // DAMIER (ver3) / GRILLE (ver4) : motif geometrique + flou
            int scale = 4 + (inPot * 18) / 255;   // pot = taille de tuile
            int motif = ver - 2;                  // 4 -> 2 (grille)
            for (int y = 0; y < PANEL_H; y++)
                for (int x = 0; x < PANEL_W; x++) {
                    uint8_t v = 0;
                    for (int s = 0; s < steps; s++) {
                        float sm = (float)s / steps;
                        int wx = (int)(x + fenEX - fenVX * sm * 6.0f);
                        int wy = (int)(y + fenEY - fenVY * sm * 6.0f);
                        uint8_t pv = fenPatternGeo(wx, wy, motif, scale);
                        if (pv) { uint8_t iv = (uint8_t)(pv * (1.0f - s * 0.16f)); if (iv > v) v = iv; }
                    }
                    if (v) putG(x, y, v);
                }
        }
    }
}
// Chaque version de la fenetre = un effet distinct dans la liste principale.
void renderFenContours() { fenRender(0); }
void renderFenNappes()   { fenRender(1); }
void renderFenGrille()   { fenRender(4); }
void renderFenThresh()   { fenRender(5); }

// ─── VIE (jeu de la vie de Conway) ───────────────────────────────────────────
// Automate cellulaire torique. Cellule vivante = allumee ; les mortes s'estompent
// (chaleur decroissante) pour laisser une trainee. Se re-seme a l'extinction ou
// a la stagnation. Monochrome (gris pur).
//   - pot     = VITESSE (cadence des generations) ;
//   - variante= type de semis (soupe pleine / amas central / planeurs).
uint8_t  golCur[PANEL_W * PANEL_H];
uint8_t  golHeat[PANEL_W * PANEL_H];
uint32_t golNextGen = 0;
int      golStale = 0, golPrevPop = -1;
uint8_t  golLastVar = 0;                                // suit la variante -> bouton 3 = RESET

void golSeed() {
    memset(golCur, 0, sizeof(golCur));
    const int density = 30;                                // densite fixe (le pot regle la vitesse)
    int mode = inVariant % 3;                              // variante = type de semis
    if (mode == 0) {                                       // soupe aleatoire plein ecran
        for (int i = 0; i < PANEL_W * PANEL_H; i++) golCur[i] = (random(100) < density) ? 1 : 0;
    } else if (mode == 1) {                                // amas central
        int w = PANEL_W / 2, h = PANEL_H / 2, ox = (PANEL_W - w) / 2, oy = (PANEL_H - h) / 2;
        for (int y = 0; y < h; y++) for (int x = 0; x < w; x++)
            if (random(100) < density + 15) golCur[(y + oy) * PANEL_W + (x + ox)] = 1;
    } else {                                               // plusieurs planeurs
        static const int8_t GLI[5][2] = { {1,0},{2,1},{0,2},{1,2},{2,2} };
        for (int g = 0; g < 6; g++) {
            int ox = random(PANEL_W - 3), oy = random(PANEL_H - 3);
            for (int c = 0; c < 5; c++) golCur[(oy + GLI[c][1]) * PANEL_W + (ox + GLI[c][0])] = 1;
        }
    }
}
void initGOL() { golSeed(); memset(golHeat, 0, sizeof(golHeat)); golNextGen = 0; golStale = 0; golPrevPop = -1; golLastVar = inVariant; }

void golStep() {
    static uint8_t nxt[PANEL_W * PANEL_H];
    int pop = 0;
    for (int y = 0; y < PANEL_H; y++)
        for (int x = 0; x < PANEL_W; x++) {
            int n = 0;
            for (int dy = -1; dy <= 1; dy++)
                for (int dx = -1; dx <= 1; dx++) {
                    if (!dx && !dy) continue;
                    int xx = x + dx, yy = y + dy;
                    if (xx < 0) xx += PANEL_W; else if (xx >= PANEL_W) xx -= PANEL_W;   // tore
                    if (yy < 0) yy += PANEL_H; else if (yy >= PANEL_H) yy -= PANEL_H;
                    n += golCur[yy * PANEL_W + xx];
                }
            int i = y * PANEL_W + x;
            uint8_t a = (golCur[i] ? (n == 2 || n == 3) : (n == 3)) ? 1 : 0;
            nxt[i] = a; pop += a;
        }
    memcpy(golCur, nxt, sizeof(golCur));
    if (pop == golPrevPop || pop < 8) golStale++; else golStale = 0;   // stagnation / extinction
    golPrevPop = pop;
    if (golStale > 40) { golSeed(); golStale = 0; }
}

void renderGOL() {
    uint32_t now = millis();
    // Bouton 3 (variante) = RESET de la vie : nouveau semis immediat (le type de
    // semis suit aussi la variante : soupe / amas central / planeurs).
    if (inVariant != golLastVar) {
        golSeed(); memset(golHeat, 0, sizeof(golHeat));
        golNextGen = 0; golStale = 0; golPrevPop = -1; golLastVar = inVariant;
    }
    uint32_t genMs = 60 + (uint32_t)((1.0f - inPot / 255.0f) * 300.0f);     // POT = vitesse (cadence)
    if (now >= golNextGen) { golStep(); golNextGen = now + genMs; }
    for (int i = 0; i < PANEL_W * PANEL_H; i++) {
        if (golCur[i]) golHeat[i] = 255;
        else golHeat[i] = (golHeat[i] > 24) ? golHeat[i] - 24 : 0;        // fondu des mortes
    }
    for (int y = 0; y < PANEL_H; y++)
        for (int x = 0; x < PANEL_W; x++) {
            uint8_t v = golHeat[y * PANEL_W + x];
            if (v) putG(x, y, v);                                         // gris pur
        }
}

// ═══════════════════════════════════════════════════════════════════════════
//  RUBAN LED WS2812 (cadre synchronise avec l'image)
// ═══════════════════════════════════════════════════════════════════════════
#if LED_STRIP_ENABLE
enum LedSide { SIDE_LEFT, SIDE_TOP, SIDE_RIGHT, SIDE_BOTTOM };
static const uint8_t ledOrder[4]   = LED_SIDE_ORDER;    // cotes dans l'ordre du cablage
static const uint8_t ledReverse[4] = LED_SIDE_REVERSE;  // 1 = cote pris a l'envers

void initStrip() {
    FastLED.addLeds<LED_STRIP_TYPE, LED_STRIP_PIN, LED_STRIP_ORDER>(gStrip, LED_STRIP_COUNT);
    FastLED.setBrightness(LED_STRIP_BRIGHT);
    FastLED.clear(true);
    Serial.printf("[RUBAN] WS2812 : %d LED (%d/cote, cadre) sur GPIO%d\n",
                  LED_STRIP_COUNT, LED_PER_SIDE, LED_STRIP_PIN);
}

// Couleur d'une bande de bord : pixel le PLUS lumineux dans une fine bande du
// framebuffer, avec un gain de reactivite. side = quel bord, b = numero de bande
// dans le SENS NATUREL (GAUCHE/DROITE : haut->bas ; HAUT/BAS : gauche->droite).
static CRGB edgeColor(uint8_t side, int b) {
    int x0, x1, y0, y1;
    if (side == SIDE_LEFT || side == SIDE_RIGHT) {
        y0 = (b * PANEL_H) / LED_PER_SIDE;  y1 = ((b + 1) * PANEL_H) / LED_PER_SIDE;
        x0 = (side == SIDE_LEFT) ? 0 : (PANEL_W - LED_EDGE_DEPTH);
        x1 = (side == SIDE_LEFT) ? LED_EDGE_DEPTH : PANEL_W;
    } else {
        x0 = (b * PANEL_W) / LED_PER_SIDE;  x1 = ((b + 1) * PANEL_W) / LED_PER_SIDE;
        y0 = (side == SIDE_TOP) ? 0 : (PANEL_H - LED_EDGE_DEPTH);
        y1 = (side == SIDE_TOP) ? LED_EDGE_DEPTH : PANEL_H;
    }
    uint8_t br = 0, bg = 0, bb = 0; int bestLum = -1;
    for (int y = y0; y < y1; y++)
        for (int x = x0; x < x1; x++) {
            int i = y * PANEL_W + x;
            int lum = FBr[i] + FBg[i] + FBb[i];
            if (lum > bestLum) { bestLum = lum; br = FBr[i]; bg = FBg[i]; bb = FBb[i]; }
        }
    return CRGB(qadd8(br, scale8(br, LED_STRIP_GAIN)),   // gain : accentue sans saturer
                qadd8(bg, scale8(bg, LED_STRIP_GAIN)),
                qadd8(bb, scale8(bb, LED_STRIP_GAIN)));
}

// Le cadre REFLETE les bords de l'image. Un leger lissage temporel (nblend) evite
// le clignotement. Le SENS de l'effet apparait tout seul : une bande qui descend
// a l'ecran descend sur les LED du bord concerne.
void renderStrip() {
    // MOTS : le ruban ne reflete pas l'image. Un HALO permanent sur les deux cotes
    // GAUCHE et DROITE, mais seulement sur les 3 LED CENTRALES de chaque cote, qui
    // PULSENT (respiration lente). Le reste du cadre (haut/bas + extremites) reste
    // eteint. Le halo est TOUJOURS present des deux cotes ; seule sa luminosite varie.
    if (curEffect == EFF_MOTS) {
        float   pulse = 0.5f + 0.5f * sinf(millis() * 0.004f);   // respiration ~1.6 s
        uint8_t hv    = (uint8_t)(40 + pulse * 185);             // jamais tout a fait nul
        uint8_t r, g, b; shade(0, hv, r, g, b);                  // blanc teintable comme les effets
        const int c = (LED_PER_SIDE - 3) / 2;                    // 1re des 3 LED centrales
        for (int k = 0; k < 4; k++) {
            uint8_t side = ledOrder[k];
            bool haloSide = (side == SIDE_LEFT || side == SIDE_RIGHT);
            int base = k * LED_PER_SIDE;
            for (int j = 0; j < LED_PER_SIDE; j++) {
                bool lit = haloSide && (j >= c && j < c + 3);    // 3 LED centrales du cote
                nblend(gStrip[base + j], lit ? CRGB(r, g, b) : CRGB(0, 0, 0), 90);
            }
        }
        FastLED.show();
        return;
    }

    for (int k = 0; k < 4; k++) {              // k = position du cote dans le cablage
        uint8_t side = ledOrder[k];
        int base = k * LED_PER_SIDE;
        for (int b = 0; b < LED_PER_SIDE; b++) {
            int within = ledReverse[k] ? (LED_PER_SIDE - 1 - b) : b;
            nblend(gStrip[base + within], edgeColor(side, b), 160);
        }
    }

    // HALO du CUBE : l'effet CUBE est centre, donc les bords sont normalement
    // sombres. Ici on fait DEBORDER le halo du cube sur le cadre : tout le ruban
    // respire, synchronise avec l'expansion des carres (cubePh). Ca entoure la
    // matrice d'une lueur qui pulse au rythme du cube.
    if (curEffect == EFF_CUBE) {
        float pulse = 0.5f + 0.5f * sinf(cubePh * 0.9f);            // respiration lente du halo
        uint8_t hv = (uint8_t)(45 + pulse * 170);                  // lueur de fond jamais tout a fait nulle
        uint8_t r, g, b; shade(0, hv, r, g, b);                     // teintable comme les effets
        for (int i = 0; i < LED_STRIP_COUNT; i++)
            nblend(gStrip[i], CRGB(r, g, b), 200);                  // recouvre la lecture de bord
    }

    // HALO de la BOULE : effet centre -> le cadre respire au rythme de la boule
    // (phase lente bPh[2]), pour prolonger la boule d'energie sur tout le pourtour.
    if (curEffect == EFF_BOULE) {
        float pulse = 0.5f + 0.5f * sinf(bPh[2]);                   // synchro respiration boule
        uint8_t hv = (uint8_t)(40 + pulse * 175);
        uint8_t r, g, b; shade(0, hv, r, g, b);
        for (int i = 0; i < LED_STRIP_COUNT; i++)
            nblend(gStrip[i], CRGB(r, g, b), 200);
    }

    // HALO des QCARRES : le cadre pulse avec le mouvement des carres (somme des
    // deux phases les plus lentes), en echo a la cage d'energie centrale.
    if (curEffect == EFF_QCARRES) {
        float pulse = 0.5f + 0.5f * sinf(qPhX[3] + qPhY[2]);        // synchro mouvement des carres
        uint8_t hv = (uint8_t)(35 + pulse * 180);
        uint8_t r, g, b; shade(0, hv, r, g, b);
        for (int i = 0; i < LED_STRIP_COUNT; i++)
            nblend(gStrip[i], CRGB(r, g, b), 200);
    }

    // Glitch : quelques LED forcees a fond / eteintes, proportionnellement a
    // l'intensite du glitch (le cadre "casse" en meme temps que la matrice).
    if (glitchOn && glitchAmt > 8) {
        int n = (glitchAmt * LED_STRIP_COUNT) / 512;         // jusqu'a ~la moitie du cadre
        for (int i = 0; i < n; i++)
            gStrip[random(LED_STRIP_COUNT)] = random(2) ? CRGB(255, 255, 255) : CRGB::Black;
    }
    FastLED.show();
}
#endif

// ─── CUBE (cube central + halo floute) ───────────────────────────────────────
// Un cube central plein, d'ou naissent des carres qui s'etendent en s'estompant
// (floutage partiel en halo). Pot = taille du cube.
// (cubePh est declaree plus haut : le ruban LED s'en sert pour son halo.)
void renderCube() {
    cubePh += globalSpeed() * 0.25f;    // halo 2× plus lent
    int base = 6 + (inPot * 16) / 255;                  // pot = taille du cube
    int h = base / 2;
    for (int y = -h; y <= h; y++)                        // coeur plein
        for (int x = -h; x <= h; x++) putV(CCX + x, CCY + y, 235);
    const float period = 14.0f;                         // halo : carres qui s'etendent et s'estompent
    for (int k = 0; k < 4; k++) {
        float r = fmodf(cubePh + k * (period / 4), period);
        int side = base + (int)(r * 3.0f);
        float f  = 1.0f - r / period;
        uint8_t v = (uint8_t)(120 * f * f);
        squareOutline(CCX, CCY, side, v);
        squareOutline(CCX, CCY, side + 1, (uint8_t)(v * 0.6f));   // contour epais -> aspect floute
    }
}

// ─── LIGNE (ligne centrale suggeree par des particules qui la traversent) ────
// Des particules TRAVERSENT la ligne centrale PERPENDICULAIREMENT, chacune a une
// position ALEATOIRE le long de la ligne : elles derivent d'un cote a l'autre,
// scintillent et sont le plus VIVES au passage sur la ligne (off ~ 0), ce qui la
// fait deviner sans jamais la tracer. Arrivee au bout de sa course, la particule
// renait a une nouvelle position aleatoire. Pot = amplitude de la traversee ;
// variante = orientation (H / V).
#define LINE_PTS 80
struct LinePt { float along; float off; float vel; uint8_t ph; };
LinePt linePts[LINE_PTS];
void initLigne() {
    for (int i = 0; i < LINE_PTS; i++) {
        linePts[i].along = frand(0, PANEL_W);                 // position ALEATOIRE le long de la ligne
        linePts[i].off   = frand(-1.0f, 1.0f);                // position perpendiculaire, normalisee -1..1
        linePts[i].vel   = frand(0.006f, 0.022f) * (random(2) ? 1 : -1);   // sens/vitesse de traversee
        linePts[i].ph    = random(256);
    }
}
void renderLigne() {
    bool  vert  = (inVariant & 1);                            // variante = orientation
    float range = 3.0f + (inPot * 12.0f) / 255.0f;           // pot = amplitude de la traversee (px)
    float sp    = globalSpeed();
    static uint8_t tw = 0; tw += 2 + (uint8_t)sp;
    for (int i = 0; i < LINE_PTS; i++) {
        LinePt &p = linePts[i];
        p.off += p.vel * sp;                                  // deplacement PERPENDICULAIRE a la ligne
        if (p.off > 1.0f || p.off < -1.0f) {                 // course finie -> renaissance aleatoire
            p.along = frand(0, PANEL_W);
            p.vel   = frand(0.006f, 0.022f) * (random(2) ? 1 : -1);
            p.off   = (p.vel > 0) ? -1.0f : 1.0f;            // repart du cote oppose au sens
        }
        int off = (int)lroundf(p.off * range);
        uint8_t b = (uint8_t)(40 + (sinL(p.ph + tw) + 127) / 2);   // scintillement
        float nearC = 1.0f - fabsf(p.off);                   // 1 sur la ligne, 0 aux extremites
        uint8_t v = (uint8_t)((int)b * (0.2f + 0.8f * nearC * nearC));   // plus vive au passage
        int a = (int)lroundf(p.along);
        if (vert) putV(CCX + off, a, v);
        else      putV(a, CCY + off, v);
    }
}

// ─── CADRE (carre blanc central + particule qui circule dedans) ──────────────
// Un carre blanc centre (contour), avec une particule qui parcourt le perimetre
// interieur en laissant une trainee. Pot = taille du carre.
float cadrePh = 0;
void renderCadre() {
    cadrePh += globalSpeed();
    int S = 16 + (inPot * 46) / 255;            // pot = taille (16..62)
    squareOutline(CCX, CCY, S, 255);            // cadre blanc
    int inner = S - 4; if (inner < 4) inner = 4;
    int ih = inner / 2, perim = 4 * inner;
    for (int k = 0; k <= 8; k++) {              // particule + trainee
        float pp = fmodf(cadrePh * 2.0f - k * 1.2f, (float)perim);
        if (pp < 0) pp += perim;
        int px, py;
        if      (pp < inner)     { px = CCX - ih + (int)pp;              py = CCY - ih; }
        else if (pp < 2 * inner) { px = CCX + ih;                        py = CCY - ih + (int)(pp - inner); }
        else if (pp < 3 * inner) { px = CCX + ih - (int)(pp - 2 * inner); py = CCY + ih; }
        else                     { px = CCX - ih;                        py = CCY + ih - (int)(pp - 3 * inner); }
        putV(px, py, (uint8_t)(255 * (1.0f - (float)k / 9.0f)));
    }
}

// ─── FORME (circuit electrique orthogonal + particule) ───────────────────────
// Un trace ferme facon circuit imprime : segments horizontaux/verticaux avec
// 6-8 virages dans toutes les directions. Une particule circule le long du
// circuit. Le POT choisit le circuit. Monochrome.
struct FPt { int8_t x, y; };
// Circuits ordonnes par COMPLEXITE (6 -> 12 virages). Chaque segment est H ou V,
// et la boucle est fermee (dernier -> premier).
const FPt FORME_C0[] = { {14,14},{50,14},{50,32},{36,32},{36,50},{14,50} };                       // 6
const FPt FORME_C1[] = { {12,20},{28,20},{28,10},{44,10},{44,44},{20,44},{20,52},{12,52} };       // 8
const FPt FORME_C2[] = { {12,14},{28,14},{28,28},{20,28},{20,40},{40,40},{40,26},{52,26},{52,52},{12,52} }; // 10
const FPt FORME_C3[] = { {10,10},{24,10},{24,20},{16,20},{16,34},{38,34},{38,22},{50,22},{50,44},{30,44},{30,54},{10,54} }; // 12
const FPt FORME_C4[] = { {10,12},{22,12},{22,22},{14,22},{14,32},{30,32},{30,20},{42,20},{42,30},{52,30},{52,50},{34,50},{34,42},{10,42} }; // 14
const FPt FORME_C5[] = { {8,10},{20,10},{20,18},{12,18},{12,28},{28,28},{28,16},{40,16},{40,26},{30,26},{30,38},{50,38},{50,54},{20,54},{20,46},{8,46} }; // 16
float formePh = 0;
void renderForme() {
    formePh += globalSpeed();
    const FPt *C; int n;
    int sel = (inPot * 6) / 256;                 // pot = complexite du circuit (0..5)
    if      (sel == 0) { C = FORME_C0; n = 6;  }
    else if (sel == 1) { C = FORME_C1; n = 8;  }
    else if (sel == 2) { C = FORME_C2; n = 10; }
    else if (sel == 3) { C = FORME_C3; n = 12; }
    else if (sel == 4) { C = FORME_C4; n = 14; }
    else               { C = FORME_C5; n = 16; }
    int segLen[16]; int total = 0;               // longueurs de segments (Manhattan) + total
    for (int i = 0; i < n; i++) {
        int b = (i + 1) % n;
        segLen[i] = abs(C[b].x - C[i].x) + abs(C[b].y - C[i].y);
        total += segLen[i];
    }
    for (int i = 0; i < n; i++) {                // traces H/V du circuit (gris moyen)
        int b = (i + 1) % n;
        if (C[i].x == C[b].x) { int s = (C[b].y > C[i].y) ? 1 : -1; for (int y = C[i].y; y != C[b].y; y += s) putG(C[i].x, y, 150); }
        else                  { int s = (C[b].x > C[i].x) ? 1 : -1; for (int x = C[i].x; x != C[b].x; x += s) putG(x, C[i].y, 150); }
    }
    float pos = fmodf(formePh * 0.8f, (float)total); if (pos < 0) pos += total;
    for (int k = 0; k <= 8; k++) {               // particule qui circule + trainee
        float pp = fmodf(pos - k * 1.5f, (float)total); if (pp < 0) pp += total;
        int acc = 0, si = 0;
        while (si < n && acc + segLen[si] <= pp) { acc += segLen[si]; si++; }
        if (si >= n) si = n - 1;
        int b = (si + 1) % n;
        float ft = (segLen[si] > 0) ? (pp - acc) / segLen[si] : 0;
        int px = C[si].x + (int)lroundf((C[b].x - C[si].x) * ft);
        int py = C[si].y + (int)lroundf((C[b].y - C[si].y) * ft);
        putG(px, py, (uint8_t)(255 * (1.0f - (float)k / 9.0f)));
    }
}

// ─── BOULE (boule d'energie deformante, au centre) ───────────────────────────
// Un noyau lumineux central, gradient DOUX (beaucoup de nuances de gris) et bord
// qui ondule de façon ORGANIQUE : 4 harmoniques angulaires a frequences NON
// multiples (donc pas de boucle visible) + une texture de plasma interne lente.
// Le POT regle la VITESSE. Monochrome.
void renderBoule() {
    // Avance chaque phase et la garde dans [0, 2π) : cout de sinf() CONSTANT dans le
    // temps (pas de ralentissement quand l'effet tourne longtemps), sans saut visible.
    float d = globalSpeed() * (0.015f + (inPot / 255.0f) * 0.085f);   // pot = vitesse
    for (int i = 0; i < 6; i++) { bPh[i] += d * bFreq[i]; if (bPh[i] >= TWO_PI) bPh[i] -= TWO_PI; }
    float R = 13.0f;                                    // rayon de base (taille fixe)
    int   reach = (int)R + 9;
    for (int y = (int)CY - reach; y <= (int)CY + reach; y++) {
        if (y < 0 || y >= PANEL_H) continue;
        for (int x = (int)CX - reach; x <= (int)CX + reach; x++) {
            if (x < 0 || x >= PANEL_W) continue;
            float dx = x - CX, dy = y - CY;
            float dist = sqrtf(dx * dx + dy * dy);
            float ang  = atan2f(dy, dx);
            // Bord deforme : frequences angulaires ET temporelles non multiples
            // entre elles -> le motif ne se referme jamais (aspect organique).
            float rr = R + 2.6f * sinf(2 * ang + bPh[0])
                         + 1.9f * sinf(3 * ang - bPh[1])
                         + 1.4f * sinf(5 * ang + bPh[2])
                         + 1.0f * sinf(7 * ang - bPh[3]);
            float v;
            if (dist < rr) {                            // interieur : gradient doux
                float g = 1.0f - dist / rr;             // 1 au centre -> 0 au bord
                v = sqrtf(g);                           // remonte les gris moyens
            } else {                                    // halo exterieur qui s'estompe
                float e = dist - rr;
                v = (e < 3.0f) ? 0.5f * (1.0f - e / 3.0f) : 0.0f;
            }
            if (v <= 0.0f) continue;
            // Texture de plasma interne lente : casse la symetrie, ajoute du grain.
            float tex = 0.82f + 0.18f * sinf(dist * 0.7f - bPh[4] + 2.0f * sinf(ang * 2 + bPh[5]));
            putV(x, y, (uint8_t)constrain(v * tex * 255.0f, 0.0f, 255.0f));
        }
    }
}

// ─── QCARRES (quatre carres de tailles differentes -> boule d'energie) ───────
// Quatre CONTOURS de carres (traits, non remplis) de TAILLES DIFFERENTES, alignes
// (AUCUNE rotation), qui se TRANSLATENT dans toutes les directions (sommes de sinus
// a frequences distinctes). Les contours se croisent et se superposent -> une cage
// d'energie qui palpite. Le POT regle le RYTHME. Monochrome.
void renderQCarres() {
    // Phases bornees a [0, 2π) (voir BOULE) : framerate stable dans le temps.
    float d = globalSpeed() * (0.015f + (inPot / 255.0f) * 0.085f);   // pot = rythme
    for (int i = 0; i < 4; i++) {
        qPhX[i] += d * qFX[i]; if (qPhX[i] >= TWO_PI) qPhX[i] -= TWO_PI;
        qPhY[i] += d * qFY[i]; if (qPhY[i] >= TWO_PI) qPhY[i] -= TWO_PI;
    }
    // Par carre : demi-cote, amplitudes et phases fixes de depart.
    static const float HALF[4] = { 6.0f, 8.0f, 10.0f, 13.0f };
    static const float AX[4]   = { 7.0f, 5.0f, 8.0f, 4.0f };
    static const float AY[4]   = { 5.0f, 8.0f, 6.0f, 7.0f };
    static const float PX[4]   = { 0.0f, 2.1f, 4.0f, 1.0f };
    static const float PY[4]   = { 1.7f, 0.5f, 3.2f, 5.0f };
    float scx[4], scy[4];
    for (int i = 0; i < 4; i++) {
        scx[i] = CX + AX[i] * sinf(qPhX[i] + PX[i]);     // translation, toutes directions
        scy[i] = CY + AY[i] * sinf(qPhY[i] + PY[i]);
    }
    int reach = 21;                                      // maxHalf + maxAmplitude
    for (int y = (int)CY - reach; y <= (int)CY + reach; y++) {
        if (y < 0 || y >= PANEL_H) continue;
        for (int x = (int)CX - reach; x <= (int)CX + reach; x++) {
            if (x < 0 || x >= PANEL_W) continue;
            float acc = 0.0f;
            for (int i = 0; i < 4; i++) {
                float dm   = fmaxf(fabsf(x - scx[i]), fabsf(y - scy[i]));   // carre aligne
                float edge = fabsf(dm - HALF[i]);                           // distance au CONTOUR
                if (edge < 1.3f) acc += 1.0f - edge / 1.3f;                 // contour uniquement (doux)
            }
            if (acc > 0.0f) putV(x, y, (uint8_t)constrain(acc * 200.0f, 0.0f, 255.0f));
        }
    }
}

// ─── OISEAU (silhouette animee, 80 frames 64x64 en 1 bit) ────────────────────
// Lecture image par image d'une silhouette importee de PNG (bird_frames.h). Le
// bit vaut 1 la ou il y a l'oiseau -> pixel allume. Boucle en continu. Le POT
// regle la VITESSE de battement (images par seconde). Monochrome.
float oiseauFrame = 0;               // frame courante (fractionnaire, avance chaque image)
void initOiseau() { oiseauFrame = 0; }
void renderOiseau() {
    // Avance ~6..30 img/s selon la vitesse globale et le potard, en boucle.
    oiseauFrame += (0.12f + globalSpeed() * 0.10f + (inPot / 255.0f) * 0.35f);
    if (oiseauFrame >= BIRD_FRAMES) oiseauFrame -= BIRD_FRAMES;
    int f = (int)oiseauFrame;
    const unsigned char *frame = BIRD_DATA + (uint32_t)f * BIRD_BYTES_PER_FRAME;
    for (int y = 0; y < BIRD_H; y++) {
        for (int x = 0; x < BIRD_W; x++) {
            int i = y * BIRD_W + x;
            uint8_t byte = pgm_read_byte(&frame[i >> 3]);
            // Rotation 90° ANTIHORAIRE : source (x,y) -> ecran (y, W-1-x).
            if (byte & (0x80 >> (i & 7))) putV(y, BIRD_W - 1 - x, 255);   // bit=1 -> allume
        }
    }

    // ── Glitch AUTOMATIQUE toutes les 10 s, FURTIF (vrai glitch) : rafale courte
    //    (~80-200 ms) qui ne s'affiche QUE PAR A-COUPS (clignotement), bandes
    //    decalees en X + carres de COULEUR RE-TIRES A CHAQUE FLASH (saccade). ──
    static uint32_t oiNext = 3000, oiUntil = 0;      // 1er glitch vers 3 s
    uint32_t now = millis();
    if (now >= oiNext) { oiUntil = now + 80 + random(120); oiNext = now + 10000; }
    if (now < oiUntil && random(100) < 55) {         // ~1 frame sur 2 -> scintillement
        int bn = 1 + random(3);                      // 1-3 bandes, re-tirees a chaque flash
        for (int bi = 0; bi < bn; bi++) {
            int by = random(PANEL_H), bh = 1 + random(4), dx = random(-7, 8);
            for (int y = by; y < by + bh && y < PANEL_H; y++) {
                if (y < 0) continue;
                uint8_t tr[PANEL_W], tg[PANEL_W], tb[PANEL_W];
                for (int x = 0; x < PANEL_W; x++) {
                    int s = x - dx;
                    if (s < 0 || s >= PANEL_W) { tr[x] = tg[x] = tb[x] = 0; }
                    else { int j = y * PANEL_W + s; tr[x] = FBr[j]; tg[x] = FBg[j]; tb[x] = FBb[j]; }
                }
                for (int x = 0; x < PANEL_W; x++) { int j = y * PANEL_W + x; FBr[j] = tr[x]; FBg[j] = tg[x]; FBb[j] = tb[x]; }
            }
        }
        int sn = 1 + random(3);                      // 1-3 carres de couleur, clignotants
        for (int si = 0; si < sn; si++) {
            int sx = random(PANEL_W - 3), sy = random(PANEL_H - 3), ss = 2 + random(3);
            uint8_t r, g, b; hsv(random(256), 255, 255, r, g, b);
            for (int yy = sy; yy < sy + ss && yy < PANEL_H; yy++)
                for (int xx = sx; xx < sx + ss && xx < PANEL_W; xx++) {
                    int j = yy * PANEL_W + xx; FBr[j] = r; FBg[j] = g; FBb[j] = b;
                }
        }
    }
}

// ═══════════════════════════════════════════════════════════════════════════
//  POLICE 5x7 + EFFETS A CARACTERES (CARACT / EMPIRE)
// ═══════════════════════════════════════════════════════════════════════════
// Petite police matricielle 5 (large) x 7 (haut), indexee par ASCII 32..90
// (espace -> 'Z'). Chaque glyphe = 7 octets, bits 4..0 = 5 colonnes gauche->droite.
// Les caracteres non definis (ex. ponctuation rare) restent vides. Sert aux deux
// effets ci-dessous : une grille de caracteres (CARACT) et un texte defilant
// (EMPIRE).
const uint8_t FONT5x7[59][7] PROGMEM = {
    {0,0,0,0,0,0,0},                                    // 32 espace
    {0x04,0x04,0x04,0x04,0x04,0x00,0x04},               // 33 !
    {0,0,0,0,0,0,0},                                    // 34 "
    {0x0A,0x0A,0x1F,0x0A,0x1F,0x0A,0x0A},               // 35 #
    {0,0,0,0,0,0,0},                                    // 36 $
    {0,0,0,0,0,0,0},                                    // 37 %
    {0,0,0,0,0,0,0},                                    // 38 &
    {0,0,0,0,0,0,0},                                    // 39 '
    {0,0,0,0,0,0,0},                                    // 40 (
    {0,0,0,0,0,0,0},                                    // 41 )
    {0x00,0x04,0x15,0x0E,0x15,0x04,0x00},               // 42 *
    {0x00,0x04,0x04,0x1F,0x04,0x04,0x00},               // 43 +
    {0,0,0,0,0,0,0},                                    // 44 ,
    {0x00,0x00,0x00,0x1F,0x00,0x00,0x00},               // 45 -
    {0x00,0x00,0x00,0x00,0x00,0x06,0x06},               // 46 .
    {0x01,0x02,0x02,0x04,0x08,0x08,0x10},               // 47 /
    {0x0E,0x11,0x13,0x15,0x19,0x11,0x0E},               // 48 0
    {0x04,0x0C,0x04,0x04,0x04,0x04,0x0E},               // 49 1
    {0x0E,0x11,0x01,0x02,0x04,0x08,0x1F},               // 50 2
    {0x1F,0x02,0x04,0x02,0x01,0x11,0x0E},               // 51 3
    {0x02,0x06,0x0A,0x12,0x1F,0x02,0x02},               // 52 4
    {0x1F,0x10,0x1E,0x01,0x01,0x11,0x0E},               // 53 5
    {0x06,0x08,0x10,0x1E,0x11,0x11,0x0E},               // 54 6
    {0x1F,0x01,0x02,0x04,0x08,0x08,0x08},               // 55 7
    {0x0E,0x11,0x11,0x0E,0x11,0x11,0x0E},               // 56 8
    {0x0E,0x11,0x11,0x0F,0x01,0x02,0x0C},               // 57 9
    {0,0,0,0,0,0,0},                                    // 58 :
    {0,0,0,0,0,0,0},                                    // 59 ;
    {0x02,0x04,0x08,0x10,0x08,0x04,0x02},               // 60 <
    {0x00,0x00,0x1F,0x00,0x1F,0x00,0x00},               // 61 =
    {0x08,0x04,0x02,0x01,0x02,0x04,0x08},               // 62 >
    {0x0E,0x11,0x01,0x02,0x04,0x00,0x04},               // 63 ?
    {0,0,0,0,0,0,0},                                    // 64 @
    {0x0E,0x11,0x11,0x1F,0x11,0x11,0x11},               // 65 A
    {0x1E,0x11,0x11,0x1E,0x11,0x11,0x1E},               // 66 B
    {0x0E,0x11,0x10,0x10,0x10,0x11,0x0E},               // 67 C
    {0x1E,0x11,0x11,0x11,0x11,0x11,0x1E},               // 68 D
    {0x1F,0x10,0x10,0x1E,0x10,0x10,0x1F},               // 69 E
    {0x1F,0x10,0x10,0x1E,0x10,0x10,0x10},               // 70 F
    {0x0E,0x11,0x10,0x17,0x11,0x11,0x0F},               // 71 G
    {0x11,0x11,0x11,0x1F,0x11,0x11,0x11},               // 72 H
    {0x0E,0x04,0x04,0x04,0x04,0x04,0x0E},               // 73 I
    {0x07,0x02,0x02,0x02,0x02,0x12,0x0C},               // 74 J
    {0x11,0x12,0x14,0x18,0x14,0x12,0x11},               // 75 K
    {0x10,0x10,0x10,0x10,0x10,0x10,0x1F},               // 76 L
    {0x11,0x1B,0x15,0x15,0x11,0x11,0x11},               // 77 M
    {0x11,0x11,0x19,0x15,0x13,0x11,0x11},               // 78 N
    {0x0E,0x11,0x11,0x11,0x11,0x11,0x0E},               // 79 O
    {0x1E,0x11,0x11,0x1E,0x10,0x10,0x10},               // 80 P
    {0x0E,0x11,0x11,0x11,0x15,0x12,0x0D},               // 81 Q
    {0x1E,0x11,0x11,0x1E,0x14,0x12,0x11},               // 82 R
    {0x0F,0x10,0x10,0x0E,0x01,0x01,0x1E},               // 83 S
    {0x1F,0x04,0x04,0x04,0x04,0x04,0x04},               // 84 T
    {0x11,0x11,0x11,0x11,0x11,0x11,0x0E},               // 85 U
    {0x11,0x11,0x11,0x11,0x11,0x0A,0x04},               // 86 V
    {0x11,0x11,0x11,0x15,0x15,0x1B,0x11},               // 87 W
    {0x11,0x11,0x0A,0x04,0x0A,0x11,0x11},               // 88 X
    {0x11,0x11,0x0A,0x04,0x04,0x04,0x04},               // 89 Y
    {0x1F,0x01,0x02,0x04,0x08,0x10,0x1F},               // 90 Z
};

// Dessine un glyphe 5x7 en gris pur (niveau v) au coin (x,y). Les minuscules
// sont ramenees en majuscules ; hors table -> rien.
void drawChar(int x, int y, char c, uint8_t v) {
    if (c >= 'a' && c <= 'z') c -= 32;
    if (c < 32 || c > 90) return;
    const uint8_t *g = FONT5x7[(uint8_t)c - 32];
    for (int row = 0; row < 7; row++) {
        uint8_t bits = pgm_read_byte(&g[row]);
        for (int col = 0; col < 5; col++)
            if (bits & (0x10 >> col)) putG(x + col, y + row, v);
    }
}

// ─── CARACT (un GRAND TABLEAU de texte, survole par une camera erratique) ────
// PERSONNALISABLE : ecris ce que tu veux dans CARACT_TXT. Le texte est etale une
// fois pour toutes sur un grand tableau (enroule sur CH_BOARD_COLS colonnes), et
// les lettres NE CLIGNOTENT JAMAIS : elles sont FIXES. Le seul mouvement est une
// TRANSLATION ERRATIQUE (en diagonale) de la CAMERA au-dessus du tableau — comme
// si on promenait un cadre sur un mur de texte. Le tableau s'enroule (torique),
// donc la camera peut errer indefiniment. Pot = vitesse de la camera.
// Majuscules ASCII sans accents.
const char CARACT_TXT[] =
    "Le passé n’est pas, mais il peut se peindre,"
    "Et dans un vivant souvenir se voir ;"
    "L’avenir n’est pas, mais il peut se feindre"
    "Sous les traits brillants d’un crédule espoir !";
#define CH_CW 6
#define CH_CH 8
#define CH_BOARD_COLS 16                                    // largeur du tableau, en caracteres
float    chEX = 0, chEY = 0, chVX = 0.7f, chVY = 0.6f;      // position + vitesse de la camera
uint32_t chDirNext = 0;
void initCaract() { chEX = chEY = 0; chVX = 0.7f; chVY = 0.6f; chDirNext = 0; }
void renderCaract() {
    uint32_t now = millis();
    float sp = globalSpeed();
    // Camera : direction ERRATIQUE, mais toujours DIAGONALE (|vx| ~ |vy|).
    if (now >= chDirNext) {
        int sx = random(2) ? 1 : -1, sy = random(2) ? 1 : -1;
        chVX = sx * frand(0.5f, 1.0f);
        chVY = sy * frand(0.5f, 1.0f);
        chDirNext = now + random(400, 1100);
    }
    float camSp = 0.35f + (inPot / 255.0f) * 1.2f;          // pot = vitesse de la camera
    chEX += chVX * sp * camSp;                              // pas de gigue -> aucun tremblement des lettres
    chEY += chVY * sp * camSp;
    // Geometrie du tableau (torique).
    int len = (int)strlen(CARACT_TXT);
    int cols = CH_BOARD_COLS;
    int rows = (len + cols - 1) / cols; if (rows < 8) rows = 8;
    int boardW = cols * CH_CW, boardH = rows * CH_CH;
    float camX = wrapf(chEX, (float)boardW);
    float camY = wrapf(chEY, (float)boardH);
    // On dessine chaque case a sa position - camera, avec l'enroulement (2x2) pour
    // que les cases qui repassent par un bord reapparaissent de l'autre cote.
    for (int r = 0; r < rows; r++)
        for (int c = 0; c < cols; c++) {
            int ti = r * cols + c;
            char ch = (ti < len) ? CARACT_TXT[ti] : ' ';
            if (ch == ' ') continue;
            uint8_t v = 185 + (uint8_t)(((c * 7 + r * 13) % 5) * 12);   // 185..233, FIXE par case
            int gx0 = c * CH_CW, gy0 = r * CH_CH;
            for (int wx = 0; wx < 2; wx++)
                for (int wy = 0; wy < 2; wy++) {
                    int sx = gx0 - (int)camX + wx * boardW;
                    int sy = gy0 - (int)camY + wy * boardH;
                    if (sx > -CH_CW && sx < PANEL_W && sy > -CH_CH && sy < PANEL_H)
                        drawChar(sx, sy, ch, v);
                }
        }
}

// ─── MOTS (une particule trace les lettres, le trace s'estompe) ──────────────
// PERSONNALISABLE : mets tes mots dans MOTS_LISTE. Une particule parcourt les
// pixels des lettres d'un mot, dans l'ordre (colonne par colonne), en les
// allumant a fond ; chaque pixel allume s'ESTOMPE ensuite peu a peu. Le mot est
// donc ecrit "a la main" et, comme les premieres lettres s'effacent pendant que
// les dernieres s'ecrivent, il n'est jamais entierement present. Le mot fini (et
// presque efface), la particule enchaine le mot SUIVANT, CENTRE sur la matrice.
// Pot = vitesse d'ecriture.
const char *MOTS_LISTE[] = { "FORCE", "VIBRATION", "COHESION", "ALIGNEMENT", "EQUILIBRE", "SYNCHORNISATION" };
#define MOTS_COUNT (int)(sizeof(MOTS_LISTE) / sizeof(MOTS_LISTE[0]))
#define MOT_MAXPX  600                                      // pixels max pour un mot
uint8_t  motHeat[PANEL_W * PANEL_H];                        // chaleur (trace qui s'estompe)
uint16_t motPx[MOT_MAXPX];                                  // pixels du mot, DANS L'ORDRE de trace
int      motN = 0;                                          // nombre de pixels du mot courant
float    motPen = 0;                                        // position de la plume (index flottant)
int      motWritten = 0;                                    // pixels DEJA ecrits (repere entier, anti-trous)
int      motWord = 0;                                       // index du mot courant
uint32_t motDoneAt = 0;                                     // date de fin de trace

void motBuildWord(int w) {
    motN = 0;
    const char *s = MOTS_LISTE[w];
    int len = (int)strlen(s);
    int totalW = len * CH_CW - 1;                           // largeur du mot
    int ox = (PANEL_W - totalW) / 2;                        // centre horizontal
    int oy = (PANEL_H - 7) / 2;                             // centre vertical (glyphe 7 haut)
    for (int i = 0; i < len; i++) {
        char ch = s[i];
        if (ch >= 'a' && ch <= 'z') ch -= 32;
        if (ch < 32 || ch > 90) continue;
        const uint8_t *g = FONT5x7[(uint8_t)ch - 32];
        int gx = ox + i * CH_CW;
        for (int col = 0; col < 5; col++)                  // ordre colonne par colonne (gauche -> droite)
            for (int row = 0; row < 7; row++) {
                uint8_t bits = pgm_read_byte(&g[row]);
                if (!(bits & (0x10 >> col))) continue;
                int x = gx + col, y = oy + row;
                if (x >= 0 && x < PANEL_W && y >= 0 && y < PANEL_H && motN < MOT_MAXPX)
                    motPx[motN++] = (uint16_t)(y * PANEL_W + x);
            }
    }
    motPen = 0; motWritten = 0; motDoneAt = 0;
}
void initMots() { memset(motHeat, 0, sizeof(motHeat)); motWord = 0; motStripState = 0; motBuildWord(motWord); }
// Plateau : les MOT_HOLD derniers pixels ecrits restent a PLEINE puissance. Sur
// une dalle a faible luminosite, les valeurs basses du fondu deviennent
// invisibles et "trouent" les lettres ; en gardant la portion recente a 255, les
// lettres qu'on est en train de lire sont toujours completes et nettes. Seule la
// QUEUE (au-dela du plateau) s'estompe -> le fondu reste, mais lisible.
// Niveau du TRACE (trainee) : un peu sous 255 pour que la PARTICULE (255) ressorte
// nettement par-dessus. Assez haut pour rester lisible meme a faible luminosite.
#define MOT_TRAIL 205
void renderMots() {
    uint32_t now = millis();
    float sp = globalSpeed();
    float penSpeed = 0.6f + (inPot / 255.0f) * 2.2f;        // pot = vitesse d'ecriture (px/frame)
    if (motPen < motN) {                                    // UNE particule avance -> pose le trace
        motPen += penSpeed * sp;
        // On ecrit TOUS les pixels atteints depuis le dernier repere ENTIER : plus
        // aucun index n'est saute (le bug des "trous" venait d'un pas flottant qui
        // enjambait un pixel quand la plume tombait sur un x.5).
        int upto = (int)fminf(motPen, (float)motN);
        while (motWritten < upto) { motHeat[motPx[motWritten]] = MOT_TRAIL; motWritten++; }
        if (motPen >= motN && motDoneAt == 0) motDoneAt = now;
    }
    // Estompage UNIFORME de tout le trace : le meme fondu s'applique du DEBUT a la
    // FIN du mot (les premieres lettres s'effacent pendant qu'on ecrit les
    // dernieres). Fondu lent -> la trainee reste lisible.
    const uint8_t decay = 2;
    for (int i = 0; i < PANEL_W * PANEL_H; i++)
        if (motHeat[i]) motHeat[i] = (motHeat[i] > decay) ? motHeat[i] - decay : 0;
    for (int y = 0; y < PANEL_H; y++)                       // rendu du trace (gris pur)
        for (int x = 0; x < PANEL_W; x++) {
            uint8_t v = motHeat[y * PANEL_W + x];
            if (v) putG(x, y, v);
        }
    // LA PARTICULE : un point vif (255) en tete, plus lumineux que la trainee, qui
    // court le long des lettres. On l'etale sur 2 pixels du trace pour bien la voir.
    if (motPen < motN) {
        int idx = (int)fminf(motPen, (float)(motN - 1));
        int j   = (idx + 1 < motN) ? idx + 1 : idx;
        putG(motPx[idx] % PANEL_W, motPx[idx] / PANEL_W, 255);
        putG(motPx[j]   % PANEL_W, motPx[j]   / PANEL_W, 255);
    } else {
        // Mot fini : on ATTEND que le trace precedent ait presque disparu avant
        // d'ecrire le suivant. Sans ca les mots (tous CENTRES au meme endroit) se
        // superposent et deviennent illisibles. On enchaine donc quand la chaleur
        // restante est basse (mot precedent efface), avec une petite pause mini et
        // un plafond de securite.
        long h = 0;
        for (int i = 0; i < PANEL_W * PANEL_H; i += 5) h += motHeat[i];
        if ((h < 120 && now - motDoneAt > 400) || now - motDoneAt > 7000) {
            motWord = (motWord + 1) % MOTS_COUNT;
            motBuildWord(motWord);
        }
    }
    // Etat pour le ruban : cote DEBUT du mot pendant l'ecriture, cote OPPOSE
    // des que le mot est entierement ecrit (voir renderStrip).
    motStripState = (motPen < motN) ? 0 : 1;
}

// ─── PRESENT + GLITCH ────────────────────────────────────────────────────────
// Envoie le tampon au panneau. Le glitch est PROGRESSIF avec le potard :
//   g ~0..20   : rien (image nette) ;
//   g ~20..150 : le DECALAGE en X monte (bandes de lignes decalees) ;
//   g ~150..255: en plus, des TRAITS vifs et des POINTS parasites apparaissent.
void present(uint8_t g) {
    // Glitch TOURNE 90° anti-horaire : bandes VERTICALES decalees en Y.
    int colShift[PANEL_W];
    for (int x = 0; x < PANEL_W; x++) colShift[x] = 0;

    float shiftF = constrain((int)g - 20,  0, 130) / 130.0f;    // decalage : 0 -> plein
    float artF   = constrain((int)g - 150, 0, 105) / 105.0f;    // artefacts : apres le decalage

    if (shiftF > 0.01f) {                             // bandes VERTICALES decalees en Y
        int bands = 1 + (int)(shiftF * 5);
        int amp   = 1 + (int)(shiftF * 22);           // amplitude du decalage
        for (int b = 0; b < bands; b++) {
            int x0 = random(PANEL_W);
            int w  = random(2, 5 + (int)(shiftF * 16));
            int dy = random(-amp, amp + 1);
            for (int x = x0; x < x0 + w && x < PANEL_W; x++) colShift[x] = dy;
        }
    }

    for (int x = 0; x < PANEL_W; x++) {               // blit avec decalage par colonne
        int dy = colShift[x];
        for (int y = 0; y < PANEL_H; y++) {
            int sy = y - dy;
            uint8_t r = 0, gg = 0, bb = 0;
            if (sy >= 0 && sy < PANEL_H) { int i = sy * PANEL_W + x; r = FBr[i]; gg = FBg[i]; bb = FBb[i]; }
            matrix->drawPixelRGB888(x, y, r, gg, bb);
        }
    }

    if (artF > 0.01f) {                               // traits VERTICAUX + points
        int nBlk = (int)(artF * 5);                   // traits vifs
        for (int i = 0; i < nBlk; i++) {
            int x = random(PANEL_W), bh = random(4, PANEL_H / 3 + 4), y0 = random(PANEL_H);
            uint8_t v = random(140, 256);
            for (int y = 0; y < bh; y++) { int yy = y0 + y; if (yy < PANEL_H) matrix->drawPixelRGB888(x, yy, v, v, v); }
        }
        int nPx = (int)(artF * 110);                  // points parasites (allumes/eteints)
        for (int i = 0; i < nPx; i++) {
            uint8_t v = random(2) ? 255 : 0;
            matrix->drawPixelRGB888(random(PANEL_W), random(PANEL_H), v, v, v);
        }
    }

    matrix->flipDMABuffer();
}

// ═══════════════════════════════════════════════════════════════════════════
//  DEMO
// ═══════════════════════════════════════════════════════════════════════════
void demoUpdate() {
    static uint32_t nextSwitch   = 0;      // prochaine rotation d'effet
    static uint32_t nextLogo     = 0;      // prochaine apparition du logo
    static uint32_t logoEnd      = 0;      // fin de l'affichage logo (0 = pas de logo)
    static uint8_t  resumeEffect = EFF_ONDE; // effet interrompu, repris apres le logo
    uint32_t now = millis();

    if (nextSwitch == 0) {                 // 1re frame de demo : amorcage des minuteurs
        if (!EFF_ON[curEffect]) curEffect = nextEnabled(curEffect, +1);
        nextSwitch = now + DEMO_CYCLE_MS;
        nextLogo   = now + DEMO_LOGO_PERIOD_MS;
    }

    if (logoEnd) {
        // Logo en cours : on ne bascule rien tant qu'il n'est pas fini.
        if (now >= logoEnd) {
            logoEnd    = 0;
            curEffect  = resumeEffect;              // on reprend l'effet interrompu
            nextLogo   = now + DEMO_LOGO_PERIOD_MS; // prochain logo dans ~2 min
            nextSwitch += DEMO_LOGO_MS;            // la rotation ignore la pause du logo
            if (LOG_SERIAL) Serial.printf("[DEMO] reprise -> %s\n", EFF_NAME[curEffect]);
        }
    } else if (now >= nextLogo) {
        // Il est l'heure du logo : il interrompt l'effet en cours, quel qu'il soit.
        resumeEffect = curEffect;
        curEffect    = EFF_LOGO;
        logoEnd      = now + DEMO_LOGO_MS;
        if (LOG_SERIAL) Serial.println("[DEMO] logo");
    } else if (now >= nextSwitch) {
        curEffect  = nextEnabled(curEffect, +1);   // saute les effets desactives
        nextSwitch = now + DEMO_CYCLE_MS;
        if (LOG_SERIAL) Serial.printf("[DEMO] effet -> %s\n", EFF_NAME[curEffect]);
    }

    inSpeed = DEMO_SPEED;
    inColor = 96;
}

// ═══════════════════════════════════════════════════════════════════════════
//  SETUP / LOOP
// ═══════════════════════════════════════════════════════════════════════════
void setup() {
    Serial.begin(115200);
    delay(200);
    Serial.printf("MATRICE EFFETS - recepteur %dx%d\n", PANEL_W, PANEL_H);

    HUB75_I2S_CFG cfg(PANEL_RES_X, PANEL_RES_Y, PANEL_CHAIN);
#if SEENGREAT_VERSION == 2
    cfg.gpio.r1 = 18; cfg.gpio.g1 = 8;  cfg.gpio.b1 = 17;
    cfg.gpio.r2 = 16; cfg.gpio.g2 = 1;  cfg.gpio.b2 = 15;
    cfg.gpio.a  = 7;  cfg.gpio.b  = 48; cfg.gpio.c  = 6;
    cfg.gpio.d  = 47; cfg.gpio.e  = 2;
    cfg.gpio.clk = 5; cfg.gpio.lat = 21; cfg.gpio.oe = 4;
#else
    cfg.gpio.r1 = 37; cfg.gpio.g1 = 6;  cfg.gpio.b1 = 36;
    cfg.gpio.r2 = 35; cfg.gpio.g2 = 5;  cfg.gpio.b2 = 0;
    cfg.gpio.a  = 45; cfg.gpio.b  = 1;  cfg.gpio.c  = 48;
    cfg.gpio.d  = 2;  cfg.gpio.e  = 4;
    cfg.gpio.clk = 47; cfg.gpio.lat = 38; cfg.gpio.oe = 21;
#endif
    cfg.i2sspeed    = I2S_FAST ? HUB75_I2S_CFG::HZ_16M : HUB75_I2S_CFG::HZ_8M;
    cfg.double_buff = true;
    cfg.min_refresh_rate = MIN_REFRESH_HZ;
    cfg.setPixelColorDepthBits(COLOR_DEPTH_BITS);

    matrix = new MatrixPanel_I2S_DMA(cfg);
    matrix->begin();
    matrix->setBrightness8(GLOBAL_BRIGHTNESS);
    matrix->clearScreen();
    Serial.printf("[HUB75] rafraichissement %d Hz\n", matrix->calculated_refresh_rate);

    randomSeed(esp_random());
    buildSinLut();

#if LED_STRIP_ENABLE
    initStrip();                 // ruban WS2812 (RMT), independant du HUB75
#endif

    // Radio en dernier, une fois les panneaux lances : la radio s'ajoute a un
    // affichage deja stable, et pas l'inverse.
    remoteInit();
}

void loop() {
    static uint32_t lastFrame = 0;
    const uint32_t FRAME_MS = 20;              // ~50 images/s
    uint32_t now = millis();
    if (now - lastFrame < FRAME_MS) { delay(1); return; }
    lastFrame = now;

    mergeInputs();
    if (!remoteLive) demoUpdate();

    // (Re)initialisation d'un effet a sa prise en main (particules du CARRE,
    // phase de l'ONDE) : sans ca, revenir sur CARRE reprendrait des particules
    // parties trop loin.
    static uint8_t lastEffect = 255;
    if (curEffect != lastEffect) {
        switch (curEffect) {
            case EFF_CARRE:    initCarre();     break;
            case EFF_ONDE:     ondesPhase = 0;  break;
            case EFF_VERTICAL: initVertical();  break;
            case EFF_SPECTRE:  initSpectre();   break;
            case EFF_TUNNEL:   initTunnel();    break;
            case EFF_ECLAIRS:  nextBolt = 0; boltAge = 99; flashLvl = 0; burstLeft = 0; break;
            case EFF_VISAGE:   initVisage();    break;
            case EFF_CIEL:     initCiel();      break;
            case EFF_VBLOCKS:  initVBlocks();   break;
            case EFF_POINTS:   initPoints();    break;
            case EFF_FEN_CONTOURS: case EFF_FEN_NAPPES:
            case EFF_FEN_GRILLE: case EFF_FEN_THRESH:
                fenOX = fenOY = fenEX = fenEY = 0; fenDirNext = fenBlurUntil = fenBlurNext = 0; break;
            case EFF_VIE:      initGOL();       break;
            case EFF_CUBE:     cubePh = 0;      break;
            case EFF_LIGNE:    initLigne();     break;
            case EFF_CADRE:    cadrePh = 0;     break;
            case EFF_FORME:    formePh = 0;     break;
            case EFF_BOULE:    initBoule();     break;
            case EFF_QCARRES:  initQCarres();   break;
            case EFF_OISEAU:   initOiseau();    break;
            case EFF_CARACT:   initCaract();    break;
            case EFF_MOTS:     initMots();      break;
            case EFF_LOGO:     initLogo();      break;
            default: break;                     // OSCILLO / ZONES / STROBE : sans etat a reinitialiser
        }
        lastEffect = curEffect;
    }

    // Derive lente de la teinte de base (sans effet en monochrome).
    if (DEMO_COLOR_DRIFT || !remoteLive) { static uint8_t d = 0; if ((++d & 1) == 0) baseHue++; }

    // On efface le tampon d'image a chaque frame (les effets clairsemes en ont
    // besoin ; ceux qui repeignent tout n'y perdent rien).
    clearFB();
    // Effets tournes de 90° horaire (ligne).
    gRot = (curEffect == EFF_LIGNE);
    switch (curEffect) {
        case EFF_CARRE:    renderCarre();    break;
        case EFF_ONDE:     renderOnde();     break;
        case EFF_VERTICAL: renderVertical(); break;
        case EFF_OSCILLO:  renderOscillo();  break;
        case EFF_SPECTRE:  renderSpectre();  break;
        case EFF_ECLAIRS:  renderEclairs();  break;
        case EFF_ZONES:    renderZones();    break;
        case EFF_VISAGE:   renderVisage();   break;
        case EFF_CIEL:     renderCiel();     break;
        case EFF_VBLOCKS:  renderVBlocks();  break;
        case EFF_POINTS:   renderPoints();   break;
        case EFF_FEN_CONTOURS: renderFenContours(); break;
        case EFF_FEN_NAPPES:   renderFenNappes();   break;
        case EFF_FEN_GRILLE:   renderFenGrille();   break;
        case EFF_FEN_THRESH:   renderFenThresh();   break;
        case EFF_VIE:      renderGOL();      break;
        case EFF_CUBE:     renderCube();     break;
        case EFF_LIGNE:    renderLigne();    break;
        case EFF_CADRE:    renderCadre();    break;
        case EFF_FORME:    renderForme();    break;
        case EFF_BOULE:    renderBoule();    break;
        case EFF_QCARRES:  renderQCarres();  break;
        case EFF_OISEAU:   renderOiseau();   break;
        case EFF_CARACT:   renderCaract();   break;
        case EFF_MOTS:     renderMots();     break;
        case EFF_LOGO:     renderLogo();     break;
        case EFF_TUNNEL:   renderTunnel();   break;
        case EFF_STROBE:   renderStrobe();   break;
    }
    gRot = false;                              // ne pas laisser fuiter sur le glitch/present
    // Affichage : quand le glitch est actif, le potard en regle l'intensite de
    // façon progressive (0 = image nette). Coupe = pas de glitch.
    present(glitchOn ? glitchAmt : 0);

#if LED_STRIP_ENABLE
    renderStrip();               // accent du ruban, solidaire de l'effet en cours
#endif

    // Accuse de reception vers la manette (~2 Hz) pour sa LED de lien.
    if (remotePeerOk && now - lastPongAt > 500) { lastPongAt = now; remotePong(); }

    // Trace periodique.
    static uint32_t lastLog = 0;
    if (LOG_SERIAL && now - lastLog > 2000) {
        lastLog = now;
        Serial.printf("[ETAT] %s | manette %s | vitesse %u | couleur %u | pot %u | glitch %s(%u) | var %u\n",
                      EFF_NAME[curEffect], remoteLive ? "en ligne" : "demo",
                      inSpeed, inColor, inPot, glitchOn ? "ON" : "off", glitchAmt, inVariant);
    }
}
