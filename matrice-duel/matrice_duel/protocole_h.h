/* ============================================================================
 * PROTOCOLE H — sequenceur de l'experience "Preuve d'humanite"
 * ----------------------------------------------------------------------------
 * Scenario A (voir SCENARIO-A-PROTOCOLE-H.md). Remplace le MENU de selection :
 * la machine guide les deux joueurs a travers une suite de blocs
 *
 *    B0 VEILLE -> B1 ENROLEMENT -> B2 CAPTCHA -> B3 TEST MOTEUR (jeu)
 *              -> B4 DECLARATION -> B5 TEST MOTEUR (jeu) -> B6 ENIGME
 *              -> B7 VERDICT -> B8 CLASSEMENT -> B0
 *
 * Ce fichier est INCLUS depuis matrice_duel.ino JUSTE AVANT pollButtons(), donc
 * apres matrix/hsv565/fsin/startPlay/curPhase/curWinner/bEdge/... : tout ce
 * qu'il utilise est deja defini. Aucune fonction de jeu n'est modifiee.
 *
 * ENTREES (pad 5 boutons) :
 *    bit0 = J1-A   bit1 = J1-B   bit2 = J2-A   bit3 = J2-B   bit4 = SELECT
 *    - question a 4 choix : le bouton i repond i (chaque joueur n'atteint que
 *      2 des 4 reponses -> ils DOIVENT se parler).
 *    - question A/B : chacun vote de SON cote. J1 : bit0=A bit1=B.
 *                                             J2 : bit2=A bit3=B.
 *    - SELECT pendant une question = "JE REFUSE DE REPONDRE" (-50 pts).
 *
 * SORTIES :
 *    - mur 192x64 : tout le deroule (questions, chips de reponse, jauge...)
 *    - 4 satellites 64x64 : QuizPacket type=3, slot 0..3 (texte des reponses)
 *    - pad : QuizPacket type=3, slot 4 (etat des 3 LED NeoPixel)
 * ==========================================================================*/
#pragma once
#include <Preferences.h>

// ═══════════════════════════════════════════════════════════════════════════
//  REGLAGES
// ═══════════════════════════════════════════════════════════════════════════
// ─── MODE ─────────────────────────────────────────────────────────────────────
//  PH_TOURNOI 0 = experience guidee "Preuve d'humanite" (quiz + jeux)
//  PH_TOURNOI 1 = MANCHES ENCHAINEES : que des jeux, score final et classement.
//  Impose a la compilation (-DPH_TOURNOI=1) par compiler-JEU-SIMPLE.bat.
#ifndef PH_TOURNOI
#define PH_TOURNOI 0
#endif
#if PH_TOURNOI
#define PH_NS          "tournoi"                // espace NVS : classement separe
#define PH_TITLE       "TOURNOI - 3 MANCHES"
#define PH_BOARD_TITLE "CLASSEMENT"
#define PH_GAUGE_LABEL "SCORE"
#define PH_STEP_WORD   "MANCHE"
#else
#define PH_NS          "protoh"
#define PH_TITLE       "VERIFICATION D'HUMANITE"
#define PH_BOARD_TITLE "LISTE DE SURVEILLANCE"
#define PH_GAUGE_LABEL "HUMANITE"
#define PH_STEP_WORD   "TEST"
#endif

#define PH_PTS_START       350     // "presomption d'humanite" = jauge a 50 %
#define PH_PTS_GOOD        100     // bonne reponse
#define PH_PTS_FAST         50     // bonus < 5 s
#define PH_PTS_AGREE        50     // les deux d'accord sur une A/B juste
#define PH_PTS_LIE         (-50)   // mensonge detecte
#define PH_PTS_REFUS       (-50)   // "je refuse de repondre" (SELECT)
#define PH_PTS_WIN         200     // test moteur : vainqueur
#define PH_PTS_LOSE         80     //               perdant
#define PH_PTS_ENIGME      300     // enigme finale
// Score theorique max -> 100 % de la jauge. Depend du deroule du mode.
#if PH_TOURNOI
#define PH_PTS_MAX  (PH_PTS_START + 3*(PH_PTS_WIN+PH_PTS_LOSE))
#else
#define PH_PTS_MAX  1400
#endif

#define PH_F(sec)  ((uint32_t)((sec)*50))     // secondes -> frames (50 img/s)
#define PH_T_ENROL     PH_F(20)    // duree max de l'enrolement
#define PH_T_ASK       PH_F(25)    // duree max d'une question
#define PH_T_ENIG      PH_F(30)    // duree max de l'enigme
#define PH_T_REVEAL    PH_F(5)     // revelation de la reponse
#define PH_T_CARD      PH_F(4)     // carton d'annonce d'un test moteur
#define PH_T_GAME      PH_F(80)    // garde-fou : duree max d'un test moteur
#define PH_T_GAMEEND   PH_F(6)     // bilan du test moteur
#define PH_T_VERDICT   PH_F(22)    // certificat
#define PH_T_BOARD     PH_F(30)    // classement, binome surligne

#define PH_BOARD_N       5         // taille de la LISTE DE SURVEILLANCE
#define PH_HUE_MACHINE  32         // ambre : la voix de la machine
#define PH_HUE_OK       90         // vert  : correct
#define PH_HUE_KO        0         // rouge : incorrect

// ═══════════════════════════════════════════════════════════════════════════
//  BANQUE DE QUESTIONS
//  Contraintes d'affichage : question <= 30 car./ligne (3 lignes max),
//  libelle de reponse <= 7 car./ligne (2 lignes max), SANS ACCENTS.
// ═══════════════════════════════════════════════════════════════════════════
struct PhQ {                       // CAPTCHA : 4 choix, cooperation obligee
  const char* q[3];
  const char* a[4][2];
  int8_t      good;                // 0..3 ; -1 = aucune bonne reponse
  const char* verdict[2];
};

static const PhQ PH_CAPTCHA[] = {
  { {"SELECTIONNEZ LA CASE QUI","CONTIENT UN FEU TRICOLORE",nullptr},
    {{"FEU A 4","FEUX"},{"LAMPA-","DAIRE"},{"UN SEUL","PIXEL"},{"CASE","VIDE"}}, 3,
    {"LE FEU ETAIT HORS CHAMP.","NOUS L'AVIONS VU."} },

  { {"COCHEZ LA CASE SI VOUS","N'ETES PAS UN ROBOT",nullptr},
    {{"PAS UN","ROBOT"},{"JE SUIS","ROBOT"},{"PEUT-","ETRE"},{"JE","REFUSE"}}, 3,
    {"SEUL UN HUMAIN REFUSE.",nullptr} },

  { {"UN HUMAIN DORT.","QUE FAIT LA MACHINE ?",nullptr},
    {{"ELLE","DORT"},{"ELLE","COMPTE"},{"ELLE","REGARDE"},{"ELLE","ATTEND"}}, 2,
    {"NOUS REGARDONS. TOUJOURS.",nullptr} },

  { {"IDENTIFIEZ LE CAPTEUR","LE PLUS EFFICACE",nullptr},
    {{"CAMERA",nullptr},{"MICRO",nullptr},{"SATEL-","LITE"},{"LE","VOISIN"}}, 3,
    {"LE VOISIN. AUCUNE BATTERIE,","AUCUNE MAINTENANCE."} },

  { {"VOTRE MOT DE PASSE","DOIT CONTENIR",nullptr},
    {{"MAJUS-","CULE"},{"HIERO-","GLYPHE"},{"UN","CHAGRIN"},{"LES","TROIS"}}, 3,
    {"LES TROIS.","ET IL EXPIRE DEMAIN."} },

  { {"QUE FAIT UN HUMAIN DEVANT","UNE VITRE TRES PROPRE ?",nullptr},
    {{"IL","PASSE"},{"IL","RALENTI"},{"IL LA","HEURTE"},{"IL DIT","PARDON"}}, 3,
    {"IL S'EXCUSE AUPRES DE LA","VITRE. NOUS AVONS LA VIDEO."} },

  { {"QUEL EST LE MOT DE PASSE","LE PLUS UTILISE AU MONDE ?",nullptr},
    {{"123456",nullptr},{"AZERTY",nullptr},{"MOTDE-","PASSE"},{"LE","VOTRE"}}, 0,
    {"123456.","LE VOTRE ARRIVE QUATRIEME."} },

  { {"COMBIEN D'APPAREILS","VOUS ECOUTENT DANS","CETTE PIECE ?"},
    {{"AUCUN",nullptr},{"DEUX",nullptr},{"SEPT",nullptr},{"PLUS DE","SEPT"}}, 3,
    {"NOUS AVONS ARRETE DE","COMPTER NOUS AUSSI."} },

  { {"SELECTIONNEZ TOUTES LES","CASES CONTENANT UN VELO",nullptr},
    {{"UN VELO",nullptr},{"UN VELO",nullptr},{"UN VELO",nullptr},{"UN VELO",nullptr}}, -1,
    {"IL FALLAIT TOUT COCHER.","VOUS N'AVEZ QUE DEUX POUCES."} },

  { {"QUE SIGNIFIE LE","PICTOGRAMME CI-DESSUS ?",nullptr},
    {{"SORTIE",nullptr},{"DANGER",nullptr},{"WIFI",nullptr},{"NUL NE","SAIT"}}, 3,
    {"PERSONNE NE SAIT.","DEPUIS 1986."} },
};
static const uint8_t PH_NCAPTCHA = sizeof(PH_CAPTCHA)/sizeof(PH_CAPTCHA[0]);

struct PhD {                       // DECLARATION SUR L'HONNEUR : A/B, chacun son cote
  const char* q[3];
  const char* la[2];               // libelle A
  const char* lb[2];               // libelle B
  int8_t      good;                // 0=A, 1=B, 2=les deux, -1=pas de bonne reponse
  const char* verdict[2];
  const char* lie[2];              // replique si mauvaise reponse (nullptr = generique)
};

static const PhD PH_DECL[] = {
  { {"COMBIEN DE FOIS AVEZ-VOUS","ACCEPTE DES CONDITIONS","SANS LES LIRE ?"},
    {"ZERO",nullptr},{"400 FOIS",nullptr}, 1,
    {"HONNETETE CONFIRMEE.",nullptr},
    {"MENSONGE DETECTE.","VOUS EN ETES A 412."} },

  { {"AVEZ-VOUS DEJA PARLE","A UN OBJET ?",nullptr},
    {"JAMAIS",nullptr},{"SOUVENT",nullptr}, 1,
    {"NOUS AUSSI. C'EST NORMAL.",nullptr},
    {"MENSONGE DETECTE.","L'OBJET S'EN SOUVIENT."} },

  { {"UN GRILLE-PAIN CONNECTE","PEUT-IL ETRE PIRATE ?",nullptr},
    {"OUI",nullptr},{"NON",nullptr}, 0,
    {"EN 2016. SIX CENT MILLE","APPAREILS D'UN SEUL COUP."}, {nullptr,nullptr} },

  { {"VOTRE TELEPHONE","VOUS ECOUTE-T-IL ?",nullptr},
    {"OUI",nullptr},{"NON",nullptr}, 2,
    {"REPONSE CLASSIFIEE.","VOUS AVEZ TOUS LES DEUX RAISON."}, {nullptr,nullptr} },

  { {"RELISEZ-VOUS VOS MAILS","AVANT DE LES ENVOYER ?",nullptr},
    {"OUI",nullptr},{"NON",nullptr}, 1,
    {"NOUS LES RELISONS POUR VOUS.",nullptr},
    {"MENSONGE DETECTE.","NOUS AVONS LU LE DERNIER."} },

  { {"EN 1986, UN DISQUE DUR","DE 10 Mo PESAIT",nullptr},
    {"200 G",nullptr},{"5 KILOS",nullptr}, 1,
    {"CINQ KILOS.","ET IL COUTAIT UN SALAIRE."}, {nullptr,nullptr} },

  { {"LE PREMIER MOT DE PASSE","INFORMATIQUE DATE DE",nullptr},
    {"1961",nullptr},{"1994",nullptr}, 0,
    {"1961. IL A ETE VOLE","LA MEME ANNEE."}, {nullptr,nullptr} },

  { {"QUI DES DEUX CLIGNE","LE PLUS DES YEUX ?",nullptr},
    {"MOI",nullptr},{"L'AUTRE",nullptr}, -1,
    {"MESURE EFFECTUEE.",nullptr}, {nullptr,nullptr} },

  { {"ACCEPTEZ-VOUS QUE CE","DOSSIER SOIT CONSERVE","QUARANTE ANS ?"},
    {"OUI",nullptr},{"NON",nullptr}, -1,
    {"REFUS ENREGISTRE.","DOSSIER CONSERVE 40 ANS."}, {nullptr,nullptr} },
};
static const uint8_t PH_NDECL = sizeof(PH_DECL)/sizeof(PH_DECL[0]);

// ─── Noms de code (<= 9 caracteres) ──────────────────────────────────────────
static const char* PH_NAMES[] = {
  "TROMBONE","THERMOS","ESCABEAU","FOUGERE","POST-IT","VENTILO","BADGE",
  "PARASOL","AGRAFEUSE","TABOURET","RALLONGE","PERCEUSE","SECHOIR","CAFETIERE",
  "MOQUETTE","STORE","PLINTHE","CINTRE","SEAU","GOUTTIERE"
};
static const uint8_t PH_NNAMES = sizeof(PH_NAMES)/sizeof(PH_NAMES[0]);

// ─── Habillage des jeux : nom du "test moteur" ───────────────────────────────
static const char* phTestName(int g){
  switch(g){
    case G_INVADERS: return "TEST DE VIGILANCE";
    case G_TRON:     return "TEST DE TRAJECTOIRE";
    case G_DUEL:     return "TEST DE CONSTRUCTION";
    case G_PONG:     return "TEST DE RENVOI";
    case G_CIRCUIT:  return "TEST D'ENDURANCE";
    case G_OISEAU:   return "TEST DE RYTHME CARDIAQUE";
    case G_PLATFORM: return "TEST DE MOTRICITE";
  }
  return "TEST MOTEUR";
}
static const char* phTestName2(int g){          // 2e ligne du carton, facultative
  switch(g){
    case G_INVADERS: return "PERIPHERIQUE";
    case G_DUEL:     return "SOUS STRESS";
  }
  return nullptr;
}
// Jeux utilisables comme test moteur (LETTRES, OISEAU et PUISSANCE 4 exclus).
static const uint8_t PH_GAMES[] = { G_INVADERS, G_TRON, G_DUEL, G_PONG,
                                    G_CIRCUIT, G_PLATFORM };
static const uint8_t PH_NG = sizeof(PH_GAMES)/sizeof(PH_GAMES[0]);

// ═══════════════════════════════════════════════════════════════════════════
//  ETAT
// ═══════════════════════════════════════════════════════════════════════════
enum PhStep {
  PH_VEILLE=0,   // B0 : accroche + LISTE DE SURVEILLANCE
  PH_ENROL,      // B1 : choix des noms de code
  PH_ASK,        // B2/B4/B6 : question affichee
  PH_REVEAL,     //            reponse revelee + replique
  PH_CARD,       // B3/B5 : carton d'annonce du test moteur
  PH_GAME,       //         le jeu tourne (rendu par le jeu lui-meme)
  PH_GAMEEND,    //         bilan du test moteur
  PH_VERDICT,    // B7 : certificat
  PH_BOARD       // B8 : classement, binome surligne
};
enum PhKind { PHK_CAPTCHA=0, PHK_DECL, PHK_ENIGME };

// Deroule d'un run : ce que contient chaque etape.
enum PhStepKind { ST_CAPTCHA=0, ST_GAME, ST_DECL, ST_ENIGME };
//  LE DEROULE D'UN RUN, en toutes lettres. Ajouter/retirer une manche = editer
//  cette seule ligne.
#if PH_TOURNOI
static const uint8_t PH_RUN[] = { ST_GAME, ST_GAME, ST_GAME };
#else
static const uint8_t PH_RUN[] = { ST_CAPTCHA, ST_GAME, ST_DECL, ST_GAME, ST_ENIGME };
#endif
static const uint8_t PH_NRUN = sizeof(PH_RUN)/sizeof(PH_RUN[0]);

static PhStep  phStep   = PH_VEILLE;
static uint8_t phRunIdx = 0;          // etape courante dans PH_RUN
static uint32_t phT0    = 0;          // frame de debut du bloc courant
static int      phPts   = PH_PTS_START;
static uint16_t phDossier = 47;       // numero de dossier (incremente a chaque run)

static char     phName[2][12] = {"SUJET A","SUJET B"};
static uint8_t  phNameIdx[4]  = {0,1,2,3};   // les 4 noms proposes a l'enrolement
static bool     phNamed[2]    = {false,false};

static PhKind   phKind    = PHK_CAPTCHA;
static uint8_t  phQIdx    = 0;        // index dans la banque
static int8_t   phAnswer[2] = {-1,-1};// reponse de chaque joueur (-1 = pas repondu)
static int8_t   phResolved  = -1;     // reponse retenue (4 choix) ou -1
static bool     phGood    = false;    // la reponse retenue etait-elle juste ?
static bool     phRefus   = false;    // SELECT = refus de repondre
static int      phGain    = 0;        // points gagnes sur le bloc (affiche)

static uint8_t  phGame    = G_INVADERS;
static uint32_t phPress[2]= {0,0};    // appuis comptes pendant le test moteur
static uint8_t  phLastWinner = 0;
static uint8_t  phGameDone   = 0;     // nb de tests moteurs faits dans ce run

static int      phEnigVals[4] = {0,0,0,0};   // 4 propositions de l'enigme
static int8_t   phEnigGood    = 0;
static uint8_t  phEnigSubj    = 0;           // joueur dont on compte les appuis

// anti-repetition dans la soiree
static uint16_t phSeenCaptcha = 0, phSeenDecl = 0;
static uint8_t  phSeenGame    = 0;

// ─── LISTE DE SURVEILLANCE (persistee en NVS) ────────────────────────────────
struct PhEntry { char name[22]; uint16_t pts; };
static PhEntry  phBoard[PH_BOARD_N];
static int8_t   phMyRank = -1;              // rang du binome courant (0..4), -1 = hors liste
static Preferences phPrefs;
// ATTENTION : pollButtons() (donc phInput) tourne a ~1 kHz, pas a 50 Hz — la
// duree d'appui se mesure en MILLISECONDES, pas en frames.
static uint32_t phSelDownMs = 0;            // millis() du debut d'appui sur SELECT
static bool     phSelWiped  = false;        // deja efface pendant cet appui
static uint32_t phWipedAt   = 0;            // frame du dernier effacement (message)
#define PH_WIPE_MS  5000                    // duree d'appui pour vider la liste

static void phBoardLoad(){
  phPrefs.begin(PH_NS, true);
  for(int i=0;i<PH_BOARD_N;i++){
    char k[6]; snprintf(k,sizeof(k),"n%d",i);
    String s = phPrefs.getString(k, "");
    snprintf(phBoard[i].name,sizeof(phBoard[i].name),"%s",s.c_str());
    snprintf(k,sizeof(k),"p%d",i);
    phBoard[i].pts = phPrefs.getUShort(k, 0);
  }
  phDossier = phPrefs.getUShort("dos", 47);
  phPrefs.end();
}
static void phBoardSave(){
  phPrefs.begin(PH_NS, false);
  for(int i=0;i<PH_BOARD_N;i++){
    char k[6]; snprintf(k,sizeof(k),"n%d",i); phPrefs.putString(k, phBoard[i].name);
    snprintf(k,sizeof(k),"p%d",i);           phPrefs.putUShort(k, phBoard[i].pts);
  }
  phPrefs.putUShort("dos", phDossier);
  phPrefs.end();
}
// Vide la LISTE DE SURVEILLANCE (appui long sur SELECT depuis la veille).
static void phBoardWipe(){
  for(int i=0;i<PH_BOARD_N;i++){ phBoard[i].name[0]=0; phBoard[i].pts=0; }
  phBoardSave();
  phWipedAt = frame;
  Serial.println("[PROTOCOLE H] LISTE DE SURVEILLANCE effacee");
}
// Insere le binome courant. Renvoie son rang (0..4) ou -1 s'il n'entre pas.
static int8_t phBoardInsert(const char* name, uint16_t pts){
  int slot=-1;
  for(int i=0;i<PH_BOARD_N;i++) if(pts > phBoard[i].pts){ slot=i; break; }
  if(slot<0) return -1;
  for(int i=PH_BOARD_N-1;i>slot;i--) phBoard[i]=phBoard[i-1];
  snprintf(phBoard[slot].name,sizeof(phBoard[slot].name),"%s",name);
  phBoard[slot].pts = pts;
  phBoardSave();
  return (int8_t)slot;
}

// ═══════════════════════════════════════════════════════════════════════════
//  RADIO — QuizPacket (type=3) : texte vers les 4 satellites + etat des LED
//  slot 0..3 = panneau satellite ; slot 4 = pad (LED NeoPixel).
// ═══════════════════════════════════════════════════════════════════════════
enum PhSlotMode {
  PHM_AMBIANCE=0,  // le panneau reprend ses effets d'origine
  PHM_TEXT,        // texte 2 lignes, taille 1 (10 car./ligne)
  PHM_BIG,         // texte 2 lignes, taille 2 (5 car./ligne)
  PHM_OK,          // revelation : bonne reponse (fond vert pulsant)
  PHM_KO,          // revelation : mauvaise reponse (fond rouge)
  PHM_DIM          // reponse non retenue : texte attenue
};
typedef struct __attribute__((packed)) {
  uint16_t magic;      // 0x5447
  uint8_t  ver;        // PROTO_VER
  uint8_t  type;       // 3 = quiz / habillage
  uint32_t frame;      // pour synchroniser les respirations
  uint8_t  slot;       // 0..3 satellite, 4 = pad
  uint8_t  mode;       // PhSlotMode (slot 0..3) / etat LED (slot 4)
  uint8_t  hue;        // teinte
  uint8_t  urg;        // 0..255 : avancement du chrono (pulsation du pad)
  uint8_t  rev;        // revision du contenu : le panneau ne redessine qu'au changement
  char     l1[11];
  char     l2[11];
} QuizPacket;

static QuizPacket phSlot[5];
static uint8_t    phRev = 0;

static void phSlotSet(uint8_t s, uint8_t mode, uint8_t hue, const char* l1, const char* l2){
  if(s>4) return;
  QuizPacket &p = phSlot[s];
  char n1[11], n2[11];
  snprintf(n1,sizeof(n1),"%s", l1?l1:"");
  snprintf(n2,sizeof(n2),"%s", l2?l2:"");
  if(p.mode==mode && p.hue==hue && !strcmp(p.l1,n1) && !strcmp(p.l2,n2)) return;  // inchange
  p.magic=PROTO_MAGIC; p.ver=PROTO_VER; p.type=3; p.slot=s;
  p.mode=mode; p.hue=hue;
  memcpy(p.l1,n1,sizeof(n1)); memcpy(p.l2,n2,sizeof(n2));
  p.rev = ++phRev;
}
static void phSlotsAmbiance(){ for(int i=0;i<4;i++) phSlotSet(i,PHM_AMBIANCE,PH_HUE_MACHINE,nullptr,nullptr); }

// Etats LED du pad (slot 4).
enum PhPadMode { PHP_VEILLE=0, PHP_JOUEURS, PHP_CHRONO, PHP_OK, PHP_KO, PHP_VERDICT };
static void phPadSet(uint8_t mode, uint8_t urg){
  QuizPacket &p = phSlot[4];
  p.magic=PROTO_MAGIC; p.ver=PROTO_VER; p.type=3; p.slot=4;
  p.mode=mode; p.hue=PH_HUE_MACHINE; p.urg=urg; p.l1[0]=0; p.l2[0]=0;
}
// Diffusion : un slot par frame (5 slots -> chacun ~10 Hz). Robuste aux pertes.
static void phSendSlots(){
  static uint8_t k=0;
  QuizPacket p = phSlot[k];
  p.frame = frame;
  esp_now_send(BCAST_ADDR, (uint8_t*)&p, sizeof(p));
  k = (k+1) % 5;
}

// ═══════════════════════════════════════════════════════════════════════════
//  DESSIN — helpers
// ═══════════════════════════════════════════════════════════════════════════
static void phPrint(int x,int y,const char* s,uint16_t c,uint8_t sz){
  if(!s||!*s) return;
  matrix->setTextSize(sz); matrix->setTextColor(c);
  matrix->setCursor(x,y);  matrix->print(s);
}
static void phPrintC(int y,const char* s,uint16_t c,uint8_t sz){
  if(!s||!*s) return;
  int w=(int)strlen(s)*6*sz;
  phPrint((PANEL_W-w)/2, y, s, c, sz);
}
static inline uint8_t phGauge(){
  int g = (phPts*100)/PH_PTS_MAX; if(g<0)g=0; if(g>100)g=100; return (uint8_t)g;
}
static inline uint32_t phEl(){ return frame - phT0; }           // frames ecoulees
static inline void phGo(PhStep s){ phStep=s; phT0=frame; }

// Bandeau du haut : etape en cours a gauche, jauge d'humanite a droite.
static void phTopBar(const char* left){
  matrix->fillRect(0,0,PANEL_W,9, matrix->color565(0,0,0));
  phPrint(1,1,left, hsv565(PH_HUE_MACHINE,150,150), 1);
  uint8_t g = phGauge();
  const int BW = 46, BX = PANEL_W-BW-20, BY = 1;
  matrix->drawRect(BX,BY,BW,7, matrix->color565(40,40,55));
  int w = (BW-2)*g/100;
  // teinte : rouge sous 40 %, ambre jusqu'a 75 %, vert au-dela
  uint8_t hue = g<40 ? 0 : (g<75 ? PH_HUE_MACHINE : PH_HUE_OK);
  if(w>0) matrix->fillRect(BX+1,BY+1,w,5, hsv565(hue,220,220));
  char b[6]; snprintf(b,sizeof(b),"%d%%",g);
  phPrint(PANEL_W-18,1,b, hsv565(hue,180,230), 1);
}
// Question : jusqu'a 3 lignes centrees.
static void phDrawQuestion(const char* const q[3], int y0){
  uint16_t c = hsv565(PH_HUE_MACHINE,90,235);
  for(int i=0;i<3;i++) if(q[i]) phPrintC(y0+i*9, q[i], c, 1);
}

// ─── Chips de reponse : 4 colonnes en bas du mur ─────────────────────────────
//  Redondant avec les satellites (et seule solution si les satellites ne sont
//  pas encore equipes du firmware type=3).
#define PH_COLW   (PANEL_W/4)
#define PH_CHIP_Y 44
#define PH_CHIP_H (PANEL_H-PH_CHIP_Y-1)
static const int PH_CHIP_CH = (PH_COLW-6)/6;      // car./ligne (7 sur 192, 4 sur 128)

static void phChip(int i, const char* l1, const char* l2, uint8_t hue, uint8_t state){
  int x = i*PH_COLW + 2, w = PH_COLW-4;
  uint8_t v = 200;
  if(state==1){ v = (uint8_t)(180+75*(0.5f+0.5f*fsin(frame*0.35f))); hue = PH_HUE_OK; }  // juste
  else if(state==2){ hue = PH_HUE_KO; v = 210; }                                        // faux
  else if(state==3){ v = 60; }                                                          // attenue
  uint16_t c = hsv565(hue,220,v);
  matrix->drawRoundRect(x,PH_CHIP_Y,w,PH_CHIP_H,3, c);
  if(state==1) matrix->drawRoundRect(x+1,PH_CHIP_Y+1,w-2,PH_CHIP_H-2,2, c);
  // numero du bouton, discret, dans le coin
  char n[2]={(char)('1'+i),0};
  phPrint(x+2,PH_CHIP_Y+2,n, hsv565(hue,160,(uint8_t)(v*0.55f)), 1);
  // libelle tronque a la largeur de colonne
  char b[12];
  uint16_t tc = hsv565(hue,state==3?200:40,v);
  if(l1){ snprintf(b,PH_CHIP_CH+1,"%s",l1); int tw=(int)strlen(b)*6;
          phPrint(x+(w-tw)/2, PH_CHIP_Y+ (l2?3:7), b, tc, 1); }
  if(l2){ snprintf(b,PH_CHIP_CH+1,"%s",l2); int tw=(int)strlen(b)*6;
          phPrint(x+(w-tw)/2, PH_CHIP_Y+11, b, tc, 1); }
}

// ═══════════════════════════════════════════════════════════════════════════
//  PREPARATION DES BLOCS
// ═══════════════════════════════════════════════════════════════════════════
static uint8_t phPickIdx(uint16_t &seen, uint8_t n){        // tirage sans repetition
  if(seen == (uint16_t)((1u<<n)-1)) seen = 0;               // banque epuisee -> on repart
  uint8_t i;
  do { i = (uint8_t)random(n); } while(seen & (1u<<i));
  seen |= (1u<<i);
  return i;
}
static uint8_t phPickGame(){
  if(phSeenGame == (uint8_t)((1u<<PH_NG)-1)) phSeenGame = 0;
  uint8_t i;
  do { i = (uint8_t)random(PH_NG); } while(phSeenGame & (1u<<i));
  phSeenGame |= (1u<<i);
  return PH_GAMES[i];
}

static void phPushAnswers(){                 // pousse les 4 reponses vers les satellites
  if(phKind==PHK_CAPTCHA){
    const PhQ &q = PH_CAPTCHA[phQIdx];
    for(int i=0;i<4;i++) phSlotSet(i, PHM_TEXT, i<2?HUE1:HUE2, q.a[i][0], q.a[i][1]);
  } else if(phKind==PHK_DECL){
    const PhD &d = PH_DECL[phQIdx];
    // J1 : slot0 = A, slot1 = B.   J2 : slot2 = A, slot3 = B.
    phSlotSet(0, PHM_TEXT, HUE1, d.la[0], d.la[1]);
    phSlotSet(1, PHM_TEXT, HUE1, d.lb[0], d.lb[1]);
    phSlotSet(2, PHM_TEXT, HUE2, d.la[0], d.la[1]);
    phSlotSet(3, PHM_TEXT, HUE2, d.lb[0], d.lb[1]);
  } else {
    char b[11];
    for(int i=0;i<4;i++){ snprintf(b,sizeof(b),"%d",phEnigVals[i]);
                          phSlotSet(i, PHM_BIG, i<2?HUE1:HUE2, b, nullptr); }
  }
}

static void phStartCaptcha(){
  phKind = PHK_CAPTCHA;
  phQIdx = phPickIdx(phSeenCaptcha, PH_NCAPTCHA);
  phAnswer[0]=phAnswer[1]=-1; phResolved=-1; phRefus=false; phGain=0;
  phPushAnswers();
  phGo(PH_ASK);
}
static void phStartDecl(){
  phKind = PHK_DECL;
  phQIdx = phPickIdx(phSeenDecl, PH_NDECL);
  phAnswer[0]=phAnswer[1]=-1; phResolved=-1; phRefus=false; phGain=0;
  phPushAnswers();
  phGo(PH_ASK);
}
// Enigme : la valeur juste est le nombre d'appuis reellement compte pendant le
// dernier test moteur. Trois leurres a +/-15..40 %, melanges.
static void phStartEnigme(){
  phKind = PHK_ENIGME;
  phEnigSubj = (phPress[0]>=phPress[1]) ? 0 : 1;
  int v = (int)phPress[phEnigSubj]; if(v<6) v=6+(int)random(20);
  int cand[4]; cand[0]=v;
  for(int i=1;i<4;i++){
    int d;
    do { d = v*(15+(int)random(26))/100; if(d<2) d=2; if(random(2)) d=-d; }
    while(v+d<=1);
    cand[i]=v+d;
    for(int j=0;j<i;j++) if(cand[j]==cand[i]){ cand[i]+= (j%2)?3:-3; j=-1; }
  }
  for(int i=3;i>0;i--){ int j=(int)random(i+1); int t=cand[i]; cand[i]=cand[j]; cand[j]=t; }
  for(int i=0;i<4;i++){ phEnigVals[i]=cand[i]; if(cand[i]==v) phEnigGood=i; }
  phAnswer[0]=phAnswer[1]=-1; phResolved=-1; phRefus=false; phGain=0;
  phPushAnswers();
  phGo(PH_ASK);
}
static void phStartCard(){
  phGame = phPickGame();
  phPress[0]=phPress[1]=0;
  phSlotsAmbiance();
  phGo(PH_CARD);
}

// Enchaine sur l'etape suivante du run.
// Lance l'etape k du deroule ; au-dela de la derniere -> verdict + classement.
static void phStartStep(uint8_t k){
  phRunIdx = k;
  if(k >= PH_NRUN){ phSlotsAmbiance(); phGo(PH_VERDICT); return; }
  switch(PH_RUN[k]){
    case ST_CAPTCHA: phStartCaptcha(); break;
    case ST_DECL:    phStartDecl();    break;
    case ST_ENIGME:  phStartEnigme();  break;
    default:         phStartCard();    break;
  }
}
static void phNextStage(){ phStartStep(phRunIdx+1); }

static void phBegin(){                       // demarre un run (depuis la veille)
  phPts = PH_PTS_START;
  phRunIdx = 0;
  phGameDone = 0;
  phNamed[0]=phNamed[1]=false;
  snprintf(phName[0],sizeof(phName[0]),"SUJET A");
  snprintf(phName[1],sizeof(phName[1]),"SUJET B");
  // 4 noms de code distincts : J1 choisit parmi 0-1, J2 parmi 2-3.
  for(int i=0;i<4;i++){
    bool dup; do { phNameIdx[i]=(uint8_t)random(PH_NNAMES); dup=false;
      for(int j=0;j<i;j++) if(phNameIdx[j]==phNameIdx[i]) dup=true; } while(dup);
  }
  for(int i=0;i<4;i++) phSlotSet(i, PHM_TEXT, i<2?HUE1:HUE2, PH_NAMES[phNameIdx[i]], nullptr);
  phGo(PH_ENROL);
}
static void phToVeille(){
  phSlotsAmbiance();
  phGo(PH_VEILLE);
}

// ═══════════════════════════════════════════════════════════════════════════
//  RESOLUTION DES REPONSES
// ═══════════════════════════════════════════════════════════════════════════
static const char* phRep[2] = {nullptr,nullptr};   // replique affichee a la revelation

static void phSetRep(const char* a, const char* b){ phRep[0]=a; phRep[1]=b; }

static void phResolveCaptcha(){
  const PhQ &q = PH_CAPTCHA[phQIdx];
  bool fast = (phEl() < PH_F(5));
  phGain = 0;
  if(phRefus){ phGain = PH_PTS_REFUS; phGood=false;
               phSetRep("REFUS ENREGISTRE.","IL SERA MENTIONNE AU DOSSIER."); }
  else if(q.good < 0){ phGood=true; phGain = PH_PTS_GOOD;          // pas de bonne reponse
                       phSetRep(q.verdict[0], q.verdict[1]); }
  else {
    phGood = (phResolved == q.good);
    if(phGood){ phGain = PH_PTS_GOOD + (fast?PH_PTS_FAST:0);
                phSetRep("CORRECT. C'EST INQUIETANT.", nullptr); }
    else      { phSetRep(q.verdict[0], q.verdict[1]); }
  }
  phPts += phGain;
}
static void phResolveDecl(){
  const PhD &d = PH_DECL[phQIdx];
  bool fast = (phEl() < PH_F(5));
  phGain = 0;
  if(phRefus){ phGain = PH_PTS_REFUS; phGood=false;
               phSetRep("REFUS ENREGISTRE.","IL SERA MENTIONNE AU DOSSIER."); return; }
  int nGood=0, nAns=0, nLie=0;
  for(int p=0;p<2;p++){
    if(phAnswer[p]<0) continue;
    nAns++;
    bool ok = (d.good==2) || (d.good<0) || (phAnswer[p]==d.good);
    if(ok) nGood++; else nLie++;
  }
  phGain  = nGood * PH_PTS_GOOD;                         // 100 par joueur juste
  if(nGood==2){ phGain += PH_PTS_AGREE; }                // les deux d'accord et justes
  if(nGood>0 && fast) phGain += PH_PTS_FAST;
  if(nLie>0)  phGain += PH_PTS_LIE * nLie;
  phGood = (nGood>0 && nLie==0);
  if(nAns==2 && phAnswer[0]!=phAnswer[1]){
    phSetRep("LES SUJETS DIVERGENT.","UN DES DEUX MENT. NOUS SAURONS.");
  } else if(nLie>0 && d.lie[0]){
    phSetRep(d.lie[0], d.lie[1]);
  } else if(nLie>0){
    phSetRep("MENSONGE DETECTE.", d.verdict[0]);
  } else {
    phSetRep(d.verdict[0], d.verdict[1]);
  }
  phPts += phGain;
}
static void phResolveEnigme(){
  phGain = 0;
  if(phRefus){ phGain = PH_PTS_REFUS; phGood=false;
               phSetRep("REFUS ENREGISTRE.","NOUS AVIONS DEJA LA REPONSE."); }
  else {
    phGood = (phResolved == phEnigGood);
    if(phGood){ phGain = PH_PTS_ENIGME;
                phSetRep("EXACT. VOUS ETIEZ ATTENTIFS.","C'EST RARE."); }
    else      { phSetRep("NOUS AVIONS DEJA LA REPONSE.","NOUS VOULIONS VOIR SI VOUS AUSSI."); }
  }
  phPts += phGain;
}
static void phResolve(){
  switch(phKind){
    case PHK_CAPTCHA: phResolveCaptcha(); break;
    case PHK_DECL:    phResolveDecl();    break;
    default:          phResolveEnigme();  break;
  }
  if(phPts < 0) phPts = 0;
  // Revelation sur les satellites.
  if(phKind==PHK_DECL){
    const PhD &d = PH_DECL[phQIdx];
    for(int p=0;p<2;p++){
      int sA = p*2, sB = p*2+1;
      uint8_t hue = p?HUE2:HUE1;
      bool okA = (d.good==0)||(d.good==2)||(d.good<0);
      bool okB = (d.good==1)||(d.good==2)||(d.good<0);
      phSlotSet(sA, okA?PHM_OK:PHM_DIM, hue, d.la[0], d.la[1]);
      phSlotSet(sB, okB?PHM_OK:PHM_DIM, hue, d.lb[0], d.lb[1]);
    }
  } else {
    int good = (phKind==PHK_CAPTCHA) ? PH_CAPTCHA[phQIdx].good : phEnigGood;
    for(int i=0;i<4;i++){
      uint8_t m = (good>=0 && i==good) ? PHM_OK
                : (i==phResolved      ? PHM_KO : PHM_DIM);
      if(good<0) m = PHM_DIM;              // pas de bonne reponse : rien de faux
      char b[11];
      const char *l1,*l2;
      if(phKind==PHK_CAPTCHA){ l1=PH_CAPTCHA[phQIdx].a[i][0]; l2=PH_CAPTCHA[phQIdx].a[i][1]; }
      else { snprintf(b,sizeof(b),"%d",phEnigVals[i]); l1=b; l2=nullptr; }
      phSlotSet(i, m, i<2?HUE1:HUE2, l1, l2);
    }
  }
  phGo(PH_REVEAL);
}

// ═══════════════════════════════════════════════════════════════════════════
//  ENTREES
// ═══════════════════════════════════════════════════════════════════════════
static bool phAnyEdge(){ return bEdge[0]||bEdge[1]||bEdge[2]||bEdge[3]; }

static void phInput(){
  switch(phStep){

    case PH_VEILLE:
      // Appui LONG sur SELECT (5 s) = vider la LISTE DE SURVEILLANCE.
      // A faire avant l'ouverture des portes, pour effacer les scores de test.
      if(selLevel){
        if(phSelDownMs==0) phSelDownMs = millis();
        else if(!phSelWiped && millis()-phSelDownMs >= PH_WIPE_MS){ phBoardWipe(); phSelWiped=true; }
      } else { phSelDownMs = 0; phSelWiped = false; }
      if(phAnyEdge()) phBegin();
      break;

    case PH_ENROL: {
      // J1 choisit parmi les slots 0-1 (bits 0-1), J2 parmi 2-3 (bits 2-3).
      for(int i=0;i<4;i++) if(bEdge[i]){
        int p = i/2;
        if(!phNamed[p]){ snprintf(phName[p],sizeof(phName[p]),"%s",PH_NAMES[phNameIdx[i]]);
                         phNamed[p]=true; }
      }
      // SELECT (ou les deux nommes + 2 s) -> on demarre
      if(selEdge && (phNamed[0]||phNamed[1])){ phStartStep(0); }
      break;
    }

    case PH_ASK: {
      if(selEdge){ phRefus=true; phResolve(); break; }
      if(phKind==PHK_DECL){
        // chacun de son cote : J1 bit0=A bit1=B ; J2 bit2=A bit3=B
        if(bEdge[0]&&phAnswer[0]<0) phAnswer[0]=0;
        if(bEdge[1]&&phAnswer[0]<0) phAnswer[0]=1;
        if(bEdge[2]&&phAnswer[1]<0) phAnswer[1]=0;
        if(bEdge[3]&&phAnswer[1]<0) phAnswer[1]=1;
        if(phAnswer[0]>=0 && phAnswer[1]>=0) phResolve();
      } else {
        for(int i=0;i<4;i++) if(bEdge[i]){ phResolved=i; phResolve(); break; }
      }
      break;
    }

    case PH_REVEAL:
      if(selEdge) phT0 = frame - PH_T_REVEAL;        // SELECT = accelerer
      break;

    case PH_CARD:
      if(selEdge) phT0 = frame - PH_T_CARD;
      break;

    case PH_GAME:
      // Les entrees sont routees vers le JEU (routeInput) par pollButtons ;
      // ici on ne fait que COMPTER les appuis -> matiere de l'enigme finale.
      if(bEdge[0]||bEdge[1]) phPress[0]++;
      if(bEdge[2]||bEdge[3]) phPress[1]++;
      break;

    case PH_GAMEEND:
      if(selEdge) phT0 = frame - PH_T_GAMEEND;
      break;

    case PH_VERDICT:
      if(selEdge||phAnyEdge()) phT0 = frame - PH_T_VERDICT;
      break;

    case PH_BOARD:
      if(phAnyEdge()) phBegin();                     // un nouveau binome enchaine
      else if(selEdge) phToVeille();
      break;
  }
}

// ═══════════════════════════════════════════════════════════════════════════
//  RENDU DES BLOCS
// ═══════════════════════════════════════════════════════════════════════════

// ─── B0 VEILLE : 3 plans de 12 s en boucle ───────────────────────────────────
static void phDrawVeille(){
  const uint32_t PLAN = PH_F(12);
  uint32_t t = phEl() % (PLAN*3);
  uint8_t  plan = t / PLAN;
  matrix->clearScreen();

  if(plan==0){
    // le scan : effets d'origine en fond + titre
    drawScreensaver();
    matrix->fillRect(0,0,PANEL_W,20, matrix->color565(0,0,0));
    phPrintC(2,PH_TITLE, hsv565(PH_HUE_MACHINE,180,235),1);
    char b[40];
    uint32_t det = 12 + (frame/PH_F(40));            // monte lentement au fil de la soiree
    snprintf(b,sizeof(b),"SUJETS DETECTES : %lu", (unsigned long)det);
    phPrintC(11,b, matrix->color565(95,95,115),1);
  }
  else if(plan==1){
    phPrintC(1,PH_BOARD_TITLE, hsv565(PH_HUE_MACHINE,180,225),1);
    for(int i=0;i<PH_BOARD_N;i++){
      int y = 12 + i*10;
      if(!phBoard[i].name[0]) continue;
      char b[40]; snprintf(b,sizeof(b),"%d", i+1);
      uint16_t c = i==0 ? hsv565(PH_HUE_MACHINE,140,245) : matrix->color565(150,150,170);
      phPrint(3,y,b,c,1);
      phPrint(13,y,phBoard[i].name,c,1);
      snprintf(b,sizeof(b),"%u", phBoard[i].pts);
      int w=(int)strlen(b)*6; phPrint(PANEL_W-w-3,y,b,c,1);
    }
    if(!phBoard[0].name[0]) phPrintC(28,"AUCUN SUJET VERIFIE", matrix->color565(90,90,110),1);
  }
  else {
    drawScreensaver();
    matrix->fillRect(0,PANEL_H/2-14,PANEL_W,28, matrix->color565(0,0,0));
    float p = 0.55f+0.45f*fsin(frame*0.09f);
    phPrintC(PANEL_H/2-11,"DEUX SUJETS REQUIS", hsv565(PH_HUE_MACHINE,170,(uint8_t)(235*p)),1);
    phPrintC(PANEL_H/2+1, "POSEZ LES DEUX POUCES", matrix->color565(130,130,150),1);
  }

  // bandeau defilant : record de la soiree (masque l'invite d'origine du
  // screensaver, qui occupe la meme ligne)
  matrix->fillRect(0,PANEL_H-9,PANEL_W,9, matrix->color565(0,0,0));
  if(phBoard[0].name[0]){
    char inv[64];
    snprintf(inv,sizeof(inv),"RECORD DE LA SOIREE : %u - %s   -   ", phBoard[0].pts, phBoard[0].name);
    int iw=(int)strlen(inv)*6, span=iw+PANEL_W;
    int sx=PANEL_W-(int)(frame*0.6f)%span;
    matrix->setTextSize(1); matrix->setTextColor(matrix->color565(85,80,45));
    matrix->setCursor(sx,PANEL_H-8);      matrix->print(inv);
    matrix->setCursor(sx-span,PANEL_H-8); matrix->print(inv);
  }
  // Effacement de la liste : jauge d'appui, puis confirmation 3 s.
  uint32_t held = phSelDownMs ? (millis()-phSelDownMs) : 0;
  if(held > 700 && !phSelWiped){
    int w = (int)((uint64_t)(PANEL_W-40)*held/PH_WIPE_MS); if(w>PANEL_W-40) w=PANEL_W-40;
    matrix->fillRect(0,PANEL_H/2-8,PANEL_W,17, matrix->color565(0,0,0));
    phPrintC(PANEL_H/2-6,"EFFACEMENT DE LA LISTE...", hsv565(PH_HUE_KO,200,235),1);
    matrix->fillRect(20,PANEL_H/2+4,w,4, hsv565(PH_HUE_KO,220,225));
  }
  else if(phWipedAt && frame-phWipedAt < PH_F(3)){
    matrix->fillRect(0,PANEL_H/2-6,PANEL_W,11, matrix->color565(0,0,0));
    phPrintC(PANEL_H/2-4,PH_BOARD_TITLE " VIDE", hsv565(PH_HUE_OK,200,235),1);
  }
  phPadSet(PHP_VEILLE, 0);
}

// ─── B1 ENROLEMENT ───────────────────────────────────────────────────────────
static void phDrawEnrol(){
  matrix->clearScreen();
  char b[40];
  snprintf(b,sizeof(b),"DOSSIER N. %04u", phDossier);
  phPrintC(2,b, hsv565(PH_HUE_MACHINE,180,235),1);
  phPrintC(12,"CHACUN SON NOM DE CODE", matrix->color565(120,120,140),1);
  for(int i=0;i<4;i++){
    int p = i/2;
    uint8_t st = phNamed[p] ? (!strcmp(phName[p],PH_NAMES[phNameIdx[i]]) ? 1 : 3) : 0;
    phChip(i, PH_NAMES[phNameIdx[i]], nullptr, i<2?HUE1:HUE2, st);
  }
  // etat des deux sujets
  uint16_t c1=hsv565(HUE1,220,phNamed[0]?245:90), c2=hsv565(HUE2,220,phNamed[1]?245:90);
  phPrint(2, 24, phNamed[0]?phName[0]:"SUJET A ?", c1, 1);
  int w=(int)strlen(phNamed[1]?phName[1]:"SUJET B ?")*6;
  phPrint(PANEL_W-w-2, 24, phNamed[1]?phName[1]:"SUJET B ?", c2, 1);
  if(phNamed[0]&&phNamed[1]){
    float p=0.5f+0.5f*fsin(frame*0.25f);
    phPrintC(33,"SELECT POUR COMMENCER", hsv565(PH_HUE_MACHINE,170,(uint8_t)(235*p)),1);
    if(phEl()>PH_F(3)) phStartStep(0);              // demarrage automatique
  }
  if(phEl()>PH_T_ENROL){                            // temporisation : on force
    if(!phNamed[0]) snprintf(phName[0],sizeof(phName[0]),"%s",PH_NAMES[phNameIdx[0]]);
    if(!phNamed[1]) snprintf(phName[1],sizeof(phName[1]),"%s",PH_NAMES[phNameIdx[2]]);
    phStartStep(0);
  }
  phPadSet(PHP_JOUEURS, 0);
}

// ─── B2/B4/B6 QUESTION ───────────────────────────────────────────────────────
static void phDrawAsk(){
  matrix->clearScreen();
  uint32_t lim = (phKind==PHK_ENIGME)?PH_T_ENIG:PH_T_ASK;
  char top[24];
  snprintf(top,sizeof(top),"%s %d/%d", PH_STEP_WORD, phRunIdx+1, PH_NRUN);
  phTopBar(top);

  // sous-titre de la famille de test
  const char* fam = (phKind==PHK_CAPTCHA)?"VERIFICATION VISUELLE"
                  : (phKind==PHK_DECL)   ?"DECLARATION SUR L'HONNEUR"
                                         :"TEST DE MEMOIRE";
  phPrintC(10, fam, hsv565(PH_HUE_MACHINE,200,120), 1);

  if(phKind==PHK_CAPTCHA){
    phDrawQuestion(PH_CAPTCHA[phQIdx].q, 18);
    for(int i=0;i<4;i++) phChip(i, PH_CAPTCHA[phQIdx].a[i][0], PH_CAPTCHA[phQIdx].a[i][1],
                                i<2?HUE1:HUE2, 0);
  }
  else if(phKind==PHK_DECL){
    const PhD &d = PH_DECL[phQIdx];
    phDrawQuestion(d.q, 18);
    // J1 : chips 0(A) 1(B) en vert ; J2 : chips 2(A) 3(B) en cyan
    for(int i=0;i<4;i++){
      const char* const* lab = (i%2==0) ? d.la : d.lb;
      int p = i/2;
      uint8_t st = (phAnswer[p]>=0) ? ((phAnswer[p]==(i%2))?1:3) : 0;
      phChip(i, lab[0], lab[1], p?HUE2:HUE1, st);
    }
  }
  else {
    char q1[34], q2[34];
    snprintf(q1,sizeof(q1),"COMBIEN DE FOIS %s", phName[phEnigSubj]);
    snprintf(q2,sizeof(q2),"A-T-IL APPUYE ?");
    uint16_t c = hsv565(PH_HUE_MACHINE,90,235);
    phPrintC(20,q1,c,1); phPrintC(30,q2,c,1);
    char b[11];
    for(int i=0;i<4;i++){ snprintf(b,sizeof(b),"%d",phEnigVals[i]);
                          phChip(i,b,nullptr,i<2?HUE1:HUE2,0); }
  }

  // chrono : trait qui se retracte sous le bandeau
  uint32_t e = phEl();
  int w = PANEL_W - (int)((uint64_t)PANEL_W*e/lim);
  if(w<0) w=0;
  uint8_t hu = (e*3>lim*2)?PH_HUE_KO:PH_HUE_MACHINE;
  matrix->drawFastHLine((PANEL_W-w)/2, 9, w, hsv565(hu,200,120));
  phPadSet(PHP_CHRONO, (uint8_t)(255*e/lim));

  if(e > lim){                                       // temps ecoule
    if(phKind==PHK_DECL && (phAnswer[0]>=0||phAnswer[1]>=0)) phResolve();
    else { phResolved=-1; phRefus=false; phGain=0; phGood=false;
           phSetRep("ABSENCE DE REACTION.","NOTEE AU DOSSIER.");
           for(int i=0;i<4;i++) phSlotSet(i, PHM_DIM, i<2?HUE1:HUE2,
                                          phSlot[i].l1, phSlot[i].l2);
           phGo(PH_REVEAL); }
  }
}

// ─── Revelation ──────────────────────────────────────────────────────────────
static void phDrawReveal(){
  matrix->clearScreen();
  phTopBar(phGood?"CORRECT":"INCORRECT");
  uint16_t c = hsv565(phGood?PH_HUE_OK:PH_HUE_KO, 200, 235);
  drawMarquee(16, phRep[0], c, 0.55f);       // jamais tronque, defile si trop long
  drawMarquee(25, phRep[1], c, 0.55f);
  if(phGain!=0){
    char b[12]; snprintf(b,sizeof(b),"%s%d", phGain>0?"+":"", phGain);
    float p=0.6f+0.4f*fsin(frame*0.3f);
    phPrintC(34, b, hsv565(phGain>0?PH_HUE_OK:PH_HUE_KO,220,(uint8_t)(255*p)), 1);
  }
  // on garde les chips affichees, avec l'etat revele
  if(phKind==PHK_CAPTCHA){
    const PhQ &q = PH_CAPTCHA[phQIdx];
    for(int i=0;i<4;i++){
      uint8_t st = (q.good<0) ? 3 : ((i==q.good)?1 : (i==phResolved?2:3));
      phChip(i,q.a[i][0],q.a[i][1], i<2?HUE1:HUE2, st);
    }
  } else if(phKind==PHK_DECL){
    const PhD &d = PH_DECL[phQIdx];
    for(int i=0;i<4;i++){
      const char* const* lab = (i%2==0)?d.la:d.lb;
      int p=i/2, side=i%2;
      bool ok = (d.good==2)||(d.good<0)||(side==d.good);
      uint8_t st = (phAnswer[p]==side) ? (ok?1:2) : 3;
      phChip(i,lab[0],lab[1], p?HUE2:HUE1, st);
    }
  } else {
    char b[11];
    for(int i=0;i<4;i++){ snprintf(b,sizeof(b),"%d",phEnigVals[i]);
      uint8_t st = (i==phEnigGood)?1:(i==phResolved?2:3);
      phChip(i,b,nullptr,i<2?HUE1:HUE2,st); }
  }
  phPadSet(phGood?PHP_OK:PHP_KO, 0);
  if(phEl() > PH_T_REVEAL) phNextStage();
}

// ─── B3/B5 CARTON D'ANNONCE ──────────────────────────────────────────────────
static void phDrawCard(){
  matrix->clearScreen();
  char b[28];
  snprintf(b,sizeof(b),"%s %d/%d", PH_STEP_WORD, phRunIdx+1, PH_NRUN);
  phTopBar(b);
  float p = 0.6f+0.4f*fsin(frame*0.2f);
  phPrintC(16, phTestName(phGame), hsv565(PH_HUE_MACHINE,140,(uint8_t)(245*p)),1);
  const char* l2 = phTestName2(phGame);
  if(l2) phPrintC(25, l2, hsv565(PH_HUE_MACHINE,140,(uint8_t)(245*p)),1);
  if(phGameDone==1){
    phPrintC(36,"LE PREMIER TEST N'ETAIT PAS", matrix->color565(110,110,130),1);
    phPrintC(45,"CONCLUANT. NOUS RECOMMENCONS.", matrix->color565(110,110,130),1);
  } else {
    phPrintC(40,"DEUX SUJETS. UN SEUL PAD.", matrix->color565(110,110,130),1);
    phPrintC(49,"NOUS ENREGISTRONS TOUT.", matrix->color565(110,110,130),1);
  }
  phPadSet(PHP_JOUEURS, 0);
  if(phEl() > PH_T_CARD){
    startPlay(phGame);                 // arme drawPadHelp puis cree la partie
    phPress[0]=phPress[1]=0;
    phGo(PH_GAME);
  }
}

// ─── B3/B5 PENDANT LE JEU : overlay discret ──────────────────────────────────
//  Le jeu dessine sa propre image (loop() s'en charge) ; on ajoute seulement le
//  temoin d'enregistrement. Appele APRES le rendu du jeu, avant le flip.
static void phOverlayGame(){
  if((frame/25)&1){
    matrix->fillCircle(PANEL_W-5, 3, 2, matrix->color565(255,40,40));
  }
  phPrint(PANEL_W-70, 0, "ENREGISTREMENT", matrix->color565(90,70,70), 1);
}

// ─── Bilan du test moteur ────────────────────────────────────────────────────
static void phDrawGameEnd(){
  matrix->clearScreen();
  phTopBar("TEST MOTEUR");
  phPrintC(13,"TEST TERMINE", hsv565(PH_HUE_MACHINE,150,235),1);
  char b[34];
  snprintf(b,sizeof(b),"%s : %lu IMPULSIONS", phName[0], (unsigned long)phPress[0]);
  phPrintC(24,b, hsv565(HUE1,200,225),1);
  snprintf(b,sizeof(b),"%s : %lu IMPULSIONS", phName[1], (unsigned long)phPress[1]);
  phPrintC(33,b, hsv565(HUE2,200,225),1);
  if(phLastWinner){
    snprintf(b,sizeof(b),"%s : +%d", phName[phLastWinner-1], PH_PTS_WIN);
    phPrintC(46,b, hsv565(phLastWinner==1?HUE1:HUE2,220,245),1);
  } else {
    phPrintC(46,"AUCUN VAINQUEUR DESIGNE", matrix->color565(120,120,140),1);
  }
  phPadSet(PHP_JOUEURS, 0);
  if(phEl() > PH_T_GAMEEND) phNextStage();
}

// ─── B7 VERDICT ──────────────────────────────────────────────────────────────
#if PH_TOURNOI
static const char* PH_VERD[5][2] = {
  {"MANCHES PERDUES.",      "IL Y A DE LA MARGE."},
  {"PETIT SCORE.",          "LA PROCHAINE SERA LA BONNE."},
  {"HONORABLE.",            "VOUS VISIEZ LE PODIUM ?"},
  {"BEAU PARCOURS.",        "REGARDEZ LE CLASSEMENT."},
  {"PERFORMANCE RARE.",     "PERSONNE NE VOUS RATTRAPE."},
};
#else
static const char* PH_VERD[5][2] = {
  {"SUJET NON HUMAIN.",        "MERCI DE VOTRE VISITE."},
  {"HUMANITE INSUFFISANTE.",   "REPASSEZ QUAND VOUS SEREZ PRETS."},
  {"STATUT AMBIGU.",           "DOSSIER CONSERVE 40 ANS."},
  {"HUMANITE CONFIRMEE.",      "VOUS POUVEZ DISPOSER."},
  {"HUMANITE EXCESSIVE.",      "SURVEILLANCE RENFORCEE."},
};
#endif
static uint8_t phVerdIdx(){
  uint8_t g=phGauge();
  if(g<25) return 0; if(g<50) return 1; if(g<75) return 2; if(g<90) return 3; return 4;
}
static void phDrawVerdict(){
  matrix->clearScreen();
  uint8_t vi = phVerdIdx(), g = phGauge();
  uint8_t hue = vi<2?PH_HUE_KO : (vi<3?PH_HUE_MACHINE:PH_HUE_OK);
  char b[40];
  snprintf(b,sizeof(b),"CERTIFICAT N. %04u", phDossier);
  phPrintC(1,b, hsv565(PH_HUE_MACHINE,180,225),1);
  snprintf(b,sizeof(b),"%s & %s", phName[0], phName[1]);
  phPrintC(10,b, matrix->color565(210,210,230),1);

  // jauge qui se remplit pendant les 3 premieres secondes
  uint32_t e=phEl();
  int shown = (e<PH_F(3)) ? (int)((uint64_t)g*e/PH_F(3)) : g;
  snprintf(b,sizeof(b),"%s : %d%%", PH_GAUGE_LABEL, shown);
  phPrintC(21,b, hsv565(hue,200,245),1);
  const int BW=PANEL_W-40;
  matrix->drawRect(20,30,BW,6, matrix->color565(40,40,55));
  matrix->fillRect(21,31,(BW-2)*shown/100,4, hsv565(hue,220,225));

  if(e>PH_F(3)){
    float p=0.65f+0.35f*fsin(frame*0.22f);
    drawMarquee(40, PH_VERD[vi][0], hsv565(hue,190,(uint8_t)(250*p)), 0.5f);
    drawMarquee(49, PH_VERD[vi][1], matrix->color565(130,130,150), 0.5f);
    snprintf(b,sizeof(b),"%d POINTS", phPts);
    phPrintC(58,b, hsv565(PH_HUE_MACHINE,170,225),1);
  }
  phPadSet(PHP_VERDICT, 0);
  // satellites : HUMANITE / xx% / points / dossier
  { char p1[11],p2[11],p3[11];
    snprintf(p1,sizeof(p1),"%d%%", shown);
    snprintf(p2,sizeof(p2),"%d", phPts);
    snprintf(p3,sizeof(p3),"%04u", phDossier);
    phSlotSet(0, PHM_TEXT, hue, PH_GAUGE_LABEL, nullptr);
    phSlotSet(1, PHM_BIG,  hue, p1, nullptr);
    phSlotSet(2, PHM_BIG,  PH_HUE_MACHINE, p2, "PTS");
    phSlotSet(3, PHM_TEXT, PH_HUE_MACHINE, "DOSSIER", p3); }

  if(e > PH_T_VERDICT){
    char entry[22];
    snprintf(entry,sizeof(entry),"%s+%s", phName[0], phName[1]);
    phMyRank = phBoardInsert(entry, (uint16_t)phPts);
    phDossier++;
    phGo(PH_BOARD);
  }
}

// ─── B8 CLASSEMENT, binome surligne ──────────────────────────────────────────
static void phDrawBoard(){
  matrix->clearScreen();
  phPrintC(1,PH_BOARD_TITLE, hsv565(PH_HUE_MACHINE,180,225),1);
  for(int i=0;i<PH_BOARD_N;i++){
    if(!phBoard[i].name[0]) continue;
    int y=12+i*10;
    bool me = (i==phMyRank);
    float p = me ? (0.55f+0.45f*fsin(frame*0.3f)) : 1.0f;
    uint16_t c = me ? hsv565(PH_HUE_OK,200,(uint8_t)(250*p))
                    : matrix->color565(140,140,160);
    if(me) matrix->drawRect(1,y-1,PANEL_W-2,10, hsv565(PH_HUE_OK,200,(uint8_t)(90*p)));
    char b[40]; snprintf(b,sizeof(b),"%d",i+1);
    phPrint(4,y,b,c,1);
    phPrint(14,y,phBoard[i].name,c,1);
    snprintf(b,sizeof(b),"%u",phBoard[i].pts);
    int w=(int)strlen(b)*6; phPrint(PANEL_W-w-4,y,b,c,1);
  }
  if(phMyRank<0){
    char b[40]; snprintf(b,sizeof(b),"%d POINTS - HORS LISTE", phPts);
    phPrintC(PANEL_H-9,b, matrix->color565(120,120,140),1);
  }
  phPadSet(PHP_VERDICT, 0);
  if(phEl() > PH_T_BOARD) phToVeille();
}

// ═══════════════════════════════════════════════════════════════════════════
//  POINT D'ENTREE DEPUIS loop()
//  Renvoie true si le PROTOCOLE a dessine lui-meme l'image (le jeu ne doit pas
//  etre rendu), false s'il faut laisser le jeu se dessiner (bloc PH_GAME).
// ═══════════════════════════════════════════════════════════════════════════
static bool phDraw(){
  switch(phStep){
    case PH_VEILLE:  phDrawVeille();  return true;
    case PH_ENROL:   phDrawEnrol();   return true;
    case PH_ASK:     phDrawAsk();     return true;
    case PH_REVEAL:  phDrawReveal();  return true;
    case PH_CARD:    phDrawCard();    return true;
    case PH_GAMEEND: phDrawGameEnd(); return true;
    case PH_VERDICT: phDrawVerdict(); return true;
    case PH_BOARD:   phDrawBoard();   return true;
    case PH_GAME:    return false;               // le jeu dessine lui-meme
  }
  return true;
}
// Appele APRES le rendu du jeu (bloc PH_GAME) : overlay + detection de fin.
static void phAfterGame(){
  phOverlayGame();
  bool over = (curPhase()==3);
  if(over || phEl() > PH_T_GAME){
    phLastWinner = curWinner();
    // Le score est celui du BINOME : vainqueur + perdant vont au meme compteur.
    phPts += phLastWinner ? (PH_PTS_WIN + PH_PTS_LOSE) : PH_PTS_LOSE;
    phGameDone++;
    phSlotsAmbiance();
    phGo(PH_GAMEEND);
  }
}
static void phSetup(){
  memset(phSlot,0,sizeof(phSlot));
  for(int i=0;i<5;i++){ phSlot[i].magic=PROTO_MAGIC; phSlot[i].ver=PROTO_VER;
                        phSlot[i].type=3; phSlot[i].slot=i; }
  phBoardLoad();
  phSlotsAmbiance();
  phGo(PH_VEILLE);
}
