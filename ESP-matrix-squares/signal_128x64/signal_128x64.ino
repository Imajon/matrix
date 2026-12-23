/*
 * SIGNAL — jeu de plateforme monochrome derange — 2 x matrice 64x64 (128x64)
 * Version : 1  (voir CHANGELOG.md ; sauvegardes dans versions/)
 *
 * Un coureur qui va vers la droite, saute et ramasse des items : les grandes
 * lignes du plateformer d'ESP-oasis-platformer, mais transposees en geometrie
 * monochrome sur les deux panneaux chaines, et avec les codes du genre tordus
 * sur cinq points assumes :
 *
 *   1. LE SOL N'EST PAS ACQUIS. P2 retourne la gravite : le plafond devient un
 *      sol. Certains passages n'ont PAS de sol du tout, il faut basculer.
 *   2. ON NE MEURT PAS D'UN COUP. Pas de vies, pas de mort instantanee : une
 *      jauge d'INTEGRITE du signal, qui descend quand on percute ou qu'on
 *      sort de l'ecran. Un mur ne bloque pas, il abime.
 *   3. LE BUG FAIT PARTIE DU JEU. A intervalles irreguliers l'image se
 *      DEREGLE (dechirure, echo, inversion, trame, sens inverse) et c'est au
 *      joueur de la RACCORDER au potentiometre pendant qu'il continue de
 *      jouer. Le dereglement est proportionnel a l'ecart de reglage : tourner
 *      dans le bon sens se VOIT immediatement, ce n'est pas un tout-ou-rien.
 *   4. LES ITEMS NE SONT PAS TOUS BONS. Un paquet corrompu (contour qui
 *      tremble) rapporte gros ET declenche un bug. A prendre ou a eviter.
 *   5. L'INTERFACE EST UN APPAREIL. Le bandeau du haut n'est pas un HUD de
 *      jeu : c'est l'accordeur, il se deregle avec le reste.
 *
 * Le decor garde la pluie du sketch pluie_pcf8575, passee en monochrome, plus
 * deux couches geometriques lointaines : trois vitesses de defilement
 * differentes pour la sensation de progression (parallaxe). La pluie tombe
 * vers le haut quand la gravite est inversee.
 *
 * ── Commandes ──────────────────────────────────────────────────────────────
 *   P1 (PCF8575) : SAUT — maintenir pour sauter plus haut
 *   P2 (PCF8575) : INVERSER LA GRAVITE (en l'air aussi : c'est le rattrapage)
 *   Potentiometre (GPIO 9) : FREQUENCE — au repos il regle la porteuse (la
 *      sinusoide de fond, purement decorative) ; pendant un bug c'est la
 *      commande d'accord, il faut amener l'aiguille dans le crochet du
 *      bandeau et l'y tenir ~0,4 s.
 *
 * ── Cablage (identique a pluie_pcf8575) ────────────────────────────────────
 *   PCF8575 : VCC->3V3, GND->GND, SDA->GPIO 11, SCL->GPIO 13, A0/A1/A2->GND.
 *   Boutons entre P1/P2 et GND, AVEC UNE RESISTANCE DE 10 kOhm VERS LE 3V3
 *   sur chaque broche : le pull-up interne du PCF8575 ne tient pas face aux
 *   panneaux LED, et une broche flottante est lue « appuyee en permanence ».
 *   Potentiometre : extremites sur 3V3 et GND, curseur sur GPIO 9, 100 nF
 *   entre curseur et GND.
 *   Buzzer optionnel entre 3V3 et P6 (le niveau BAS fait le son).
 *
 * Carte : ESP32-S3 + adaptateur Seengreat RGB Matrix Adapter Board (E).
 * Librairies : ESP32-HUB75-MatrixPanel-I2S-DMA, PCF8575 (Rob Tillaart)
 */

#include <Arduino.h>
#include <ESP32-HUB75-MatrixPanel-I2S-DMA.h>
#include <Wire.h>
#include <PCF8575.h>
#include <math.h>
#include <string.h>
#include <WiFi.h>
#include <esp_now.h>
#include <esp_wifi.h>

// ═══════════════════════════════════════════════════════════════════════════
//  REGLAGES
// ═══════════════════════════════════════════════════════════════════════════
#define SEENGREAT_VERSION 2      // revision de l'adaptateur : 1 ou 2
#define GLOBAL_BRIGHTNESS 70
#define MIN_REFRESH_HZ    120    // deux panneaux chaines : viser haut
#define COLOR_DEPTH_BITS  6      // trame plus courte -> rafraichissement plus eleve
#define I2S_FAST          false

// Monochrome : une seule luminance par pixel, teintee au moment de l'envoi.
// Blanc legerement froid facon moniteur ; mettre 255/255/255 pour du blanc pur.
#define MONO_R 220
#define MONO_G 238
#define MONO_B 255

// Sens d'affichage. Les deux panneaux de l'installation sont montes tete-beche
// par rapport au cablage de reference : on retourne l'image de 180 degres a
// l'envoi, ce qui remet le sol en bas ET le sens de course vers la droite.
// Le jeu, lui, ne sait rien de tout ca : la logique reste dans le sens normal.
// Si un seul des deux axes est faux (panneaux chaines dans l'autre ordre, par
// exemple), passer l'autre a false.
#define FLIP_X true    // miroir gauche/droite
#define FLIP_Y true    // miroir haut/bas

// Physique. Saut volontairement flottant (gravite faible, long temps de vol) :
// c'est le temps de vol, pas la hauteur, qui rend le timing confortable.
#define GRAVITY     0.22f
#define JUMP_VY     2.70f    // impulsion (toujours positive : le signe vient de la gravite)
#define HOLD_FRAMES 12       // images de gravite reduite tant que P1 est maintenu
#define HOLD_FACTOR 0.45f
#define COYOTE      5        // images de grace pour sauter apres avoir quitte le sol

#define SCROLL_MIN  0.60f    // vitesse de depart
#define SCROLL_MAX  1.15f    // vitesse au bout de la montee en difficulte
#define DIFF_SPAN   3000.0f  // distance (px) pour passer de 0 a 1 en difficulte

// Integrite du signal : remplace les vies. Tout se joue la-dessus.
#define INTEG_START     100.0f
#define HIT_COST        16.0f   // percuter un obstacle
#define FALL_COST       24.0f   // sortir de l'ecran
#define ITEM_GAIN        3.0f   // paquet sain ramasse
#define LOCK_GAIN       12.0f   // bug raccorde
#define BUG_DRAIN        0.032f // par image, module par la gravite du bug

// Accord (potentiometre). Pas de zone morte ici, contrairement a
// pluie_pcf8575 : on veut un reglage fin. Le bruit de l'ADC (~55 points sur
// 4095, soit ~0,013) est absorbe par le lissage et par la tolerance ci-dessous.
#define POT_PIN      9
#define POT_SMOOTH   0.12f
#define TUNE_TOL     0.055f  // demi-largeur du crochet (en fraction de course)
#define LOCK_FRAMES  24      // images a tenir dans le crochet pour raccorder

// Boutons / expandeur
#define I2C_SDA    11
#define I2C_SCL    13
#define I2C_FREQ   100000
#define PCF_ADDR   0x20
#define NBTN       3         // on ne surveille que P0..P2
#define BTN_JUMP   1         // P1
#define BTN_FLIP   2         // P2
#define FIXED_MASK 0x0006    // P1 + P2 (P1=0x02, P2=0x04)
#define DEBOUNCE_MAX 4       // integrateur d'anti-rebond, en images (~16 ms)
#define SETTLE_MS  1500      // aucun front pendant la mise en route des panneaux

// Buzzer sur une broche de l'expandeur (tout-ou-rien : c'est le RYTHME qui
// distingue les evenements, pas la hauteur du son).
#define BUZZ_ENABLE true
#define BUZZ_PIN    6
#define BUZZ_ON_LOW true

#define LOG_SERIAL  true     // trace des evenements de jeu sur le port serie

// ─── Manette sans fil (Nunchuk sur un autre ESP, voir nunchuk_emetteur) ─────
// ESP-NOW : trame 802.11 brute, sans box, sans association, sans pile IP.
// 2 a 5 ms d'un ESP a l'autre, et une coupure se rattrape a la trame suivante.
// Les entrees locales (P1/P2/potentiometre) restent actives en parallele :
// c'est le meme jeu, avec deux façons d'y jouer.
//
// ATTENTION : allumer la radio sur la carte qui pilote les panneaux n'est pas
// gratuit. On reste en station NON associee, canal fixe, sans economie
// d'energie et sans scan — c'est le mode le plus calme pour le DMA des
// panneaux. Si un scintillement apparait malgre tout, passer REMOTE_ENABLE a
// false remet exactement le comportement precedent, et le plan B (recepteur
// deporte relie en UART) est decrit dans PROTOCOLE-SANSFIL.md.
#define REMOTE_ENABLE      true
#define RADIO_CHANNEL      1     // DOIT etre identique dans nunchuk_emetteur.ino
#define REMOTE_TIMEOUT_MS  300   // au-dela, la manette est declaree perdue
#define REMOTE_AXIS_TUNING true  // le manche remplace le potentiometre
#define JOY_MIN 32               // butees utiles du manche (il ne va jamais
#define JOY_MAX 224              // jusqu'a 0 ni 255)
// ═══════════════════════════════════════════════════════════════════════════

// ─── Panneaux ────────────────────────────────────────────────────────────────
#define PANEL_RES_X 64
#define PANEL_RES_Y 64
#define PANEL_CHAIN 2
#define PANEL_W (PANEL_RES_X * PANEL_CHAIN)
#define PANEL_H PANEL_RES_Y

// Bandeau d'appareil en haut : l'aire de jeu commence dessous.
#define HUD_H     7
#define PLAY_TOP  HUD_H

MatrixPanel_I2S_DMA *matrix = nullptr;
PCF8575 pcf(PCF_ADDR);
bool pcfOK = false;

// ─── Tampon monochrome ───────────────────────────────────────────────────────
// Un seul octet de luminance par pixel (8 Ko) : c'est ce qui rend les
// dereglements possibles, puisqu'ils travaillent sur l'image FINIE (decalage
// de lignes, echo, inversion) au moment de l'envoi au panneau.
uint8_t fb[PANEL_W * PANEL_H];

inline void fbClear() { memset(fb, 0, sizeof(fb)); }

// Fusion par maximum : deux traits qui se croisent ne s'assombrissent pas.
inline void px(int x, int y, uint8_t v) {
    if (x < 0 || x >= PANEL_W || y < 0 || y >= PANEL_H) return;
    uint8_t &p = fb[y * PANEL_W + x];
    if (v > p) p = v;
}
// Ecriture qui ecrase : pour le bandeau, qui doit rester lisible par-dessus tout.
inline void pxSet(int x, int y, uint8_t v) {
    if (x < 0 || x >= PANEL_W || y < 0 || y >= PANEL_H) return;
    fb[y * PANEL_W + x] = v;
}

void hline(int x, int y, int w, uint8_t v) { for (int i = 0; i < w; i++) px(x + i, y, v); }
void vline(int x, int y, int h, uint8_t v) { for (int i = 0; i < h; i++) px(x, y + i, v); }
void rectFill(int x, int y, int w, int h, uint8_t v) {
    for (int j = 0; j < h; j++) for (int i = 0; i < w; i++) px(x + i, y + j, v);
}
void rectOutline(int x, int y, int w, int h, uint8_t v) {
    hline(x, y, w, v); hline(x, y + h - 1, w, v);
    vline(x, y, h, v); vline(x + w - 1, y, h, v);
}
// Losange en contour : la brique geometrique de base du jeu (joueur, items).
void diamond(int cx, int cy, int r, uint8_t v) {
    for (int i = 0; i <= r; i++) {
        int j = r - i;
        px(cx + i, cy + j, v); px(cx + i, cy - j, v);
        px(cx - i, cy + j, v); px(cx - i, cy - j, v);
    }
}

float frand(float lo, float hi) { return lo + (hi - lo) * (random(0, 10001) / 10000.0f); }

// ─── Police 3x5 ──────────────────────────────────────────────────────────────
// Trois colonnes par caractere, un bit par ligne (bit 0 = ligne du haut). Une
// police maison est indispensable : le texte doit passer par le tampon
// monochrome pour se deregler avec le reste de l'image, ce que les fonctions
// de texte de la librairie (qui ecrivent direct dans le DMA) ne permettent pas.
const uint8_t FONT[][3] = {
    {0x1F,0x11,0x1F}, {0x12,0x1F,0x10}, {0x1D,0x15,0x17}, {0x11,0x15,0x1F}, // 0 1 2 3
    {0x07,0x04,0x1F}, {0x17,0x15,0x1D}, {0x1F,0x15,0x1D}, {0x01,0x01,0x1F}, // 4 5 6 7
    {0x1F,0x15,0x1F}, {0x17,0x15,0x1F},                                     // 8 9
    {0x1F,0x05,0x1F}, {0x1F,0x15,0x1B}, {0x1F,0x11,0x11}, {0x1F,0x11,0x0E}, // A B C D
    {0x1F,0x15,0x15}, {0x1F,0x05,0x05}, {0x1F,0x11,0x1D}, {0x1F,0x04,0x1F}, // E F G H
    {0x11,0x1F,0x11}, {0x18,0x10,0x1F}, {0x1F,0x04,0x1B}, {0x1F,0x10,0x10}, // I J K L
    {0x1F,0x03,0x1F}, {0x1F,0x06,0x1F}, {0x1F,0x11,0x1F}, {0x1F,0x05,0x07}, // M N O P
    {0x1F,0x19,0x1F}, {0x1F,0x05,0x17}, {0x17,0x15,0x1D}, {0x01,0x1F,0x01}, // Q R S T
    {0x1F,0x10,0x1F}, {0x0F,0x18,0x0F}, {0x1F,0x1C,0x1F}, {0x1B,0x04,0x1B}, // U V W X
    {0x03,0x1C,0x03}, {0x19,0x15,0x13},                                     // Y Z
    {0x00,0x00,0x00}, {0x04,0x04,0x04}, {0x00,0x10,0x00}, {0x00,0x0A,0x00}, // espace - . :
    {0x00,0x17,0x00}, {0x18,0x04,0x03}, {0x04,0x0E,0x04}, {0x0A,0x04,0x0A}, // ! / + x
};
#define GLYPH_SPACE 36
#define GLYPH_DASH  37

int glyphIndex(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'z') c -= 32;
    if (c >= 'A' && c <= 'Z') return 10 + (c - 'A');
    switch (c) {
        case '-': return 37; case '.': return 38; case ':': return 39;
        case '!': return 40; case '/': return 41; case '+': return 42;
        case 'x': case '*': return 43;
        default:  return GLYPH_SPACE;
    }
}

// Largeur d'une chaine rendue (4 px par caractere : 3 + 1 d'espace).
int textW(const char *s, int scale) { return (int)strlen(s) * 4 * scale - scale; }

void drawText(int x, int y, const char *s, uint8_t v, int scale) {
    for (const char *p = s; *p; p++) {
        const uint8_t *g = FONT[glyphIndex(*p)];
        for (int c = 0; c < 3; c++)
            for (int r = 0; r < 5; r++)
                if (g[c] & (1 << r))
                    for (int sy = 0; sy < scale; sy++)
                        for (int sx = 0; sx < scale; sx++)
                            px(x + (c * scale) + sx, y + (r * scale) + sy, v);
        x += 4 * scale;
    }
}
void drawTextCentered(int y, const char *s, uint8_t v, int scale) {
    drawText((PANEL_W - textW(s, scale)) / 2, y, s, v, scale);
}

// ─── Etat general ────────────────────────────────────────────────────────────
enum GameState { ATTRACT, PLAYING, LOST };
GameState state = ATTRACT;

uint32_t frame     = 0;
uint32_t score     = 0;
uint32_t bestScore = 0;
uint16_t bugsFixed = 0;
float    integrity = INTEG_START;
float    distance  = 0;
float    scroll    = SCROLL_MIN;

// ─── Entrees ─────────────────────────────────────────────────────────────────
bool     btnState[NBTN];
bool     btnEdge[NBTN];          // front descendant non encore consomme
uint16_t activeMask = 0;
uint16_t inWord     = 0xFFFF;
uint8_t  integ[16];
int      i2cErrors  = 0;

float potFilt = 0.0f;            // valeur ADC lissee
float potNorm = 0.5f;            // 0..1, la « frequence » reglee

// Entrees fusionnees : le jeu ne lit QUE ces trois variables, sans jamais
// savoir si l'appui vient du bouton P1 pose a cote du panneau ou d'un Nunchuk
// a l'autre bout de la piece. C'est ce qui permet de changer de transport
// (ESP-NOW aujourd'hui, liaison serie demain) sans toucher a la logique.
uint8_t jumpBuf  = 0;            // memoire tampon du saut, en images
bool    pendFlip = false;
bool    heldJump = false;
#define JUMP_BUFFER 7            // un appui juste avant l'atterrissage compte

// ─── Manette sans fil ────────────────────────────────────────────────────────
#if REMOTE_ENABLE
// Copie conforme de la structure de nunchuk_emetteur.ino. Le numero de version
// est verifie a la reception : une manette restee en ancienne version est
// ignoree proprement au lieu d'envoyer des ordres incoherents.
#define PROTO_MAGIC 0x434E
#define PROTO_VER   1

typedef struct __attribute__((packed)) {
    uint16_t magic;
    uint8_t  ver;
    uint8_t  pad;
    uint32_t seq;
    uint8_t  jx, jy;
    uint8_t  buttons;      // bit0 = Z, bit1 = C
    uint8_t  cntZ, cntC;   // compteurs d'appuis
    uint8_t  ax, ay, az;
    uint8_t  flags;        // bit0 = Nunchuk present
} CtrlPacket;

typedef struct __attribute__((packed)) {
    uint16_t magic;
    uint8_t  ver;
    uint8_t  kind;         // 1 = accuse de reception
} PongPacket;

portMUX_TYPE remoteMux = portMUX_INITIALIZER_UNLOCKED;
CtrlPacket   remotePkt;              // derniere trame valide (sous verrou)
uint32_t     remoteAtMs   = 0;       // date de reception (sous verrou)
uint32_t     remoteSeq    = 0;       // pour rejeter doublons et trames en retard
uint8_t      remoteMac[6] = {0};
bool         remoteMacNew = false;   // une MAC a enregistrer comme peer
bool         remotePeerOk = false;
bool         remoteSeen   = false;   // au moins une trame depuis le demarrage
bool         remoteLive   = false;   // trame recente (calculee a chaque image)
uint8_t      prevCntZ = 0, prevCntC = 0;
uint32_t     remoteLostAt = 0;       // pour l'alerte « manette perdue »
uint32_t     remotePongAt = 0;

// Callback : execute dans la tache WiFi, PAS dans loop(). On y fait le
// minimum — verifier et recopier — et surtout aucun appel graphique ni
// esp_now_add_peer(), qui ne doivent pas s'executer depuis ce contexte.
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
    // Trame plus ancienne que la derniere vue : l'air est un canal desordonne,
    // on ne rejoue pas le passe. (Le saut d'un redemarrage d'emetteur, seq qui
    // repart a 1, est rattrape par l'ecart superieur a 1000.)
    if (p.seq > remoteSeq || (remoteSeq - p.seq) > 1000) {
        remoteSeq  = p.seq;
        remotePkt  = p;
        remoteAtMs = millis();
        if (memcmp(remoteMac, mac, 6) != 0) { memcpy(remoteMac, mac, 6); remoteMacNew = true; }
    }
    portEXIT_CRITICAL(&remoteMux);
}

void remoteInit() {
    // Station NON associee : la radio est active mais ne cherche aucun reseau.
    // Aucun scan, aucun beacon a suivre, aucune economie d'energie : c'est le
    // regime le plus previsible a cote du DMA des panneaux.
    WiFi.mode(WIFI_STA);
    WiFi.disconnect();
    esp_wifi_set_ps(WIFI_PS_NONE);
    esp_wifi_set_channel(RADIO_CHANNEL, WIFI_SECOND_CHAN_NONE);
    Serial.print("[SANS FIL] MAC du jeu : "); Serial.println(WiFi.macAddress());

    if (esp_now_init() != ESP_OK) {
        Serial.println("[SANS FIL] init ESP-NOW impossible - le jeu continue en local");
        return;
    }
    esp_now_register_recv_cb(onRemoteRecv);
    Serial.printf("[SANS FIL] a l'ecoute sur le canal %d (appairage automatique)\n", RADIO_CHANNEL);
}

// Accuse de reception periodique : sert uniquement a allumer la LED de
// l'emetteur. Deux trames par seconde, c'est indolore pour la radio.
void remotePong() {
    if (!remotePeerOk) return;
    PongPacket p = { PROTO_MAGIC, PROTO_VER, 1 };
    esp_now_send(remoteMac, (uint8_t *)&p, sizeof(p));
}
#endif  // REMOTE_ENABLE

// Fusion des entrees : appelee une fois par image, juste apres les lectures.
void mergeInputs() {
    if (jumpBuf) jumpBuf--;      // le tampon de saut vieillit d'une image
    if (btnEdge[BTN_JUMP]) { btnEdge[BTN_JUMP] = false; jumpBuf  = JUMP_BUFFER; }
    if (btnEdge[BTN_FLIP]) { btnEdge[BTN_FLIP] = false; pendFlip = true; }
    heldJump = btnState[BTN_JUMP];

#if REMOTE_ENABLE
    CtrlPacket p;
    uint32_t at;
    bool macNew;
    portENTER_CRITICAL(&remoteMux);
    p = remotePkt; at = remoteAtMs; macNew = remoteMacNew; remoteMacNew = false;
    portEXIT_CRITICAL(&remoteMux);

    // Appairage : le premier emetteur valide entendu devient LA manette. On
    // l'enregistre ici, dans loop(), et pas dans le callback radio.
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
                      remotePeerOk ? "appairee" : "non appairee (envoi impossible)");
    }

    bool wasLive = remoteLive;
    remoteLive = remoteSeen && (millis() - at) < REMOTE_TIMEOUT_MS;
    if (!remoteSeen && at != 0) {                 // toute premiere trame
        remoteSeen = true;
        prevCntZ = p.cntZ; prevCntC = p.cntC;     // pas de rafale de rattrapage
        remoteLive = true;
        if (LOG_SERIAL) Serial.println("[SANS FIL] manette en ligne");
    }
    if (wasLive && !remoteLive) {
        remoteLostAt = millis();
        if (LOG_SERIAL) Serial.println("[SANS FIL] manette perdue");
    }

    if (remoteLive) {
        // Ce sont les COMPTEURS qui font foi, pas des fronts : une trame
        // perdue ne fait donc jamais disparaitre un saut, la suivante rattrape.
        uint8_t dz = (uint8_t)(p.cntZ - prevCntZ);
        uint8_t dc = (uint8_t)(p.cntC - prevCntC);
        if (dz) { jumpBuf  = JUMP_BUFFER; prevCntZ = p.cntZ; }
        if (dc) { pendFlip = true;        prevCntC = p.cntC; }
        if (p.buttons & 0x01) heldJump = true;

        // Le manche remplace le potentiometre pour l'accord. Position
        // ABSOLUE, comme une molette : la manette se prend en main sans
        // apprentissage, et l'aiguille du bandeau suit le pouce.
        if (REMOTE_AXIS_TUNING && (p.flags & 0x01)) {
            float f = (float)(p.jx - JOY_MIN) / (float)(JOY_MAX - JOY_MIN);
            potNorm = constrain(f, 0.0f, 1.0f);
        }
    } else {
        // Manette absente ou perdue : on resynchronise les compteurs pour
        // qu'un retour de liaison ne declenche pas une salve d'appuis.
        prevCntZ = p.cntZ; prevCntC = p.cntC;
    }
#endif
}

// Le jeu consomme les entrees par ces deux fonctions, jamais par les tableaux
// de boutons : peu importe d'ou vient l'appui.
bool takeJump() { if (!jumpBuf) return false; jumpBuf = 0; return true; }
bool takeFlip() { if (!pendFlip) return false; pendFlip = false; return true; }

// ─── Buzzer ──────────────────────────────────────────────────────────────────
#define BUZZ_MAX_STEPS 8
uint16_t      buzzSeq[BUZZ_MAX_STEPS];
int           buzzLen = 0, buzzIdx = 0;
unsigned long buzzNext = 0;
bool          buzzSounding = false;

void buzzSet(bool on) {
    if (!BUZZ_ENABLE || !pcfOK || on == buzzSounding) return;
    buzzSounding = on;
    pcf.write(BUZZ_PIN, (on == BUZZ_ON_LOW) ? LOW : HIGH);
}
void buzzPlay(const uint16_t *seq, int len) {
    if (!BUZZ_ENABLE || !pcfOK) return;
    if (len > BUZZ_MAX_STEPS) len = BUZZ_MAX_STEPS;
    for (int i = 0; i < len; i++) buzzSeq[i] = seq[i];
    buzzLen = len; buzzIdx = 0;
    buzzNext = millis() + buzzSeq[0];
    buzzSet(true);
}
void buzzUpdate() {
    if (buzzIdx >= buzzLen) { buzzSet(false); return; }
    if (millis() < buzzNext) return;
    buzzIdx++;
    if (buzzIdx >= buzzLen) { buzzSet(false); return; }
    buzzSet((buzzIdx % 2) == 0);          // indices pairs = son
    buzzNext = millis() + buzzSeq[buzzIdx];
}
const uint16_t BZ_JUMP[] = { 18 };
const uint16_t BZ_FLIP[] = { 16, 40, 16 };
const uint16_t BZ_ITEM[] = { 24 };
const uint16_t BZ_HIT[]  = { 90 };
const uint16_t BZ_BUG[]  = { 40, 50, 40, 50, 40 };
const uint16_t BZ_LOCK[] = { 30, 40, 140 };
const uint16_t BZ_LOST[] = { 200, 90, 320 };

// ─── Monde : une bande de colonnes ───────────────────────────────────────────
// Le monde est decrit colonne par colonne, dans un anneau : hauteur du sol
// (depuis le bas) et hauteur du plafond (depuis le haut de l'aire de jeu).
// Cette forme rend les collisions triviales — un test par colonne sous le
// joueur — et le decor purement geometrique : chaque colonne EST un motif.
// 512 colonnes et non 256 : la generation prend de l'avance (jusqu'a ~240
// colonnes devant l'ecran), et le bug SENS fait RECULER le monde. Il faut donc
// garder derriere soi de quoi revenir en arriere sans tomber sur des colonnes
// deja recyclees.
#define WORLD_COLS 512
#define WORLD_MASK 511
uint8_t colFloor[WORLD_COLS];
uint8_t colCeil[WORLD_COLS];
uint8_t colMark[WORLD_COLS];     // 0 = rien, 1 = chevrons « bascule ici »

#define FLOOR_BASE 12            // epaisseur du sol de reference
#define CEIL_BASE  3             // epaisseur du plafond de reference
#define PLAYER_X   26            // abscisse fixe du joueur (128 px : belle avance)
#define PLAYER_W   5
#define PLAYER_H   7

float worldPos = 0;              // colonne monde alignee sur l'ecran x=0
int   genCol   = 0;              // prochaine colonne a generer
int   chunkCooldown = 0;         // empeche deux passages durs de suite

inline uint8_t floorAt(int c) { return colFloor[c & WORLD_MASK]; }
inline uint8_t ceilAt(int c)  { return colCeil[c & WORLD_MASK]; }

// Surfaces en coordonnees ecran : le sol se lit depuis le bas, le plafond
// depuis le haut de l'aire de jeu.
inline int floorSurfY(int c) { return PANEL_H - floorAt(c); }
inline int ceilSurfY(int c)  { return PLAY_TOP + ceilAt(c); }

void setCol(int c, int f, int ceilH, int mark) {
    int i = c & WORLD_MASK;
    colFloor[i] = (uint8_t)constrain(f, 0, PANEL_H - PLAY_TOP - 8);
    colCeil[i]  = (uint8_t)constrain(ceilH, 0, PANEL_H - PLAY_TOP - 8);
    colMark[i]  = (uint8_t)mark;
}

// ─── Items ───────────────────────────────────────────────────────────────────
#define MAX_ITEMS 32
struct Item { int col; int y; bool alive; bool corrupt; };
Item items[MAX_ITEMS];

void addItem(int col, int y, bool corrupt) {
    for (int i = 0; i < MAX_ITEMS; i++) if (!items[i].alive) {
        items[i].col = col; items[i].y = constrain(y, PLAY_TOP + 2, PANEL_H - 3);
        items[i].alive = true; items[i].corrupt = corrupt;
        return;
    }
}

// ─── Eclats de ramassage ─────────────────────────────────────────────────────
#define MAX_FX 8
struct Fx { float x, y; uint8_t age; bool active; };
Fx fx[MAX_FX];
void spawnFx(float x, float y) {
    for (int i = 0; i < MAX_FX; i++) if (!fx[i].active) { fx[i] = { x, y, 0, true }; return; }
}

// ─── Joueur ──────────────────────────────────────────────────────────────────
float   playerY   = 0;
float   playerVy  = 0;
bool    onGround  = false;
int8_t  gravSign  = 1;           // +1 = vers le bas, -1 = vers le haut
uint8_t holdCount = 0;
uint8_t coyote    = 0;
uint8_t invuln    = 0;           // images d'invulnerabilite apres un choc
uint8_t hitFlash  = 0;
uint16_t itemsEaten = 0;

#define TRAIL_LEN 6
float   trailY[TRAIL_LEN];
int8_t  trailG[TRAIL_LEN];       // sens de gravite au moment de la trace
uint8_t trailHead = 0;

// ─── Dereglements ────────────────────────────────────────────────────────────
// Un bug n'est pas un evenement binaire : sa gravite monte avec le temps, et
// ce qu'on voit a l'ecran est proportionnel a l'ECART entre le potentiometre
// et la frequence cible. Tourner dans le bon sens calme l'image tout de
// suite — c'est ce qui rend l'accord jouable sans mode d'emploi.
enum BugType { BUG_NONE, BUG_SHEAR, BUG_ECHO, BUG_INVERT, BUG_TRAME, BUG_SENS, BUG_COUNT };
const char *BUG_NAME[BUG_COUNT] = { "", "DECALAGE", "ECHO", "INVERSION", "TRAME", "SENS" };

BugType  bug        = BUG_NONE;
float    bugTarget  = 0.5f;      // frequence a retrouver (0..1)
uint16_t bugAge     = 0;
uint16_t lockCount  = 0;
uint32_t nextBugAt  = 0;
uint8_t  lockFlash  = 0;
uint16_t hintFrames = 0;         // « REGLE LA FREQUENCE » au tout premier bug
bool     firstBugDone = false;
uint16_t startHint  = 0;         // rappel du bouton de gravite en debut de partie

float bugSeverity() { return bug == BUG_NONE ? 0.0f : fminf(1.0f, bugAge / 90.0f); }
float bugMismatch() { return bug == BUG_NONE ? 0.0f : fabsf(potNorm - bugTarget); }
// Amplitude visible du dereglement : gravite x ecart, avec un plancher pour
// qu'un bug reste toujours perceptible meme si le curseur passe par hasard
// tout pres de la cible.
float bugAmp() {
    if (bug == BUG_NONE) return 0.0f;
    float m = fminf(1.0f, bugMismatch() / 0.45f);
    return bugSeverity() * fmaxf(0.10f, m);
}

// Prend un int et non un BugType : l'IDE Arduino insere ses prototypes
// auto-generes juste apres les #include, donc AVANT la declaration de l'enum,
// et un type maison dans une signature casserait la compilation.
void triggerBug(int t) {
    // Un seul bug a la fois, sinon l'image devient illisible. Un declenchement
    // par-dessus un bug en cours AGGRAVE celui-la : ramasser un paquet corrompu
    // pendant une panne doit couter, pas rajeunir la panne.
    if (bug != BUG_NONE) { bugAge += 45; return; }
    bug       = (BugType)t;
    bugAge    = 0;
    lockCount = 0;
    // Cible tiree loin de la position actuelle : sinon le bug se resout tout
    // seul sans que le joueur ait touche a quoi que ce soit.
    do { bugTarget = frand(0.10f, 0.90f); } while (fabsf(bugTarget - potNorm) < 0.25f);
    buzzPlay(BZ_BUG, 5);
    if (!firstBugDone) { firstBugDone = true; hintFrames = 150; }
    if (LOG_SERIAL) Serial.printf("[%lu] BUG %s cible %.2f (pot %.2f)\n",
                                  millis(), BUG_NAME[t], bugTarget, potNorm);
}

// ─── Pluie de signal (fond, parallaxe la plus rapide des trois) ──────────────
// Moitie moins de gouttes qu'au depart, plus courtes et plus sombres : la
// pluie doit rester une texture, pas un deuxieme sujet a l'ecran.
#define NUM_DROPS 20
struct Drop { float x, y, speed; uint8_t len, level; };
Drop drops[NUM_DROPS];

void spawnDrop(int i, bool spread) {
    drops[i].x     = frand(0, PANEL_W);
    drops[i].speed = frand(0.5f, 1.9f);
    drops[i].len   = (uint8_t)random(2, 6);
    drops[i].level = (uint8_t)random(28, 72);
    drops[i].y     = spread ? frand(PLAY_TOP, PANEL_H) : (gravSign > 0 ? PLAY_TOP - 8 : PANEL_H + 8);
}

void updateRain() {
    for (int i = 0; i < NUM_DROPS; i++) {
        drops[i].y += drops[i].speed * gravSign;    // la pluie suit la gravite
        drops[i].x -= scroll * 0.55f;               // parallaxe : plus lente que le sol
        if (drops[i].x < -2) drops[i].x += PANEL_W + 4;
        if (drops[i].y > PANEL_H + 10 || drops[i].y < PLAY_TOP - 10) spawnDrop(i, false);
    }
}

void drawRain() {
    for (int i = 0; i < NUM_DROPS; i++) {
        int x = (int)drops[i].x;
        for (int k = 0; k < drops[i].len; k++) {
            int y = (int)drops[i].y - k * gravSign;
            uint8_t v = (uint8_t)(drops[i].level * (1.0f - (float)k / drops[i].len));
            if (y >= PLAY_TOP) px(x, y, v);
        }
    }
}

// ─── Couches lointaines ──────────────────────────────────────────────────────
// Deliberement pauvres : le fond ne doit rien raconter, juste donner la
// profondeur. Trois vitesses suffisent a la sensation d'avancer (0,12 / 0,30 /
// 0,55 avec la pluie) — c'est l'ECART de vitesse qui se lit, pas la quantite
// de motifs. Tout ce qui remplissait l'image (grandes figures geometriques,
// onde de porteuse) a ete retire : ca entrait en concurrence avec le sol, les
// items et le joueur, qui sont les seules choses a lire vite.
void drawFarLayer() {
    int off = (int)(distance * 0.12f);
    // Poussieres tres lointaines : un point par pas de 21 px, hauteur figee
    // par un hachage donc stable d'un passage a l'autre.
    for (int k = 0; k < 7; k++) {
        int period = 147;
        int wx = k * 21 - off;
        int cx = ((wx % period) + period) % period;
        if (cx >= PANEL_W) continue;
        int cy = PLAY_TOP + 6 + ((k * 29) % 34);
        px(cx, cy, 16);
    }
}

void drawMidLayer() {
    int off = (int)(distance * 0.30f);
    for (int x = 0; x < PANEL_W; x++) {
        int w = x + off;
        // Une seule trame : des pointilles verticaux tous les 32 px. Assez
        // pour que le defilement se voie, assez discret pour disparaitre des
        // qu'on regarde le joueur.
        if ((w % 32) == 0) for (int y = PLAY_TOP + 4; y < PANEL_H - 4; y += 7) px(x, y, 14);
    }
}

// ─── Generation du monde ─────────────────────────────────────────────────────
float diff01() { return constrain(distance / DIFF_SPAN, 0.0f, 1.0f); }

// Bornes physiques, exactement comme dans oasis_platformer : on ne genere que
// du franchissable. Hauteur max d'un saut = v^2/2g, temps de vol = 2v/g, et la
// portee horizontale depend de la vitesse de defilement du moment.
float maxJumpHeight() { return (JUMP_VY * JUMP_VY) / (2.0f * GRAVITY); }   // ~16.6 px
float airtimeFrames() { return 2.0f * JUMP_VY / GRAVITY; }                 // ~24.5 images
// Un trou plus large que ca ne laisse plus de vraie fenetre de saut. Plafonne
// a 15 px : au-dela il faut basculer la gravite, et c'est alors annonce par
// des chevrons (colMark) — jamais une surprise.
int maxHole() { return (int)fmaxf(6.0f, fminf(airtimeFrames() * scroll - 8.0f, 15.0f)); }

void genPlain(int len, int fh) {
    for (int i = 0; i < len; i++) setCol(genCol + i, fh, CEIL_BASE, 0);
    genCol += len;
}

void genHole(int w, int fh) {
    for (int i = 0; i < w; i++) setCol(genCol + i, 0, CEIL_BASE, 0);
    addItem(genCol + w / 2, PANEL_H - fh - 9, false);
    genCol += w;
}

// Pilier a franchir : le sol monte d'un cran sur quelques colonnes. La hauteur
// reste sous la hauteur de saut, moins une marge.
void genPillar(int fh) {
    int w = random(3, 7);
    int h = fh + random(5, (int)(maxJumpHeight() - 5));
    for (int i = 0; i < w; i++) setCol(genCol + i, h, CEIL_BASE, 0);
    addItem(genCol + w + 2, PANEL_H - h - random(4, 9), random(100) < 16);
    genCol += w;
}

// Escalier : on progresse en hauteur, marche par marche.
void genStairs(int fh) {
    int steps = 2 + random(0, 2);
    int h = fh;
    for (int s = 0; s < steps; s++) {
        h += random(4, 7);
        int w = random(6, 11);
        for (int i = 0; i < w; i++) setCol(genCol + i, h, CEIL_BASE, 0);
        addItem(genCol + w / 2, PANEL_H - h - 4, false);
        genCol += w;
    }
    for (int s = 0; s < steps; s++) {                 // et on redescend
        h -= random(4, 7);
        if (h < fh) h = fh;
        int w = random(5, 9);
        for (int i = 0; i < w; i++) setCol(genCol + i, h, CEIL_BASE, 0);
        genCol += w;
    }
}

// Dents au plafond : rien a sauter, mais interdiction de basculer ici. C'est
// le contrepoids de la gravite inversee : elle n'est pas gratuite.
void genTeeth(int fh) {
    int n = 3 + random(0, 3);
    for (int t = 0; t < n; t++) {
        int w = random(4, 8), h = CEIL_BASE + random(6, 14);
        for (int i = 0; i < w; i++) setCol(genCol + i, fh, h, 0);
        genCol += w;
        int gap = random(6, 11);
        for (int i = 0; i < gap; i++) setCol(genCol + i, fh, CEIL_BASE, 0);
        if (random(100) < 55) addItem(genCol + gap / 2, PANEL_H - fh - random(5, 12), false);
        genCol += gap;
    }
}

// Le passage signature : plus de sol du tout sur une longueur qu'aucun saut ne
// franchit. Le plafond, lui, est plat et net. Il FAUT inverser la gravite et
// courir au plafond. Chevrons a l'entree pour l'annoncer.
void genFlipRun() {
    int w = 34 + random(0, 26);
    for (int i = 0; i < 6; i++) setCol(genCol + i, FLOOR_BASE, CEIL_BASE, 1);
    genCol += 6;
    for (int i = 0; i < w; i++) setCol(genCol + i, 0, CEIL_BASE + 2, 0);
    // Items sur le trajet du plafond ; un sur deux plus bas, pour obliger a
    // sauter « vers le bas » une fois la gravite retournee.
    for (int k = 8; k < w - 6; k += 11)
        addItem(genCol + k, PLAY_TOP + CEIL_BASE + 6 + ((k / 11) & 1 ? 9 : 0), random(100) < 20);
    genCol += w;
    for (int i = 0; i < 10; i++) setCol(genCol + i, FLOOR_BASE, CEIL_BASE, 1);
    genCol += 10;
}

// Couloir : sol et plafond se resserrent. On passe tout droit, mais l'espace
// devient etroit -> plus de place pour l'erreur de saut.
void genTube(int fh) {
    int w = 22 + random(0, 16);
    int f = fh + random(3, 9), c = CEIL_BASE + random(6, 12);
    for (int i = 0; i < w; i++) setCol(genCol + i, f, c, 0);
    addItem(genCol + w / 2, PANEL_H - f - 5, random(100) < 25);
    genCol += w;
}

void generateChunk() {
    float d = diff01();
    int fh = FLOOR_BASE;

    if (chunkCooldown > 0) { chunkCooldown--; genPlain(random(14, 24), fh); return; }

    int roll = random(100);
    int pHole  = 18 + (int)(d * 14);
    int pPill  = 16 + (int)(d * 10);
    int pStair = 10;
    int pTeeth = 10 + (int)(d * 8);
    int pFlip  = 10 + (int)(d * 8);
    int pTube  = 8  + (int)(d * 6);

    if      ((roll -= pHole)  < 0) { genHole(random(6, maxHole() + 1), fh); genPlain(random(12, 22), fh); }
    else if ((roll -= pPill)  < 0) { genPillar(fh); genPlain(random(10, 18), fh); }
    else if ((roll -= pStair) < 0) { genStairs(fh); chunkCooldown = 1; }
    else if ((roll -= pTeeth) < 0) { genTeeth(fh); chunkCooldown = 1; }
    else if ((roll -= pFlip)  < 0) { genFlipRun(); chunkCooldown = 2; }
    else if ((roll -= pTube)  < 0) { genTube(fh); chunkCooldown = 1; }
    else {
        int w = random(16, 30);
        genPlain(w, fh);
        if (random(100) < 55) addItem(genCol - w / 2, PANEL_H - fh - random(4, 14), random(100) < 12);
    }
}

// ─── Reprise du signal ───────────────────────────────────────────────────────
// Sortir de l'ecran ne tue pas : on coule une passerelle sous le joueur et on
// l'y repose. C'est la traduction en jeu de « le signal se retablit ».
void resync() {
    for (int i = -4; i < 26; i++) {
        int c = (int)worldPos + PLAYER_X + i;
        if (c < genCol) setCol(c, FLOOR_BASE, CEIL_BASE, 0);
    }
    gravSign = 1;
    playerY  = PANEL_H - FLOOR_BASE - PLAYER_H;
    playerVy = 0;
    onGround = true;
    invuln   = 50;
    hitFlash = 8;
}

void resetGame() {
    score = 0; bugsFixed = 0; itemsEaten = 0;
    integrity = INTEG_START;
    distance = 0; scroll = SCROLL_MIN;
    worldPos = 0; genCol = 0; chunkCooldown = 0;
    bug = BUG_NONE; bugAge = 0; lockCount = 0; lockFlash = 0;
    firstBugDone = false; hintFrames = 0;
    startHint = 260;                         // ~4 s : le temps de la piste plate
    nextBugAt = frame + 420;                 // premier bug apres ~7 s de jeu
    gravSign = 1; playerVy = 0; holdCount = 0; coyote = 0; invuln = 0; hitFlash = 0;

    for (int i = 0; i < MAX_ITEMS; i++) items[i].alive = false;
    for (int i = 0; i < MAX_FX; i++)    fx[i].active   = false;

    genPlain(70, FLOOR_BASE);                // piste d'apprentissage
    while (genCol < PANEL_W + 80) generateChunk();

    playerY = PANEL_H - FLOOR_BASE - PLAYER_H;
    for (int i = 0; i < TRAIL_LEN; i++) { trailY[i] = playerY; trailG[i] = 1; }
    for (int i = 0; i < NUM_DROPS; i++) spawnDrop(i, true);
}

// ─── Physique et regles ──────────────────────────────────────────────────────
// Surface la plus contraignante sous (ou au-dessus de) le joueur, sur toute sa
// largeur : c'est ce qui fait qu'un pilier arrete la chute des qu'un seul
// pixel de pied le touche.
int spanFloorY() {
    int best = PANEL_H + 99;
    int c0 = (int)worldPos + PLAYER_X;
    for (int i = 0; i < PLAYER_W; i++) {
        if (floorAt(c0 + i) == 0) continue;
        int y = floorSurfY(c0 + i);
        if (y < best) best = y;
    }
    return best;                                   // PANEL_H+99 = pas de sol
}
int spanCeilY() {
    int best = PLAY_TOP - 99;
    int c0 = (int)worldPos + PLAYER_X;
    for (int i = 0; i < PLAYER_W; i++) {
        int y = ceilSurfY(c0 + i);
        if (ceilAt(c0 + i) == 0) y = PLAY_TOP;
        if (y > best) best = y;
    }
    return best;
}

void damage(float cost) {
    if (invuln) return;
    integrity -= cost;
    invuln   = 26;
    hitFlash = 8;
    buzzPlay(BZ_HIT, 1);
    if (LOG_SERIAL) Serial.printf("[%lu] CHOC -%.0f  integrite %.0f\n", millis(), cost, integrity);
}

void updatePlayer() {
    // 1) Saut. Le maintien allege la gravite quelques images : la hauteur du
    //    saut devient dosable avec un seul bouton.
    bool grounded = onGround || coyote > 0;
    if (grounded && takeJump()) {
        playerVy  = -JUMP_VY * gravSign;
        onGround  = false;
        coyote    = 0;
        holdCount = HOLD_FRAMES;
        buzzPlay(BZ_JUMP, 1);
    }

    // 2) Bascule de gravite, autorisee EN L'AIR : c'est a la fois le deuxieme
    //    verbe du jeu et le filet de rattrapage au-dessus d'un trou.
    if (takeFlip()) {
        gravSign = -gravSign;
        onGround = false;
        holdCount = 0;
        if (playerVy * gravSign > 0) playerVy *= 0.35f;   // amorti a la bascule
        buzzPlay(BZ_FLIP, 3);
    }

    // 3) Integration verticale
    float g = GRAVITY;
    if (holdCount > 0 && heldJump && playerVy * gravSign < 0) { g *= HOLD_FACTOR; holdCount--; }
    else holdCount = 0;
    playerVy += g * gravSign;
    float nextY = playerY + playerVy;

    // 4) Pose sur la surface courante (sol OU plafond selon le sens de gravite)
    bool wasGround = onGround;
    onGround = false;
    if (gravSign > 0) {
        int s = spanFloorY();
        if (s < PANEL_H + 50) {
            float footNow = playerY + PLAYER_H, footNext = nextY + PLAYER_H;
            if (footNow <= s + 1.5f && footNext >= s) { nextY = s - PLAYER_H; playerVy = 0; onGround = true; }
        }
        int c = spanCeilY();                        // tete dans le plafond
        if (nextY < c) { nextY = c; if (playerVy < 0) playerVy = 0; }
    } else {
        int s = spanCeilY();
        float headNow = playerY, headNext = nextY;
        if (headNow >= s - 1.5f && headNext <= s) { nextY = s; playerVy = 0; onGround = true; }
        int f = spanFloorY();                       // pieds dans le sol
        if (f < PANEL_H + 50 && nextY + PLAYER_H > f) { nextY = f - PLAYER_H; if (playerVy > 0) playerVy = 0; }
    }
    playerY = nextY;
    coyote = onGround ? COYOTE : (coyote ? coyote - 1 : 0);
    if (onGround && !wasGround) holdCount = 0;

    // 5) Percussion. Un obstacle qui arrive par la droite ne BLOQUE pas : il
    //    abime le signal et repousse le joueur sur son sommet. Le flux du jeu
    //    n'est jamais casse, c'est la jauge qui encaisse.
    int s = spanFloorY();
    if (gravSign > 0 && s < PANEL_H + 50 && playerY + PLAYER_H > s + 2.5f) {
        playerY = s - PLAYER_H; playerVy = 0; onGround = true; damage(HIT_COST);
    }
    int cy = spanCeilY();
    if (gravSign < 0 && playerY < cy - 2.5f) {
        playerY = cy; playerVy = 0; onGround = true; damage(HIT_COST);
    }

    // 6) Sortie d'ecran : pas de mort, mais la note est salee.
    if (playerY > PANEL_H + 2 || playerY + PLAYER_H < PLAY_TOP - 2) {
        integrity -= FALL_COST;
        buzzPlay(BZ_HIT, 1);
        if (LOG_SERIAL) Serial.printf("[%lu] HORS SIGNAL -%.0f\n", millis(), FALL_COST);
        resync();
    }

    // 7) Trainee
    trailHead = (trailHead + 1) % TRAIL_LEN;
    trailY[trailHead] = playerY;
    trailG[trailHead] = gravSign;
    if (invuln)   invuln--;
    if (hitFlash) hitFlash--;
}

void updateItems() {
    for (int i = 0; i < MAX_ITEMS; i++) {
        if (!items[i].alive) continue;
        int sx = items[i].col - (int)worldPos;
        if (sx < -4) { items[i].alive = false; continue; }
        bool hitX = sx >= PLAYER_X - 2 && sx <= PLAYER_X + PLAYER_W + 1;
        bool hitY = items[i].y >= playerY - 2 && items[i].y <= playerY + PLAYER_H + 1;
        if (!hitX || !hitY) continue;

        items[i].alive = false;
        spawnFx(sx, items[i].y);
        if (items[i].corrupt) {
            // Paquet corrompu : gros gain, mais l'appareil se deregle.
            score += 40;
            triggerBug(random(BUG_SHEAR, BUG_COUNT));
        } else {
            score += 10;
            itemsEaten++;
            integrity = fminf(INTEG_START, integrity + ITEM_GAIN);
            buzzPlay(BZ_ITEM, 1);
        }
    }
    for (int i = 0; i < MAX_FX; i++) if (fx[i].active && ++fx[i].age > 9) fx[i].active = false;
}

// Vie d'un bug : il vieillit, il ronge l'integrite, et il se resout quand
// l'aiguille reste dans le crochet assez longtemps.
void updateBug() {
    if (bug == BUG_NONE) {
        if (frame >= nextBugAt) {
            triggerBug(random(BUG_SHEAR, BUG_COUNT));
        }
        return;
    }
    bugAge++;
    integrity -= BUG_DRAIN * bugSeverity() * (0.35f + bugMismatch());

    if (bugMismatch() < TUNE_TOL) lockCount++;
    else if (lockCount > 0)       lockCount--;      // decroit, ne s'effondre pas

    if (lockCount >= LOCK_FRAMES) {
        bug = BUG_NONE;
        bugsFixed++;
        score += 50;
        integrity = fminf(INTEG_START, integrity + LOCK_GAIN);
        lockFlash = 12;
        lockCount = 0;
        buzzPlay(BZ_LOCK, 3);
        // Accalmie : d'autant plus courte que la partie avance.
        nextBugAt = frame + (uint32_t)(random(300, 620) - diff01() * 180);
        if (LOG_SERIAL) Serial.printf("[%lu] RACCORDE (%u bugs)\n", millis(), bugsFixed);
    }
}

void updateWorld() {
    float sp = scroll;
    // Bug SENS : le defilement s'inverse tant que ce n'est pas raccorde. On ne
    // recule jamais au-dela de ce que l'anneau garde en memoire.
    if (bug == BUG_SENS) {
        sp = -scroll * (0.35f + 0.55f * bugAmp());
        if (worldPos + sp < genCol - WORLD_COLS + PANEL_W + 8) sp = 0;
    }
    // Bug TRAME : le monde avance par a-coups (une image sur trois figee).
    if (bug == BUG_TRAME && (frame % 3) == 0) sp *= 0.15f;

    worldPos += sp;
    if (sp > 0) distance += sp;
    scroll = SCROLL_MIN + (SCROLL_MAX - SCROLL_MIN) * diff01();

    while (genCol < (int)worldPos + PANEL_W + 40) generateChunk();
}

// ─── Rendu du monde ──────────────────────────────────────────────────────────
// Sol et plafond ne sont pas des blocs pleins : une arete claire, puis une
// trame en diagonale calee sur les COLONNES DU MONDE (pas sur l'ecran), donc
// qui defile avec le decor. C'est ce qui donne la matiere geometrique.
void drawTerrain() {
    int base = (int)worldPos;
    for (int x = 0; x < PANEL_W; x++) {
        int c  = base + x;
        int fh = floorAt(c), ch = ceilAt(c);

        if (fh > 0) {
            int top = PANEL_H - fh;
            px(x, top, 235);                                  // arete
            for (int y = top + 1; y < PANEL_H; y++) {
                int k = (c + y) & 3;
                px(x, y, k == 0 ? 70 : (k == 2 ? 26 : 10));
            }
            if ((c & 7) == 0) vline(x, top + 2, 3, 120);       // rythme vertical
        }
        if (ch > 0) {
            int bot = PLAY_TOP + ch - 1;
            px(x, bot, 200);
            for (int y = PLAY_TOP; y < bot; y++) {
                int k = (c - y) & 3;
                px(x, y, k == 0 ? 55 : 12);
            }
        }
        // Chevrons « bascule ici » a l'entree d'un passage sans sol.
        if (colMark[c & WORLD_MASK]) {
            int y0 = PANEL_H - FLOOR_BASE - 12 + (int)((frame / 3) % 6);
            int m  = ((c >> 1) & 3);
            if (m == 0) { px(x, y0, 150); px(x + 1, y0 + 1, 150); px(x - 1, y0 + 1, 150); }
        }
    }
}

void drawItems() {
    for (int i = 0; i < MAX_ITEMS; i++) {
        if (!items[i].alive) continue;
        int x = items[i].col - (int)worldPos, y = items[i].y;
        if (x < -3 || x > PANEL_W + 3) continue;
        if (items[i].corrupt) {
            // Contour qui tremble : le paquet corrompu s'annonce, on choisit.
            int j = (int)(sinf(frame * 0.5f + i) * 1.6f);
            rectOutline(x - 2 + j, y - 2, 5, 5, (frame & 2) ? 255 : 90);
            px(x + j, y, 255);
        } else {
            uint8_t v = 170 + (uint8_t)(70 * sinf(frame * 0.18f + i));
            diamond(x, y, 2, v);
            px(x, y, 255);
        }
    }
    for (int i = 0; i < MAX_FX; i++) {
        if (!fx[i].active) continue;
        int r = 1 + fx[i].age / 2;
        uint8_t v = 255 - fx[i].age * 26;
        diamond((int)fx[i].x, (int)fx[i].y, r, v);
    }
}

void drawPlayer() {
    int py = (int)playerY;
    int cx = PLAYER_X + PLAYER_W / 2, cy = py + PLAYER_H / 2;

    // Trainee : des contours fantomes derriere le joueur. En saut ils dessinent
    // l'arc parcouru, ce qui rend la trajectoire lisible d'un coup d'oeil.
    for (int t = 1; t < TRAIL_LEN; t++) {
        int idx = (trailHead - t + TRAIL_LEN * 2) % TRAIL_LEN;
        int gy  = (int)trailY[idx] + PLAYER_H / 2;
        diamond(cx - t * 2, gy, 2, (uint8_t)(70 - t * 10));
    }

    uint8_t v = (hitFlash && (hitFlash & 1)) ? 255 : (invuln && (frame & 2) ? 90 : 235);

    if (onGround) {
        // Pose : losange plein d'aretes + deux appuis qui alternent (course).
        diamond(cx, cy, 3, v);
        diamond(cx, cy, 1, v);
        int foot = gravSign > 0 ? py + PLAYER_H - 1 : py;
        int a = ((frame / 5) & 1) ? 1 : -1;
        px(cx + a, foot, v); px(cx - a * 2, foot, (uint8_t)(v / 2));
    } else {
        // En l'air : le losange devient carre. La forme dit l'etat, pas une
        // barre de vie — c'est plus rapide a lire que n'importe quel indicateur.
        rectOutline(cx - 3, cy - 3, 7, 7, v);
        px(cx, cy, v);
    }
    // Pointe dans le sens de la gravite : on sait toujours ou est le « bas ».
    px(cx, cy + 4 * gravSign, v);
    px(cx, cy + 5 * gravSign, (uint8_t)(v / 2));

    // Satellites : un par tranche de 10 paquets sains, en orbite. C'est la
    // seule recompense cosmetique, et elle se voit de loin.
    int sat = itemsEaten / 10; if (sat > 4) sat = 4;
    for (int s = 0; s < sat; s++) {
        float a = frame * 0.06f + s * 1.57f;
        px(cx + (int)(cosf(a) * 7), cy + (int)(sinf(a) * 6), 200);
    }
}

// ─── Bandeau appareil ────────────────────────────────────────────────────────
// Au repos : score a gauche, integrite a droite. Pendant un bug : accordeur
// plein cadre. Le bandeau est ECRIT (pxSet) pour rester lisible meme quand
// l'image derriere part en morceaux.
void drawHUD() {
    for (int x = 0; x < PANEL_W; x++) { pxSet(x, HUD_H - 1, 30); for (int y = 0; y < HUD_H - 1; y++) pxSet(x, y, 0); }

    if (bug == BUG_NONE) {
        char buf[10];
        snprintf(buf, sizeof(buf), "%lu", (unsigned long)score);
        drawText(2, 1, buf, 200, 1);

        // Position de la molette, en repos : une reglette et un curseur, au
        // MEME endroit que l'accordeur qui apparaitra pendant un bug. L'oeil
        // apprend un seul emplacement, et on voit que la commande repond sans
        // avoir a remplir le fond d'une sinusoide.
        for (int x = 62; x < 94; x++) pxSet(x, 3, 22);
        int mx = 62 + (int)(potNorm * 31);
        pxSet(mx, 2, 150); pxSet(mx, 3, 150); pxSet(mx, 4, 150);
        // Integrite : barre a droite, toujours au meme endroit.
        int w = 24, x0 = PANEL_W - w - 2;
        for (int x = 0; x < w; x++) pxSet(x0 + x, 2, x < (int)(integrity * w / INTEG_START) ? 220 : 25);
        pxSet(x0 - 2, 2, 120);
#if REMOTE_ENABLE
        // Temoin de liaison : deux pixels qui pulsent quand la manette parle.
        if (remoteLive) { pxSet(x0 - 6, 1, 180); pxSet(x0 - 5, 3, (frame / 15) % 2 ? 180 : 60); }
#endif
    } else {
        // Accordeur : crochet = zone de tolerance, aiguille = potentiometre.
        // Le remplissage du crochet montre l'avancement du verrouillage.
        int tx = 2 + (int)(bugTarget * (PANEL_W - 5));
        int nx = 2 + (int)(potNorm   * (PANEL_W - 5));
        int tw = (int)(TUNE_TOL * (PANEL_W - 5));

        for (int x = 2; x < PANEL_W - 2; x++) pxSet(x, 5, 22);       // regle
        for (int x = tx - tw; x <= tx + tw; x++) {
            pxSet(x, 5, 90);
            if (lockCount > 0 && (x - (tx - tw)) < (int)((2 * tw + 1) * lockCount / LOCK_FRAMES))
                pxSet(x, 4, 200);
        }
        pxSet(tx - tw, 3, 180); pxSet(tx - tw, 4, 180);
        pxSet(tx + tw, 3, 180); pxSet(tx + tw, 4, 180);
        for (int y = 1; y <= 5; y++) pxSet(nx, y, 255);              // aiguille
        pxSet(nx - 1, 1, 140); pxSet(nx + 1, 1, 140);

        // Nom du bug, a gauche, clignotant au rythme de sa gravite.
        if ((frame / 6) & 1 || bugSeverity() < 0.5f)
            drawText(2, 0, BUG_NAME[bug], 150, 1);
    }
}

// ─── Envoi au panneau + dereglements ─────────────────────────────────────────
// Tous les bugs visuels vivent ICI : ils travaillent sur l'image terminee.
// C'est ce qui leur donne leur aspect « panne d'appareil » plutot que
// « effet de jeu », et ce qui evite d'en semer des traces partout ailleurs.
void fbPush() {
    float amp = bugAmp();
    int   shearAmp = (int)(amp * 11.0f);
    int   echoOff  = (int)(3 + amp * 12.0f);
    // Inversion : on ne monte PAS a 255 (deux panneaux entierement blancs, ce
    // sont des amperes pour rien et un eblouissement). Un gris moyen suffit a
    // faire basculer la lecture noir/blanc.
    const int INVERT_LEVEL = 78;
    int   invMix = (bug == BUG_INVERT) ? (int)(amp * 255) : 0;

    for (int y = 0; y < PANEL_H; y++) {
        int shift = 0;
        if (bug == BUG_SHEAR && shearAmp > 0) {
            shift = (int)(shearAmp * sinf(y * 0.37f + frame * 0.21f));
            if (((y + (int)frame) % 9) == 0) shift += shearAmp;      // dechirure franche
        }
        bool dimRow = (bug == BUG_TRAME) && amp > 0.05f && (((y + (int)(frame / 2)) % 3) == 0);

        const uint8_t *row = &fb[y * PANEL_W];
        for (int x = 0; x < PANEL_W; x++) {
            int sx = x - shift;
            int v  = (sx >= 0 && sx < PANEL_W) ? row[sx] : 0;

            if (bug == BUG_ECHO && amp > 0.02f) {
                int ex = sx - echoOff;
                if (ex >= 0 && ex < PANEL_W) {
                    int e = (int)(row[ex] * (0.20f + amp * 0.45f));
                    if (e > v) v = e;
                }
            }
            if (dimRow) v >>= 2;
            if (invMix) {
                int inv = INVERT_LEVEL - (v * INVERT_LEVEL) / 255;
                v = v + ((inv - v) * invMix) / 255;
            }
            if (v < 0) v = 0; else if (v > 255) v = 255;

            // Retournement de l'image : c'est le SEUL endroit qui connait le
            // sens de montage. Le dereglement est calcule avant, donc une
            // dechirure part toujours du meme cote a l'ecran.
            int dx = FLIP_X ? (PANEL_W - 1 - x) : x;
            int dy = FLIP_Y ? (PANEL_H - 1 - y) : y;
            matrix->drawPixelRGB888(dx, dy, (v * MONO_R) / 255, (v * MONO_G) / 255, (v * MONO_B) / 255);
        }
    }
    matrix->flipDMABuffer();
}

// ─── Ecrans ──────────────────────────────────────────────────────────────────
void drawAttract() {
    fbClear();
    updateRain(); drawFarLayer(); drawMidLayer(); drawRain();

    // Le titre respire au rythme de la porteuse : la molette agit deja ici,
    // donc on la decouvre avant meme d'avoir commence.
    int y = 14 + (int)(1.5f * sinf(frame * 0.05f));
    drawTextCentered(y, "SIGNAL", 255, 3);
    hline(24, y + 17, PANEL_W - 48, 90);

    // Les consignes suivent la manette reellement en service : on ne demande
    // pas d'appuyer sur P1 a quelqu'un qui tient un Nunchuk.
#if REMOTE_ENABLE
    bool nc = remoteLive;
#else
    bool nc = false;
#endif
    const char *localLines[]  = { "P1 SAUT", "P2 GRAVITE", "POT FREQUENCE" };
    const char *remoteLines[] = { "Z SAUT", "C GRAVITE", "MANCHE FREQUENCE" };
    drawTextCentered(38, (nc ? remoteLines : localLines)[(frame / 110) % 3], 200, 1);
    if ((frame / 25) % 2) drawTextCentered(50, nc ? "Z POUR COMMENCER" : "P1 POUR COMMENCER", 150, 1);
#if REMOTE_ENABLE
    // Etat de la liaison, visible depuis la regie sans ouvrir un moniteur serie.
    drawText(PANEL_W - 22, 1, nc ? "NC" : "--", nc ? 200 : 60, 1);
#endif

    if (bestScore > 0) {
        char b[24];
        snprintf(b, sizeof(b), "RECORD %lu", (unsigned long)bestScore);
        drawText(2, 1, b, 120, 1);
    }
    // Reglette de la commande de frequence : le joueur voit sa molette (ou le
    // manche du Nunchuk) repondre avant meme d'avoir commence.
    for (int x = 40; x < 88; x++) px(x, 60, 30);
    int mx = 40 + (int)(potNorm * 47);
    vline(mx, 58, 5, 170);

    if (takeJump()) {
        resetGame();
        state = PLAYING;
        if (LOG_SERIAL) Serial.println("=== PARTIE ===");
    }
    takeFlip();
}

void drawPlay() {
    fbClear();
    drawFarLayer();
    drawMidLayer();
    drawRain();
    drawTerrain();
    drawItems();
    drawPlayer();

    // Jauge d'integrite doublee sur le bord gauche : pendant un bug le bandeau
    // sert d'accordeur, il faut que l'etat vital reste visible quelque part.
    int h = (int)((PANEL_H - PLAY_TOP) * integrity / INTEG_START);
    for (int i = 0; i < h; i++) pxSet(0, PANEL_H - 1 - i, 160);

#if REMOTE_ENABLE
    // Manette coupee en pleine partie : le dire franchement, sinon le joueur
    // croit que le jeu a plante. Les commandes locales restent utilisables,
    // et le jeu ne s'arrete pas — la partie continue, a lui de rattraper.
    if (remoteSeen && !remoteLive && (frame / 10) % 2)
        drawTextCentered(PLAY_TOP + 14, "MANETTE PERDUE", 210, 1);
#endif

    // Rappel du deuxieme verbe en debut de partie : sans lui, un joueur qui
    // decouvre le jeu ne pense pas a aller au plafond, et le premier passage
    // sans sol le prend en traitre.
    if (startHint > 0) {
        startHint--;
#if REMOTE_ENABLE
        drawTextCentered(PLAY_TOP + 20, remoteLive ? "C PLAFOND" : "P2 PLAFOND", 110, 1);
#else
        drawTextCentered(PLAY_TOP + 20, "P2 PLAFOND", 110, 1);
#endif
    }

    if (hintFrames > 0) {
        hintFrames--;
        if ((frame / 8) % 2) drawTextCentered(PLAY_TOP + 4, "REGLE LA FREQUENCE", 220, 1);
    }
    if (lockFlash > 0) {
        lockFlash--;
        drawTextCentered(PLAY_TOP + 4, "RACCORDE", 255, 1);
    }
}

void drawLost() {
    fbClear();
    updateRain(); drawRain(); drawFarLayer();

    drawTextCentered(10, "PERTE", 255, 2);
    drawTextCentered(22, "DE SIGNAL", 255, 2);

    char b[26];
    snprintf(b, sizeof(b), "SCORE %lu", (unsigned long)score);
    drawTextCentered(38, b, 220, 1);
    snprintf(b, sizeof(b), "BUGS %u  M %lu", bugsFixed, (unsigned long)(distance / 10));
    drawTextCentered(46, b, 120, 1);
    if ((frame / 25) % 2) drawTextCentered(56, "P1 OU Z POUR REPRENDRE", 150, 1);

    if (takeJump()) state = ATTRACT;
    takeFlip();
}

// ─── Lecture des entrees ─────────────────────────────────────────────────────
void pollPot() {
    int raw = analogRead(POT_PIN);
    potFilt += (raw - potFilt) * POT_SMOOTH;
    potNorm = constrain(potFilt / 4095.0f, 0.0f, 1.0f);
}

void pollInputs() {
    if (!pcfOK) return;

    uint16_t raw = pcf.read16() | (uint16_t)~activeMask;
    if (pcf.lastError() != PCF8575_OK) {
        // read16() renvoie la derniere valeur connue quand la transaction rate :
        // une erreur isolee ne dit rien, on n'abandonne qu'apres une serie.
        if (++i2cErrors >= 10) { pcfOK = false; Serial.println("[PCF8575] module perdu"); }
        return;
    }
    i2cErrors = 0;

    // Integrateur par broche : le niveau bas fait monter le compteur, le haut
    // le fait descendre, seuls les extremes valident un etat. Un parasite qui
    // alterne n'atteint jamais d'extremite, donc il est rejete par
    // construction — indispensable a cote de deux panneaux LED.
    for (int i = 0; i < 16; i++) {
        uint16_t m = 1 << i;
        if (raw & m) { if (integ[i] > 0) integ[i]--; }
        else         { if (integ[i] < DEBOUNCE_MAX) integ[i]++; }
        if (integ[i] == 0)                   inWord |= m;
        else if (integ[i] >= DEBOUNCE_MAX)   inWord &= ~m;
    }

    if (millis() < SETTLE_MS) {                    // pas de front pendant la mise en route
        for (int i = 0; i < NBTN; i++) btnState[i] = ((inWord >> i) & 1) == 0;
        return;
    }

    for (int i = 0; i < NBTN; i++) {
        if (((activeMask >> i) & 1) == 0) continue;
        bool pressed = ((inWord >> i) & 1) == 0;
        if (pressed == btnState[i]) continue;
        btnState[i] = pressed;
        if (pressed) btnEdge[i] = true;
    }
}

// ─── Setup ───────────────────────────────────────────────────────────────────
void setup() {
    Serial.begin(115200);
    delay(200);
    Serial.printf("SIGNAL - plateforme monochrome - canvas %dx%d\n", PANEL_W, PANEL_H);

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
    Serial.printf("[HUB75] rafraichissement %d Hz (profondeur %d bits)\n",
                  matrix->calculated_refresh_rate, COLOR_DEPTH_BITS);

    // Expandeur : begin(0xFFFF) met les 16 broches au niveau haut, ce qui les
    // laisse libres de descendre a la masse. Il n'y a pas de registre de
    // direction sur un PCF8575, c'est ca son mode « entree ».
    Wire.begin(I2C_SDA, I2C_SCL, I2C_FREQ);
    pcfOK = pcf.begin(0xFFFF) && pcf.isConnected();
    if (pcfOK) {
        delay(400);                                 // le temps que les broches nues retombent
        uint16_t v = pcf.read16();
        activeMask = FIXED_MASK & ((1 << NBTN) - 1);
        Serial.printf("[PCF8575] 0x%02X ok, etat 0x%04X, broches P1/P2 surveillees\n", PCF_ADDR, v);
        inWord = v | (uint16_t)~activeMask;
        for (int i = 0; i < 16; i++)   integ[i] = (inWord & (1 << i)) ? 0 : DEBOUNCE_MAX;
        for (int i = 0; i < NBTN; i++) { btnState[i] = ((inWord >> i) & 1) == 0; btnEdge[i] = false; }
        buzzPlay(BZ_JUMP, 1);
    } else {
        Serial.printf("[PCF8575] INTROUVABLE a 0x%02X - verifier SDA=%d SCL=%d et les straps\n",
                      PCF_ADDR, I2C_SDA, I2C_SCL);
    }

    analogReadResolution(12);
    analogSetPinAttenuation(POT_PIN, ADC_11db);
    potFilt = analogRead(POT_PIN);
    potNorm = constrain(potFilt / 4095.0f, 0.0f, 1.0f);
    Serial.printf("[POT] GPIO %d : %.0f -> frequence %.2f\n", POT_PIN, potFilt, potNorm);

    // Radio en dernier, une fois les panneaux lances : si la coexistence
    // devait poser probleme, on veut que ce soit la radio qui s'ajoute a un
    // affichage deja stable, et pas l'inverse.
#if REMOTE_ENABLE
    remoteInit();
#endif

    randomSeed(esp_random());
    for (int i = 0; i < NUM_DROPS; i++) spawnDrop(i, true);
    genPlain(PANEL_W + 60, FLOOR_BASE);              // decor de l'ecran d'attente
}

// ─── Loop ────────────────────────────────────────────────────────────────────
void loop() {
    pollInputs();
    pollPot();
    mergeInputs();      // apres pollPot : le manche a le dernier mot sur l'accord
    buzzUpdate();
    frame++;

#if REMOTE_ENABLE
    // Accuse de reception : deux par seconde, juste pour la LED de l'emetteur.
    if (millis() - remotePongAt >= 500) { remotePongAt = millis(); remotePong(); }
#endif

    switch (state) {
        case ATTRACT:
            drawAttract();
            break;

        case PLAYING:
            updateWorld();
            updateRain();
            updatePlayer();
            updateItems();
            updateBug();
            drawPlay();
            if (integrity <= 0) {
                integrity = 0;
                if (score > bestScore) bestScore = score;
                bug = BUG_NONE;
                state = LOST;
                buzzPlay(BZ_LOST, 3);
                if (LOG_SERIAL) Serial.printf("=== FIN : score %lu, %u bugs raccordes ===\n",
                                              (unsigned long)score, bugsFixed);
            }
            break;

        case LOST:
            drawLost();
            break;
    }

    if (state == PLAYING) drawHUD();   // l'appareil ne s'affiche qu'en jeu
    fbPush();

    // ~60 images/s. L'expandeur est lu une fois par image, ce qui suffit
    // largement a un bouton (l'integrateur d'anti-rebond voit un appui franc
    // en ~64 ms) sans encombrer le bus I2C.
    delay(12);
}
