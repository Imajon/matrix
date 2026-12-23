# Matrice Duel — Changelog

## v24 — 2026-09-22  (matrice RFID : jeu circuit INTERACTIF a la manette)
- **`matrice_rfid_circuit` recoit maintenant la trame MANETTE (type=1)** en plus
  du curseur HuskyLens (type=4) : `onRecv` dispatche par type + longueur.
- **Jeu circuit jouable** : pendant la partie, J1 marque en appuyant (bouton bit0)
  quand la bille passe sur sa porte (verte, L/6), J2 (bouton bit2) sur la sienne
  (cyan, 2L/3). Fenetre de porte +-6, flash a la marque, **premier a 5** gagne
  (ou meilleur score au temps) -> ecran "J1/J2 GAGNE". Scores affiches en haut.
- **BUG RX ESP-NOW corrige** : la tache RFID (I2C bloquant, coeur 0) etait creee
  AVANT `radioInit()` -> la reception ESP-NOW n'etait jamais armee (canal/TX OK
  mais 0 paquet recu). Creer la tache APRES le WiFi retablit la RX (verifie :
  rxTotal grimpe a ~50/s). En plus, la tache ne lit le RFID qu'en S_WAIT (pas
  d'I2C pendant le jeu) pour laisser la radio tranquille.

## v23 — 2026-09-21  (manette : retour a la version SANS HuskyLens)
- **`T_manette` restauree a `T_manette_avant-huskylens.ino`** (protocole jeu propre :
  boutons -> ESP-NOW `InputPacket` type=1, MAGIC "TG"/0x5447, VER 3). Les ajouts
  HuskyLens (UART puis I2C) sont retires le temps que le cablage camera I2C
  fonctionne ; la version en cours est gardee dans
  `T_manette/versions/T_manette_huskylens-i2c-wip.ino`.
- Note : la ligne serie `MAC : 00:00...` existe deja dans la version d'origine
  (affichage precoce), l'ESP-NOW fonctionne — ce n'etait pas la cause du souci.

## v22 — 2026-09-18  (dalle AUTONOME RFID + jeu circuit + curseur HuskyLens)
- Nouveau sketch **`matrice_rfid_circuit`** : une dalle 64x64 (ESP32-S3 +
  Seengreat) **autonome**, avec `compiler-matrice_rfid_circuit.bat`.
  - **PN532 en I2C (SDA=11 / SCL=13)**, lecture dans une **TACHE dediee** (coeur 0),
    en mode BLOQUANT style pn532_test (timeout 1000). **SANS
    `setPassiveActivationRetries(0)`** : ce reglage est "le parasite" qui accroche
    le bus jusqu'a coupure du courant (confirme par bisection sur COM21 — matrice
    et WiFi innocentes ; un PN532 accroche survit a un reflash, seul le power cycle
    le libere). loop() ne touche jamais l'I2C -> animation fluide, zero conflit.
  - **Machine a etats** : ATTENTE de DEUX badges DIFFERENTS -> DECOMPTE 3-2-1-GO
    -> JEU type CIRCUIT (bille sur boucle anguleuse + 2 portes aux couleurs des
    joueurs, tourne seule pour l'instant) -> FIN -> retour attente.
  - **Menu d'attente SOBRE et MONOCHROME** : cadre discret, titre qui respire,
    deux emplacements 1/2. **Effet de validation = une PARTICULE part de
    l'emplacement, fait un petit tour et revient** (~1,6 s), une par badge, en
    RESTANT sur la page d'attente ; le jeu ne demarre qu'apres le parcours du 2e.
  - **Badges par FRONT MONTANT** : un badge n'est pris qu'a son apparition (il faut
    retirer le 1er avant le 2e) -> un seul badge tenu ne valide plus tout seul.
  - **Curseur HuskyLens** : ecoute la trame ESP-NOW type=4 du pad et affiche un
    reticule a la position camera, EN PERMANENCE (attente + jeu). Autonome si le
    pad est eteint.

## v21 — 2026-09-17  (HuskyLens : premier rendu camera sur satellite)
- **Pad (`T_manette`) : lecture d'une camera HuskyLens sur UART2** et diffusion
  ESP-NOW du 1er objet vu (nouvelle trame **type=4** `HuskyPacket` : found, id,
  x, y, w, h dans le repere 320x240). Interrogation ~16 Hz, envoi boutons
  inchange a 50 Hz.
  - ⚠️ **Cablage** : HuskyLens en **I2C** (SDA=**GPIO21**, SCL=**GPIO22**, adresse
    0x32), meme protocole que le test `manette_huskylens_i2c` qui marche
    (request/available/read). Regler la camera en Protocol=I2C. (L'UART 9600 sur
    4/16 a ete abandonne au profit de l'I2C, plus fiable.)
    HuskyLens en mode **Serial 9600**.
- **Satellite (`matrice_controle`) : effet `fxHusky`** — quand des donnees camera
  fraiches arrivent (et hors quiz/jeu), la dalle suit l'objet : reticule +
  trainee + boite de taille, couleur par ID ; sans objet, ligne de balayage.
- Snapshots : `*_avant-huskylens.ino` dans chaque `versions/`.

## v20 — 2026-09-11  (refonte des effets satellites + demo DUEL)
- **Satellites : ONDE remplacee par des BILLES VERTICALES A REBOND** (`demoPoints`).
  Chaque colonne a sa periode ; la hauteur suit une parabole (sol -> sommet ->
  sol), tout est fonction du numero de frame -> les 4 dalles restent identiques.
- **Satellites : mapping jeu -> effet CORRIGE** (`GAME_FX`). Le menu de
  `matrice_duel` avait evolue (`PLATEFORME=4`, `INVADERS=5`, LETTRES/OISEAU
  retires), mais la table gardait l'ancien ordre a 8 jeux : **INVADERS affichait
  l'OISEAU** et **PLATEFORME affichait CARACT**. Chaque jeu montre desormais SA
  signature.
- **Satellites : TRON en COULEUR** (vert J1 / cyan J2), **deux motos au plus**,
  sillage raccourci (`TR_STEPS` 110 -> 70) et pousse plus douce (plus fluide,
  moins de traits au depart). Nouveau chemin de dessin couleur `pxc()` / `hsv888()`
  (le reste du panneau reste monochrome).
- **Satellites : CIRCUIT rendu ANGULEUX.** Le cercle laisse place a un trace
  orthogonal ferme (angles droits, comme les circuits du jeu) parcouru par une
  bille a trainee, avec deux portes epaisses.
- **Satellites : en veille autonome, CARACT est conserve** (boucle POINTS /
  CARACT / CUBE).
- **Matrice double : DEMO DUEL** (`vjDuelDemo`) sur l'ecran d'accueil DUEL a la
  place de la pluie : deux joueurs empilent leurs barres qui avancent l'une vers
  l'autre, chacun dans sa couleur.
- **Matrice double : demo TRON limitee a DEUX motos** (fin de l'ajout progressif
  jusqu'a 8), deux couleurs de trait.
- **Mode d'emploi : explication en TEXTE FIXE** (fin du ruban defilant, qui se
  dedoublait a l'oeil). Le but s'affiche en lignes courtes centrees, empilees
  sous le pad ; le **pad est un peu plus petit et remonte** pour degager la place.
  Le "role des boutons" n'est plus ecrit (les lettres sur le pad le montrent).
- Compile OK : satellites **70 %**, mur JEU SIMPLE **73 %**. **Pas encore flashe.**

## v19 — 2026-09-11  (lisibilite des jeux + demos de jeu sur les satellites)
Tout ce qui suit est dans le code COMMUN aux deux modes : valable aussi bien en
JEU SIMPLE (menu) qu'en MANCHES ENCHAINEES, sans rien dupliquer.
- **`compiler.bat` corrige** : la valeur de `--build-property` etait passee SANS
  guillemets, donc un deuxieme `-D` etait pris par cmd pour un argument separe
  (`unknown shorthand flag: 'D'`) — la variante MANCHES ne compilait pas depuis
  le menu. Valeur desormais entre guillemets, et guillemets systematiques aussi
  dans les blocs TOUT VERIFIER des deux menus.
- **INVADERS : flash de COMBO.** A chaque palier d'enchainement, la MOITIE
  d'ecran du joueur concerne s'embrase dans sa couleur et le mot COMBO apparait
  en **grossissant** (taille 1 -> 2 -> 3) avant de s'effacer. Visible de loin,
  et on voit tout de suite QUI enchaine.
- **CIRCUIT : les tours s'alternent vraiment.** La porte qu'on vient de franchir
  ne reapparait plus n'importe ou : elle se place **apres celle de l'adversaire**
  dans le sens de marche de la bille (`circGateAfter`), donc l'autre joueur a
  forcement son passage avant le notre.
- **Le gagnant identifiable d'un coup d'oeil, dans TOUS les jeux.** `drawVictory`
  allume la **moitie d'ecran du vainqueur** dans sa couleur, y fait pointer trois
  **chevrons**, et ecrit **J1 / J2 en taille 3** avec GAGNE souligne en dessous.
- **TRON : explication reduite aux deux premieres phrases.**
- **Les 4 satellites jouent la DEMO DU JEU EN COURS.** Les six effets generiques
  de la v18 sont remplaces par une signature par jeu : TRON (deux motos-lumiere
  et leurs sillages), PONG (raquettes, balle, filet), DUEL (deux tours de barres
  qui avancent), INVADERS (grille qui descend + tirs), CIRCUIT (bille sur sa
  boucle + les deux portes), PLATEFORME (sol qui defile + coureur qui saute),
  OISEAU (la silhouette), LETTRES (CARACT a 50 %). On joue a TRON -> c'est TRON
  qui tourne sur les 4 dalles.
  Tout reste **recalcule a partir du numero de frame** diffuse par le jeu, sans
  etat local ni `random()` : les 4 dalles restent identiques meme si l'une rate
  des trames radio.
- **Flash de bouton par dalle** : l'appui du bouton d'un panneau le fait blanchir
  brievement, lui seul -> on voit immediatement quelle dalle repond a quoi.
- En veille, les satellites gardent la serie d'effets d'origine (ONDE, CARACT,
  CUBE) qui se succedent.
- Compile : mur 74 % (menu / manches / enigme), satellites 70 %, pad 69 %.
  **Pas encore flashe.**

## v18 — 2026-09-11  (effets par jeu, mode d'emploi refait, manches enchainees)
- **Un effet par jeu sur les 4 satellites, le MEME sur les 4.** L'onde unique est
  remplacee par six effets portes de `matrice_effets` : CARACT (a **50 %** de
  luminosite), POINTS (grille + mobiles strictement H/V), CUBE (coeur plein de
  **12 px**), LIGNE, BOULE, OISEAU. Correspondance dans `GAME_FX` : DUEL et
  PLATEFORME -> CUBE, PONG -> LIGNE, TRON et INVADERS -> POINTS, CIRCUIT ->
  BOULE, LETTRES -> CARACT, OISEAU -> OISEAU.
- **Synchronisation exacte des 4 dalles, sans trafic radio en plus** : les
  satellites lisent le `StatePacket` (type=2) qu'ils ignoraient jusqu'ici et
  calculent tout a partir de **son numero de frame**, sans aucun `random()`
  local (hash deterministe la ou il fallait de l'aleatoire). Meme frame = meme
  image sur les 4 panneaux.
- **Plus de vague d'onde pendant un jeu** : le renfort a l'appui est devenu un
  simple gain de luminosite de 12 frames sur le panneau concerne. La vague reste
  pour le mode pad-seul et pour le quiz (ou elle sert a montrer sa reponse).
- **Mode d'emploi refait, un seul ecran** : le pad est dessine **plus petit**,
  le corps **rempli de blanc attenue** (au lieu de noir), les **5 boutons
  PULSENT** et portent **la lettre de leur action** dans ce jeu (initiale de
  `gameBtnA`/`gameBtnB`, `S` pour SELECT). Le reste de l'ecran est libere pour
  les explications.
- **Fin des textes coupes : `drawMarquee()`.** Une phrase tient sur UNE ligne —
  centree si elle rentre, **defilante sinon**. Utilisee pour le but du jeu et le
  role des boutons dans le mode d'emploi, et pour les repliques de la machine et
  les verdicts du PROTOCOLE H, qui debordaient.
- **Mode d'emploi rallonge de 4 s** : `INTRO_FRAMES` 280 -> 480 (~9,5 s).
- **MANCHES ENCHAINEES** (`-DPH_TOURNOI=1`) : le deroule d'un run est desormais
  une simple liste (`PH_RUN`). En tournoi elle vaut `{JEU, JEU, JEU}` — trois
  jeux tires au sort a la suite, puis **score final et CLASSEMENT**, sans aucun
  quiz. Meme machinerie que le Protocole H (noms de code, jauge, NVS), libelles
  adaptes (MANCHE au lieu de TEST, CLASSEMENT au lieu de LISTE DE SURVEILLANCE,
  verdicts sportifs) et **classement stocke a part** (espace NVS `tournoi`), donc
  les deux modes ne melangent pas leurs scores.
- `compiler-JEU-SIMPLE.bat` propose maintenant **les deux variantes du mur**
  ([1] menu de jeux, [2] manches enchainees) et verifie les 4 firmwares.
- Snapshot avant modif : `matrice_controle/versions/matrice_controle_v3-avant-effets-par-jeu.ino`.
- Compile : mur 74 % (les trois variantes), satellites 70 %, pad 69 %. **Pas encore flashe.**

## v22 — 2026-09-11  (écran « LES BOUTONS » : le vrai pad, qui pulse)
- **Le pad est dessiné tel qu'il est vraiment** : une **rangée de 5 boutons**
  `[A][B]` de J1 · `[S]` sélecteur · `[A][B]` de J2 (avant : 3 boutons en haut +
  2 latéraux, qui ne correspondaient plus au matériel).
- **Une LETTRE sur chaque bouton** (A, B, S) : les libellés du bas (« A : TIRER »,
  « B : AUTRE SENS ») désignent donc directement le bouton à toucher.
- **Les boutons PULSENT** en vague de gauche à droite (`fsin`, déphasage 0,8 rad
  par bouton) pour attirer l'œil ; teinte de J1 à gauche, ambre au milieu,
  teinte de J2 à droite.
- **Corps du pad blanc PLEIN mais atténué** (gris 85) au lieu du noir à contour
  blanc : il recouvre la base des boutons, qui paraissent posés dessus.
- Compilé OK : PROTOCOLE H 976 472 o (74 %), variante menu de jeux 961 052 o (73 %).

## v21 — 2026-09-11  (regles a l'ecran, fin de partie temporisee, Tron en 3 manches)
- **MODE D'EMPLOI en DEUX écrans** au lancement de chaque jeu (`INTRO_FRAMES`
  170 → 280, soit ~5,6 s) :
  1. **LE BUT** — la règle du jeu en clair (`gameRule()`, jusqu'à 5 lignes).
     TRON : « COUPEZ LA ROUTE DE VOTRE ADVERSAIRE. EN TROIS MANCHES. LES BORDS NE
     TUENT PAS : ON RESSORT. » — DUEL : « EMPILEZ BIEN VOS PLATEFORMES POUR
     GAGNER. MAIS PAS TROP VITE : LAISSEZ L AUTRE SE TROMPER. »
  2. **LES BOUTONS** — le schéma du pad + **ce que fait chaque bouton dans CE
     jeu** (`gameBtnA()` / `gameBtnB()`). Ex. TRON : « A : TOURNER » /
     « B : AUTRE SENS » ; PONG : « A : MONTER » / « B : DESCENDRE ». Quand le
     jeu n'a qu'un bouton, il l'annonce (« UN SEUL BOUTON SUFFIT »).
- **FIN DE PARTIE temporisée + écran de choix.** Pendant `OVER_LOCK_FRAMES`
  (~2,4 s) **aucun appui n'est pris** : la célébration se déroule sans qu'on
  puisse relancer par réflexe. Ensuite seulement apparaît l'**écran de fin** :
  **le LOGO 40 ANS au centre** (pour tous les jeux), le gagnant rappelé en haut,
  et en bas le choix qui alterne — **« JOUEUR : REJOUER »** / **« MILIEU :
  SORTIR »**. SORTIR ramène à l'écran de sélection du jeu.
- **TRON en TROIS MANCHES** (2 gagnantes) : le score des manches s'affiche en
  haut de l'écran, un écran d'entre-manches (`T_ROUND`, ~1,8 s) annonce
  « MANCHE POUR J1 — 1 - 0 SUR 3 », et les entrées y sont ignorées. Double
  crash = manche nulle, on rejoue.
- **PONG en 3 points** (`PONG_WIN` 7 → 3).
- **CIRCUIT : les DEUX boutons de chaque joueur sont actifs** (J1-A ou J1-B pour
  la porte gauche, J2-A ou J2-B pour la droite).
- **INVADERS : les ennemis accélèrent nettement dès la 3e vague**
  (`+0.12` puis `+0.06` par vague supplémentaire, soit ~1,6× la vitesse
  précédente à la vague 3).
- Compilé OK : PROTOCOLE H 976 204 o (74 %), variante menu de jeux 960 956 o (73 %).

## v20 — 2026-09-11  (gameplay : scores par joueur, Tron torique, vagues d'Invaders)
- **LETTRES retiré du menu** (`G_LETTRES=97`, code conservé). Le cycle passe à
  **6 jeux** : DUEL, PONG, TRON, CIRCUIT, PLATEFORME, INVADERS.
- **TRON — les bords ne tuent plus** : l'écran est **torique**, on ressort par le
  bord opposé (`tWrapX`/`tWrapY`). Seule une traînée reste fatale.
- **DUEL — une superposition mal alignée fait bien plus mal.** L'efficacité n'est
  plus proportionnelle à l'alignement : elle est bornée par `ALIGN_FLOOR` (0.55)
  et relevée par `STACK_GAIN` (1.45) quand la pose n'est pas parfaite ; toute
  pose valide envoie au moins une particule. La pose parfaite garde son avance
  (`PERFECT_BONUS` + combo). En pratique une pose de travers passe d'environ
  4 PV à 8 PV de dégâts.
- **PLATEFORME — score par joueur** : chacun compte SES items (J1 à gauche dans sa
  teinte, J2 à droite), un trait souligne le meneur, et à la chute **le meilleur
  ramasseur gagne** (avant : match nul systématique). `plScore` reste le total
  commun et ne sert plus qu'à déclencher le niveau 2.
- **SPACE INVADERS** :
  - **Scores séparés** J1 / J2 (chaque tir est crédité à son canon) ; le numéro de
    vague s'affiche au centre et le **meilleur score gagne** la partie.
  - **Bonus d'enchaînement** : toucher sans rater fait monter un multiplicateur
    (**x2 tous les 3 touches, jusqu'à x5**), affiché sous le score ; chaque alien
    rapporte la valeur du multiplicateur atteint. Un tir perdu le remet à x1.
  - **Formes d'ennemi différentes dès la 2e vague** : 4 silhouettes qui tournent
    (classique, soucoupe, pieuvre, losange). L'écran d'accueil les fait défiler.
- **Bandeau défilant** des écrans d'accueil remplacé par le mode d'emploi complet :
  « SELECTIONNEZ UN JEU AVEC LE BOUTON DU MILIEU, ET CHAQUE JOUEUR PEUT JOUER AVEC
  LES BOUTONS DE SON COTE DU PAD. - APPUYEZ SUR LE BOUTON DU MILIEU POUR
  SELECTIONNER VOTRE JEU. »
- **4 matrices de contrôle — trois effets seulement** : **ONDE**, **CARACT** et
  **CUBE**. BANDES et PLASMA sont supprimés ; CARACT (mur de texte fixe survolé par
  une caméra errante, avec sa police 5×7) et CUBE (cube central + halo de carrés
  qui s'estompent) sont portés de `ESP-matrix-controle/matrice_effets` et adaptés
  au rendu monochrome `px()`. Le texte de CARACT se change en haut de `CARACT_TXT`.
- Compilé OK : duel PROTOCOLE H 972 700 o (74 %), variante menu de jeux 957 528 o
  (73 %), matrice_controle 893 048 o (68 %).

## v19 — 2026-09-11  (variante « menu de jeux » compilable + OISEAU retiré)
- **`PROTOCOLE_H` peut être imposé à la compilation** : le `#define` est
  désormais sous `#ifndef`, donc un `-DPROTOCOLE_H=0` gagne. Nouveau raccourci
  **`compiler-jeu-duel-jeux.bat`** → compile la version historique
  (attract + menu, SÉLECTEUR = jeu suivant, bouton joueur = jouer), dans son
  **propre dossier de build** (`%TEMP%\mduel-build\matrice_duel-jeux`) : les deux
  variantes cohabitent et l'upload téléverse bien celle qu'on vient de compiler.
- `compiler.bat` : les `-D` supplémentaires passent par **`build.defines`** et non
  `compiler.cpp.extra_flags` — écraser cette dernière casse la détection des
  librairies du cœur ESP32 (« opening dependency file … .libsdetect.d »).
- **Jeu OISEAU retiré du menu** (comme PUISSANCE 4 : `G_OISEAU=98`, code entièrement
  conservé et compilé). Le cycle passe à **7 jeux** : DUEL, PONG, TRON, CIRCUIT,
  LETTRES, PLATEFORME, INVADERS. Il est aussi sorti de la liste `PH_GAMES` des
  tests moteurs du PROTOCOLE H.

## v18 — 2026-09-11  (boutons des jeux recalés sur J1-A / J2-A)
- **Correction du mappage des boutons dans TOUS les jeux.** Les jeux lisaient
  encore l'ancien pad (`bit2`=GAUCHE, `bit3`=DROITE) : les deux joueurs se
  retrouvaient donc sur **J2-A et J2-B**, et les boutons de J1 ne servaient à
  rien (sauf au PONG).
- **Règle unique désormais appliquée partout** :
  - un bouton par joueur → **J1-A** (bit0) et **J2-A** (bit2) ;
  - deux boutons par joueur → **J1-A/J1-B** (bit0/bit1) et **J2-A/J2-B** (bit2/bit3).
- **Index nommés** `B_J1A / B_J1B / B_J2A / B_J2B` + helper `anyPlayerEdge()` :
  plus aucun `bEdge[2]` à la main dans le code des jeux.
- Jeux recalés sur les boutons A : DUEL (`lockRow`), CIRCUIT, LETTRES, OISEAU,
  PLATEFORME, INVADERS, LE DON. PONG était déjà correct (J1-A/J1-B, J2-A/J2-B).
- **TRON** : J1-A / J2-A gardent exactement la rotation d'avant (sens opposés
  entre les joueurs → symétrie) ; **J1-B / J2-B ajoutés** pour tourner dans
  l'autre sens (le jeu reste jouable à un seul bouton).
- **PUISSANCE 4** : fini les « deux boutons partagés » — le joueur dont c'est le
  tour joue sur **son** côté (bouton A = déplacer le curseur, bouton B = lâcher).
- **Attract / menu / sortie de veille** : n'importe lequel des 4 boutons joueurs
  valide (au lieu de bit2/bit3 seulement). Le SÉLECTEUR (bit4) reste le seul à
  changer de jeu.
- **Boutons câblés de secours** : `PIN_P1` (GPIO0) → **J1-A**, `PIN_P2` (GPIO42)
  → **J2-A** (ils tombaient avant sur J2-A/J2-B).
- Sauvegarde de l'état d'avant la correction : `versions/ino/matrice_duel-avant-boutons.ino`.
- Compilé OK (esp32s3) : 970 996 o de flash (74 %), 92 208 o de RAM (28 %).

## v17 — 2026-09-11  (PROTOCOLE H : l'experience guidee remplace le menu)
- **Nouveau fichier `matrice_duel/protocole_h.h`** — sequenceur du scenario A
  « Preuve d'humanite » (script complet : `SCENARIO-A-PROTOCOLE-H.md`). La
  machine guide deux joueurs de bout en bout, plus de selection de jeu :
  `VEILLE -> ENROLEMENT -> CAPTCHA -> TEST MOTEUR -> DECLARATION -> TEST MOTEUR
  -> ENIGME -> VERDICT -> CLASSEMENT`, ~4 min par binome.
- **Interrupteur `#define PROTOCOLE_H 1`** en tete de `matrice_duel.ino` : a `0`,
  on retrouve exactement le comportement v16 (menu au bouton SELECT). Aucune
  fonction de jeu n'a ete modifiee ; `loop()` a seulement ete scinde
  (`drawGameFrame()` extrait) pour que le protocole puisse dessiner le reste.
- **Les 4 satellites deviennent les 4 reponses.** Nouveau paquet ESP-NOW
  **type=3 `QuizPacket`** `{slot, mode, hue, urg, rev, l1[11], l2[11]}`, diffuse
  un slot par frame (~10 Hz chacun, robuste aux pertes). `matrice_controle`
  sait desormais afficher du **texte** (carte-reponse : cadre teinte joueur,
  revelation verte/rouge, liseret du bouton) et repasse a ses effets d'origine
  2,5 s apres la derniere trame.
- **Les 4 reponses sont AUSSI sur le mur** (4 chips de 48 px, 7 car./ligne) :
  le dispositif reste jouable si les satellites ne sont pas flashes, et surtout
  il reste lisible depuis les fauteuils.
- **Pad** : `T_manette` lit le slot 4 du type=3 et pilote les 3 NeoPixels selon
  le protocole — respiration blanche en veille, couleurs joueurs, **pulsation
  qui accelere avec le chrono** (2 -> 8 Hz), flash vert/rouge a la revelation,
  pulsation commune au verdict.
- **SELECT = « JE REFUSE DE REPONDRE »** pendant une question (-50 points et une
  replique de la machine) ; ailleurs il accelere les ecrans d'attente.
- **Banque de questions** : 10 CAPTCHA a 4 choix + 9 declarations A/B, tirage
  sans repetition. **Enigme finale** generee a l'execution a partir du **nombre
  d'appuis reellement compte** pendant le dernier test moteur (+ 3 leurres) :
  les spectateurs qui regardaient connaissent la reponse.
- **Score unique** (points + jauge d'humanite) et **LISTE DE SURVEILLANCE**
  persistee en NVS (`Preferences`, namespace `protoh`) : top 5 + record affiches
  en veille, survit a une coupure de courant. Le meilleur score recoit
  `HUMANITE EXCESSIVE - SURVEILLANCE RENFORCEE`.
- **Menage dans les compilateurs : 5 scripts remplaces par 2 menus.**
  `compiler-JEU-SIMPLE.bat` (jeu + pad + 4 matrices, menu de jeux) et
  `compiler-JEU-ENIGME.bat` (jeu + pad + 4 enigmes, Protocole H). Chacun couvre
  les **6 cartes** de sa configuration, avec option « TOUT VERIFIER » (compile
  les 3 firmwares sans aucune carte branchee) et un ecran d'aide (cablage,
  qui-est-qui, depannage, gestes de soiree). Les anciens scripts un-par-carte
  sont dans `versions/anciens-compilateurs/` avec un LISEZMOI.
- **Le mode n'est plus a editer dans le code** : `PROTOCOLE_H` est protege par
  `#ifndef` et impose a la compilation par le menu choisi (`-DPROTOCOLE_H=0`
  ou `=1`), chacun dans son propre dossier de build.
- **`compiler.bat` etendu** : 4e argument = defines (passes via `build.defines`,
  la seule propriete ou le coeur ESP32 accepte des `-D` sans casser la detection
  des librairies), 5e = suffixe du dossier de build. Chaque variante a son
  dossier et `upload` televerse **ce** binaire (`--input-dir`) : plus de risque
  de flasher la matrice 2 avec le binaire de la matrice 0 — piege reel de
  l'ancien `compiler-4-matrices.bat`, qui ne passait aucun `MATRIX_INDEX`.
- **Vider la LISTE DE SURVEILLANCE sans reflasher** : depuis l'ecran de veille,
  **maintenir SELECT 5 s** (jauge rouge, puis confirmation). A faire avant
  l'ouverture des portes pour effacer les scores de test.
- Snapshots avant modif : `esp32-hub75/versions/v16-avant-protocole-h/` et
  `matrice_controle/versions/matrice_controle_v2-avant-protocole-h.ino`.
- Compile : duel 74 % de flash, controle 68 %, manette 69 %. **Pas encore flashe.**

## v16 — 2026-09-11  (pad : 3 LED NeoPixel qui reflètent le jeu)
- **Pad remappé** (rangée finale) : `27=J1-A(bit0)`, `14=J1-B(bit1)`,
  `25=J2-A(bit2)`, `33=J2-B(bit3)`, `26=SÉLECTEUR(bit4)`. **GPIO13 = data de 3
  NeoPixels** (plus un bouton).
- **3 LED NeoPixel** (Adafruit_NeoPixel, GPIO13, chaîne `J1-A · J2-A · SÉLECTEUR`)
  qui **reflètent l'état du jeu** : le pad écoute désormais le `StatePacket`
  (type=2) du duel. LED J1-A = teinte J1, LED J2-A = teinte J2, LED sélecteur =
  teinte du jeu en cours ; respiration selon la phase, pulsation du gagnant en
  fin de partie, renfort à l'appui. Sans duel : respiration blanche douce.
- Bits joueurs inchangés → **matrices de contrôle inchangées** (MATRIX_INDEX
  0..3 → bit0..3). Commentaire de pins mis à jour dans `matrice_controle`.

## v15 — 2026-09-10  (regroupement projet + sélecteur dédié bit4)
- **Tous les sketches du projet regroupés dans `matrice-duel/`** : `matrice_duel/`
  (jeu), `matrice_controle/` (4 panneaux satellites), `T_manette/` (pad). Les
  raccourcis `compiler-*.bat` pointent désormais en local.
- **Pad à 5 boutons** (rangée `25 - 27 - [14] - 13 - 26`) : le bouton du **MILIEU
  (GPIO14) devient un SÉLECTEUR dédié sur bit4**. Les 4 autres sont les boutons
  joueurs : `25→bit0` (J1-A), `27→bit1` (J1-B), `13→bit2` (J2-A), `26→bit3` (J2-B).
- **Duel** : lecture du **bit4** (`selLevel/selEdge`) ; « changer de jeu »
  (`switchGame`) passe de `bit1` à **bit4**, donc un bouton joueur ne change plus
  le jeu par erreur en attente. « Jouer » reste sur un bouton joueur (bit2/bit3).

## v14 — 2026-09-10  (diffusion d'état → matrices de contrôle)
- **Émetteur `StatePacket` (type=2)** ajouté (émission seule, même famille « TG »,
  magic `0x5447`, canal 1). Diffusé **~25 Hz** en fin de `loop()` : jeu courant,
  **phase** (veille/attract/jeu/fin), **teintes** des 2 joueurs, **gagnant**, un
  **compteur d'évènements** (incrémenté à chaque victoire via `startVictory`) et le
  **numéro de frame** (pour synchroniser la respiration des panneaux satellites).
- Peer **broadcast** ajouté dans `remoteInit()`; helpers `curPhase()` / `curWinner()`
  qui lisent l'état du jeu en cours. **Gameplay inchangé** : rien d'autre ne bouge.
- Consommé par le nouveau firmware **`ESP-matrix-controle/matrice_controle`** (4
  panneaux 64×64, un ESP32-S3 chacun) qui pulse au rythme du pad et reprend le
  motif/les couleurs du jeu affiché. Snapshot avant modif :
  `esp32-hub75/versions/v13-avant-statepacket/`.

## v13 — 2026-09-05  (fin de partie, effets, veille en scènes)
- **Célébration de fin dans les 5 jeux** : on **garde la dernière image** (figée)
  et on superpose des **feux d'artifice dans la couleur du gagnant** + son nom
  **souligné** et pulsant (`drawVictory` / `startVictory`). Rendu centralisé :
  un seul `flipDMABuffer()` en fin de `loop()`.
- **Puissance 4** : jouable à **2 boutons partagés** (GAUCHE=déplacer,
  DROITE=lâcher, les joueurs se les passent). **Thème à part** violet/magenta :
  orbes de fond, jetons + curseur **pulsants**, **gerbe de particules** à la pose
  → tableau vivant même pour les spectateurs.
- **Tron** : **pulsation** des traits (en plus de la gerbe de sillage v12).
- **Veille** repensée : **scènes d'effets qui se succèdent** (comètes, démo Pong,
  démo Tron…) avec fondu entre elles, plutôt qu'un montage continu ; nom du jeu
  en filigrane.
- **Écran de sélection** : nom du jeu **en bas à droite** + mention « 2 JOUEURS »,
  discret mais lisible.
- Reflashé sur COM14 (128×64) et COM6 (192×64).

## v12 — 2026-09-05  (Tron : gerbe de particules)
- Chaque tête de moto émet une **gerbe de particules** teintée par joueur
  (`TPart`, pool de 90), qui dérive et s'estompe — plus d'effet sur Tron.
- Reflashé sur COM14 (128×64) et COM6 (192×64).

## v11 — 2026-09-05  (5 jeux + veille décorative + 2 formats)
- **+3 jeux** dans le cycle : **Tron** (motos-lumière, bit0/1 = J1 gauche/droite,
  bit2/3 = J2), **Puissance 4** (tour par tour, "déplacer"/"lâcher" par joueur),
  **Duel Réaction** (rouge attends / vert GO, 1er à appuyer, faux départ puni).
  Cycle complet : Duel · Pong · Tron · Puissance 4 · Réaction.
- **Veille décorative** : après ~20 s sans appui (`IDLE_FRAMES`), l'écran repasse
  aux effets (comètes + feuilles) avec un **message d'invitation en filigrane**
  (teinte chaude fondue, jamais blanc-sur-noir) qui cycle « VENEZ JOUER », les
  noms de jeux… Le 1er appui réveille (sans déclencher d'action).
- **Écran de sélection épuré** : **uniquement le nom du jeu**, en teinte chaude
  discrète mais lisible (plus de ligne d'aide « > jouer < jeu »).
- **Deux formats depuis le même code** : `PANEL_CHAIN` 2 = double 128×64 (COM14),
  3 = triple 192×64 (COM6). `REACH` se calcule sur la largeur. Les deux ESP ont
  été flashés.

## v10 — 2026-09-05  (firmware MULTI-JEUX : Duel + Pong + switch)
- Le sketch `matrice_duel` devient le **firmware multi-jeux** de la matrice.
- **Sélecteur** : sur l'écran d'attente/fin, **DROITE(bit3)=jouer**,
  **GAUCHE(bit2)=changer de jeu** (cycle Duel ↔ Pong ↔ …).
- **Pong** porté en C++ (128×64) : 2 raquettes, balle qui accélère, angle selon
  l'impact, premier à 7. Contrôles — J1 SAUT(14)/RECOM(25), J2 FREIN(27)/POUSSÉE(26).
  Même décor (comètes + feuilles).
- Entrées refondues : lecture des **4 bits** manette (niveaux + fronts), bit2/bit3
  acceptent aussi les boutons câblés. `routeInput()` aiguille selon le jeu/écran.
- Prêt à accueillir Tron / Puissance 4 / Tetris-Draft dans la même liste.
- Flashé sur COM14.

## v9 — 2026-09-05  (bonus d'alignement + chrono)
- **Bonus d'alignement** : pose parfaite (aucune perte) = flash blanc de la barre
  + gerbe blanche + **combo** de particules (poses parfaites consécutives, +1
  chacune, plafonné `COMBO_CAP=4`). Aide à finir une partie sans sur-armer.
- **Chrono ~60 s** (`TIMER_FRAMES=3000`) : jauge verticale centrale qui descend
  (ambre → rouge en fin). À l'échéance, **la plus grande plateforme** (surface
  totale) gagne, **PV en départage** (`resolveTimeout`).
- Puissance des particules laissée modérée (`PARTICLE_GAIN 0.22`) pour préserver
  le jeu de timing (attendre les erreurs adverses).
- Flashé sur COM14.

## v8 — 2026-09-05  (2 défaites + salve = précision + durée)
- **Salve proportionnelle à la précision** : `n = nh · (nh/sh) · PARTICLE_GAIN`
  (+ `PERFECT_BONUS` si aucune perte). Pose parfaite = grosse salve, pose qui
  perd de la surface = quasi rien, whiff total = 0 particule. (`sh` tenté,
  `nh` conservé/aligné.)
- **Deux façons de perdre :** (1) **écrouler sa propre plateforme** — la largeur
  de travail rétrécit à chaque mauvaise pose, sous `MIN_WIDTH` (2 px) = défaite ;
  (2) **PV à 0** sous les particules adverses.
- Plus de victoire par portée ni par raze : `REACH` ne fait que plafonner la
  tour (au max, on rejoue sur le sommet pour continuer à tirer).
- Les particules ne rongent plus la hauteur adverse : elles retirent des **PV**
  et rougissent la barre touchée.
- **Durée** réglée par `START_HP` (90) et `PARTICLE_GAIN` (0.22), visée ~20-30 s.
- Flashé sur COM14.

## v7 — 2026-09-05  (points de vie + plateforme qui rougit)
- **Points de vie** : chaque joueur a `START_HP=48` PV, chaque impact = −1 PV.
  Victoire en **vidant les PV adverses** (raser la plateforme n'est plus l'unique
  voie ; la base garde 1 px mini). Atteindre `REACH` reste une victoire.
- **Barre de PV** en haut d'écran (J1 gauche, J2 droite, se vident vers le centre).
- **Rougissement à l'impact** : chaque barre chauffe vers le rouge selon les
  impacts reçus (`shits[]`, plein à `HITS_RED=8`) → le front encaissé vire rouge.
  Helpers `hsvRGB` + `heatColor` (mélange vers 255,45,35).
- `RADIO_DEBUG` repassé à 0 (témoin manette désactivé par défaut).
- Flashé sur COM14 (double matrice 128×64).

## v6 — 2026-09-05  (double matrice + décor "jeu en T")
- **Cible : module DOUBLE matrice 128×64** (`PANEL_CHAIN 2`), flashé sur **COM14**
  (l'ESP32-S3 CH343 s'est retrouvé sur COM14). `REACH` abaissé à **14** (portée
  adaptée au champ plus court ; repasser à 20 pour la version 3 dalles/192×64).
- **Décor repris de `ESP-matrix-T` (T_fx.h)** : comètes **ambre montantes**
  (1/4 rouges) sur toute la largeur + **feuilles vert→marron** qui tombent, le
  tout atténué (`DECOR_DIM 0.75`). Remplace l'ancien décor de feuilles vertes.
- **Manette T corrigée** : le vrai firmware est `ESP-matrix-T/T_manette`
  (pins 14/25/27/26), protocole MAGIC `0x5447`/VER 3/`type=1`. L'ancien mapping
  (`0x4D45`) rejetait tout. Mapping : GAUCHE(bit2)=J1, DROITE(bit3)=J2.
- Témoin radio de diagnostic en haut à gauche (`RADIO_DEBUG`).
- Ports : manette=COM5 (CH340), matrices S3=CH343 (COM14 ici).

## v5 — 2026-09-05  (manette sans fil ESP-NOW)
- Récepteur **ESP-NOW** intégré, même protocole que `ESP-matrix-controle`
  (`manette_capteurs`) : MAGIC `0x4D45`, VER 2, **canal 1**.
- **1 manette / 2 boutons** : bitmap `buttons` → **bit0 (NEXT) = J1**,
  **bit1 (PREV) = J2**. Les 2 boutons câblés (GPIO0/42) restent actifs en secours.
- Build : flash 68 % (pile WiFi), RAM 17 %. Reflashé sur COM6.

## v4 — 2026-09-05  (portage ESP32-S3 / HUB75)
Version matérielle du duel dans `esp32-hub75/matrice_duel/`.

- **Cible** : ESP32-S3 + adaptateur Seengreat (V2 par défaut), **3 dalles HUB75
  64×64 chaînées** → 192×64. Lib `ESP32-HUB75-MatrixPanel-I2S-DMA` (v3.0.15),
  double buffer, ~50 img/s.
- Logique portée fidèlement du proto web v3 (barres, glissement, pose, salves ∝
  hauteur, érosion/recul, victoire portée 20 ou tour rasée). Couleurs HSV,
  feuilles 7 px atténuées (valeur ≤ 70).
- **2 boutons** vers GND : J1 = GPIO0 (BOOT), J2 = GPIO42 (modifiables en tête).
  Écran d'attente + « J1/J2 GAGNE », n'importe quel bouton relance.
- Build OK : **flash 24 %**, RAM 10 %. **Téléversé sur COM6** (ESP32-S3 = pont
  CH343 ; le CH340/COM5 est le Nano).
- Script : `esp32-hub75/compiler-matrice_duel.bat` (détection auto du port).

## v3 — 2026-09-05
**Le duel se joue dans la LONGUEUR.** Stacker pivoté de 90° : J1 (gauche) et
J2 (droite) se font face au bout des 3 dalles.

- Chacun empile un **pont de barres verticales** qui **avance vers le centre**
  à chaque pose. La barre glisse en hauteur, un bouton la pose devant la
  précédente ; l'excédent de **hauteur** est coupé.
- Chaque barre **tire droit devant** sur toute sa hauteur → salve ∝ hauteur
  posée (+ bonus pose parfaite). On se vise bien **l'un en face de l'autre**.
- Les particules **érodent la pointe adverse** ; rongée à zéro, la pointe
  **recule** (portée perdue).
- **Victoire** : atteindre le centre (portée 20) OU raser la tour d'en face.
- Couleurs HSV du stacker (J1 vert / J2 cyan), particule jaune pâle, érosion
  rouge, feuilles 7 px atténuées : inchangé.
- `CFG.REACH`, `COL_W`, `dmgDivisor`, `perfectBonus` en tête de fichier pour
  l'équilibrage.

## v2 — 2026-09-05
**Refonte du concept** : on part du **OASIS Stacker** (empiler = aligner des
plateformes) et on en fait un **duel**. Deux tours face à face (J1 gauche,
J2 droite) sur les 3 dalles du bas (192×64).

- Mécanique stacker reprise : rangée qui glisse, un bouton pour poser, ce qui
  dépasse la rangée du dessous est **coupé** ; `ROW_H=4`, `ROWS=14`,
  `START_WIDTH=24`, `widthCap 24→16→8`, vitesse qui monte avec la hauteur.
- **Nouveau** : chaque rangée posée **tire une salve** vers la tour adverse,
  proportionnelle à sa **largeur** (1 particule / 3 px + bonus de pose parfaite).
  Bien empiler = plus dommageable.
- Les particules **érodent** la rangée sommet adverse ; rongée à zéro elle
  **tombe** (l'adversaire perd de la hauteur). La base de pose de l'adversaire
  change donc en direct → sabotage mutuel.
- **Victoire** : atteindre le sommet (14) OU raser la tour d'en face.
- Couleurs reprises du stacker (barres **HSV** + liseré haut/bas) ; J1 teintes
  vertes, J2 cyan. Particule jaune pâle `#fff2a8`, érosion rouge `#ff4d5e`.
- Décor : **feuilles 7 px atténuées** (inchangé depuis v1).
- Contrôles : un bouton par joueur — J1 `F`/`Espace`, J2 `J`/`Entrée`.

### À faire / à tester en vrai
- **Équilibrage** : l'érosion rase parfois trop vite → ajuster `dmgDivisor`,
  `perfectBonus`, ou plafonner les dégâts par salve.
- Manettes physiques (bouton unique) + portage ESP32/FastLED.
- Intégrer les 2 dalles du haut (score / gagnant / spectacle).

## v1 — 2026-09-05
Première ébauche jouable du module **parallèle** (2 dalles au-dessus, 3 dalles
en dessous). Ce v1 ne teste QUE le jeu sur les **3 matrices du bas**.

- Champ : 3 dalles 64×64 côte à côte → **192 × 64 LEDs**, paysage.
- Duel symétrique : chaque joueur tient une **plateforme plein-hauteur** sur son
  bord et tire des particules **dans la largeur**.
- **Érosion** : chaque impact retire une couche (colonne) de la rangée visée du
  mur adverse. `wallThick=6` couches par rangée.
- **Percée** : une rangée entièrement érodée devient un trou ; les tirs le
  traversent jusqu'au **noyau** adverse (`coreHP=20`). Noyau à 0 = victoire.
- Décor : **feuilles de 7 px** de long (contre 2 avant), **atténuées**
  (`leafAlpha=0.28`) pour ne pas gêner la lecture du jeu.
- Code couleur repris des autres jeux matrice : J1 vert `#39d353`, J2 cyan
  `#38d0ff`, particule jaune pâle `#fff2a8`, érosion rouge `#ff4d5e`.
- Contrôles clavier 2 joueurs — J1 : `Z`/`S` viser, `D`/`Espace` tirer ·
  J2 : `↑`/`↓` viser, `←`/`Entrée` tirer. Tir soutenu si touche maintenue.

### À faire (idées v2)
- Portage ESP32/FastLED (la logique est déjà en grille).
- Intégrer les 2 dalles du haut (score géant / spectacle / gagnant).
- Manettes physiques (potentiomètre viser + bouton tirer) comme les autres jeux.
- Régénération lente du mur ? bonus de cadence ? à décider au test réel.
