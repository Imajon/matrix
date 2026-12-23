# CHANGELOG — ESP-matrix-controle

## matrice_controle V2 — Monochrome + réaction par bouton (2026-09-10)
- **Retour au MONOCHROME** (blanc, luminosité seule) : plus de couleurs ni de
  motif par jeu. Le panneau retrouve l'esprit « effets d'origine ».
- **Mode DÉMO par défaut** : effets monochromes plein cadre qui se succèdent avec
  fondu (onde concentrique · bandes défilantes · plasma).
- **Réaction par bouton** : chaque panneau ne répond qu'à **UN** bouton du pad,
  celui de son `MATRIX_INDEX` (0..3). À chaque appui de ce bouton → une **vague
  monochrome** (anneau qui s'étend). Mapping : 0→bit0 SAUT, 1→bit1 RECOMMENCER,
  2→bit2 FREIN, 3→bit3 POUSSÉE (soit 2 boutons par joueur, un panneau chacun).
- Sans appui pendant ~4,4 s → **retour en démo**. N'écoute plus que la trame pad
  (`type=1`) ; le `StatePacket` du duel n'est plus utilisé par les panneaux.
- **À flasher avec un `MATRIX_INDEX` différent par carte** (dans le .ino, ou
  `-DMATRIX_INDEX=n`). Version couleur/par-jeu conservée dans
  `matrice_controle/versions/matrice_controle_v1-couleur-parjeu.ino`.

## matrice_controle V1 — Panneau satellite du duel (2026-09-10)
- **Nouveau sketch `matrice_controle/`** : panneau HUB75 64×64 (ESP32-S3 +
  Seengreat, brochage repris de `matrice_effets`) qui **pulse en synchro avec
  MATRICE DUEL**. Un firmware, flashé sur **4 cartes identiques** (4 panneaux).
- **Écoute seule** ESP-NOW canal 1, famille « TG » (`0x5447`) :
  - **manette / pad** (`InputPacket` type=1) → chaque appui = **beat** instantané ;
  - **duel** (`StatePacket` type=2, ajouté au duel en v14) → **jeu courant**,
    phase, **teintes des 2 joueurs**, gagnant, numéro de frame.
- **Un motif plein cadre par jeu**, dans les couleurs des joueurs : DUEL (champs
  opposés + couture pulsante), PONG (barre qui balaie), TRON (carrés
  concentriques), CIRCUIT (rayons tournants), LETTRES (bandes qui défilent),
  OISEAU (onde qui bat des ailes), PLATFORM (plateformes qui montent), INVADERS
  (grille qui descend). **Respiration synchronisée** sur la frame du duel ; le
  **beat du pad** ouvre l'amplitude ; **flash de victoire** en fin de partie dans
  la couleur du gagnant.
- **Dephasage auto par MAC** (`MATRIX_INDEX = -1`) : les 4 panneaux forment une
  vague cohérente sans éditer un numéro par carte. Sans duel entendu → **mode
  démo** (anneaux qui respirent, teinte qui dérive) réagissant quand même au pad.
- Raccourci **`compiler-matrice_controle.bat`** ajouté. Compile en ~68 % de flash.

## Firmware V20 — Logo 40 ANS eps en demo
- **VISAGE retire de la rotation** (`EFF_ON`=0) : plus propose en SUIVANT/PRECEDENT
  ni en demo. L'effet reste code (reserve) ; indices inchanges, manette compatible.
- **Nouvel effet `LOGO`** (bitmap 64x64 `logo.h`, genere de `LOGO_40_ANS_EPS-noir.jpg`
  par `conv_logo.py`) : logo « 40 ANS eps 1986-2026 » centre, avec FONDU d'entree/
  sortie (`LOGO_FADE_MS`) et GLITCH furtif par rafales (bandes decalees + carres de
  couleur, esprit OISEAU), actif uniquement hors fondus.
- **Logo recadre + annee nette** : le bitmap ne contient que le bloc « 40 ANS + eps »
  (cale en haut) ; « 1986-2026 » est redessine dessous en police 5x7 (net, lisible),
  tous deux attenues par le fondu.
- **Insere automatiquement en mode demo, sur base temporelle** : le logo revient
  environ toutes les `DEMO_LOGO_PERIOD_MS` (=2 min) et interrompt l'effet en cours
  quel qu'il soit, affiche `DEMO_LOGO_MS` (=8 s), puis l'effet reprend. `demoUpdate()`
  gere deux minuteurs independants (rotation d'effet + logo) et met la rotation en
  pause pendant le logo.
- **Hors rotation manette** : `EFF_LOGO` est une reserve (`EFF_ON`=0, index apres
  STROBE) — les indices des effets existants sont inchanges, la manette reste
  compatible et le bouton SUIVANT/PRECEDENT ne tombe jamais sur le logo.

## Console — 3 effets (geometrie, texte, pluie)
- **GEOMETRIE** : superposition de contours de formes (carre/cercle/losange/hexagone)
  de tailles differentes qui se translatent et se croisent (esprit CARRE).
- **TEXTE** : bandeau de texte defilant droite->gauche (police 5x7, `TEXTE_DEFIL`).
- **PLUIE** : gouttes qui tombent en colonnes (vitesses/longueurs tirees par colonne)
  avec trainee qui s'estompe.
  Tous les trois etales plein cadre et actives par defaut en plein ecran.

## Console — 3 variantes d'effets
- **3 nouveaux effets plein ecran** (actives par defaut), variantes d'effets
  existants, etales plein cadre : ONDES CROISEES (ONDE -> interference de 3
  sources), SPECTRE MIROIR (SPECTRE -> barres depuis le centre), ZONES TRANCHE
  (ZONES -> lignes de contour nettes).

## Console — Quitter local + potentiometre glitch
- **Quitter le plein ecran est LOCAL** : fermer sur un poste ne ferme plus les
  autres ecrans (plus de synchro sur la fermeture).
- **Potentiometre GLITCH** (slider dans la barre plein ecran) : fait varier
  l'intensite d'un glitch (bandes horizontales decalees, par a-coups) applique en
  post-rendu sur la sortie. 0-100 %, memorise (localStorage + config) et
  synchronise LAN. (Les "variantes" d'effet restent cote firmware ; la console
  simule le glitch.)

## Console — Deux effets (fond+masque), halos pleins, role machine
- **Mode DEUX EFFETS pour le mapping** : un effet sur le MASQUE (palmier) et un
  effet sur le FOND (hors masque), independants. Fleche HAUT = effet masque,
  fleche BAS = effet fond (boutons ◐ Masque / ◑ Fond). L'effet-masque se rend sur
  un 2e canvas (fgcv) warpe (matrix3d) + masque alpha du feuillage -> il n'apparait
  QUE sur le palmier, cale sur le mur. Aucun des deux -> masque BLANC statique.
  (Remplace l'ancienne polarite ◐ Zone.)
- **HALOS blancs PLEINS** : rendu solide (cellules jointives, blanc pur) au lieu
  des pointilles LED, pour la luminosite maximale (flag `solid` + branche dans
  renderDotsFS).
- **ROLE machine** (local, non synchronise) : bouton en haut a gauche
  "Principal · mapping" / "Secondaire · ecran". Le SECONDAIRE ne suit jamais le
  mapping (ni les halos) en synchro ; le PRINCIPAL, une fois sur le mapping, ignore
  les effets classiques venus des autres -> chaque poste garde son affichage.
- Les effets CONSERVENT leurs reglages (rotation) quand ils jouent en fond ou en
  masque (`setupCanvas`). Config etendue (content + contentBg).

## Console — Effets-cache cochables, halos, bascule auto
- **Cases "mapping" par effet** : chaque carte a une case "mapping" -> l'effet
  devient disponible comme cache. Le bouton ◐ Cache ne fait defiler QUE les effets
  coches. Memorise (localStorage + config serveur), synchronise LAN.
- **3 HALOS blancs** (mapping only, luminosite MAX) pour tester l'eclairage du
  feuillage : `halo_center` (grandit du centre), `halo_v` (haut->bas),
  `halo_h` (gauche->droite). Passage 10 s, balaient TOUT l'ecran (5e arg gx =
  largeur plein cadre passe au DRAW). Exclus de la rotation ambiante par defaut.
- **Bascule AUTO de l'effet-cache toutes les 10 min** parmi les effets coches
  (mapAutoTick dans la boucle de rendu ; se reinitialise a chaque changement manuel).
- **Les effets CONSERVENT leur reglage (rotation) dans le mapping** : un effet
  joue en cache avec sa propre rotation `fsRot[effet]`.

## Console — Etalement plein ecran, persistance "en dur", masque-cache
- **Effets ETALES en continu** en plein ecran (oscillo, spectre, zones, ciel,
  fenetres) : au lieu de se repeter (2 copies visibles), le motif est ETALE sur
  toute la largeur = UN seul effet plein cadre. Nouveau set `FS_EXTEND` (x continu)
  distinct de `FS_WIDE` (repli des motifs periodiques : vertical, points, vie…).
- **Calage sauvegarde "EN DUR"** : warp 4 coins, rotations et cases plein ecran
  sont ecrits dans `console-config.json` par le serveur de sync (nouveaux endpoints
  GET/POST `/config`). Recharge au demarrage -> le calage REVIENT apres actualisation
  et se partage entre tous les PC. localStorage reste le repli hors serveur.
- **MASQUE-CACHE** (touche **M**, bouton **◐**) : un effet defile DERRIERE la
  silhouette du feuillage, qui l'occulte (ex. ciel etoile + filantes, plasma…).
  L'effet se rend plein cadre sur le canvas, une SILHOUETTE (matte alpha generee
  depuis le masque, calee sur les 4 coins) le decoupe. Polarite (**Maj+M**) :
  effet DANS LE CIEL (le palmier fait ecran) ou effet DANS LE PALMIER (seul le
  feuillage s'allume). Choix memorise (config). Le serveur sert aussi les fichiers
  statiques.
- **Bouton ◐ Zone** dedie (barre plein ecran) : bascule "◯ dans le ciel" /
  "⬤ sur palmier" en un clic (= l'effet n'apparait QUE sur le cache blanc). Si
  aucun effet-cache n'est choisi, le clic en met un par defaut (ciel) pour voir le
  mode tout de suite. Equivalent clavier : Maj+M.

## Console — Mapping + plein ecran bord a bord + rotation (console.html)
- **Plein ecran BORD A BORD** : suppression de la marge, de la bordure et du
  letterbox 16/9. Le canvas remplit desormais tout l'ecran (`inset:0`), la barre
  de commandes et l'aide passent en OVERLAY (ne rognent plus l'image). Necessaire
  pour le mapping (l'image doit remplir exactement la sortie projecteur).
- **Nouvel effet MAPPING** (type image) : image fixe `mapping/projector_output_1920.png`
  pre-deformee pour n'eclairer que le feuillage peint du mur (palmier/bananier),
  le reste en noir. Affichee telle quelle plein cadre. Ce n'est PAS un effet de la
  dalle LED (rendu image, pas de points). Selectionnable comme les autres effets.
- **Calage LIVE du mapping** — WARP 4 COINS (perspective/keystone), memorise par
  effet et synchronise LAN. L'image est un `<img>` transforme en perspective
  (matrix3d) depuis 4 coins libres.
  - Normal : GLISSER = deplacer, MOLETTE = zoomer.
  - Bouton **◇ Coins** / touche **C** : mode edition -> 4 poignees (TL/TR/BR/BL)
    a glisser pour redresser le trapeze (keystone).
  - Clavier : `+`/`-` zoom, Maj+fleches = deplacement fin, `0` = reset (plein cadre),
    `R` = pivoter (agit sur les coins). Par defaut : matrice identite -> l'image
    remplit exactement le cadre, bord a bord. Console uniquement.
  - Poignees placees 25% A L'INTERIEUR du coin (le vrai coin est extrapole) : on
    peut faire DEBORDER l'image hors de la zone de projection tout en gardant les
    poignees attrapables. Prehension avec offset -> AUCUN saut au clic.
  - L'image du mapping = MASQUE COMPLET de la fresque (tout le feuillage :
    palmier gauche, bananier+cocotier, arbres de droite, plantes du bas), embarque
    en data URI. Remplace l'ancienne image pre-deformee cropee au cadre projecteur.
- **Rotation par effet, CONSOLE UNIQUEMENT** : bouton `⟳` dans la barre plein ecran
  et touche **R** (Maj+R = sens inverse). 0/90/180/270°, memorisee par effet
  (localStorage), synchronisee entre PC (LAN). En 90/270° le contenu est agrandi
  pour rester bord a bord. N'affecte pas le firmware.
- **Image du mapping EMBARQUEE** en data URI (~29 Ko) dans console.html : elle
  s'affiche partout (file://, serveur de sync) sans dependance de chemin. Corrige
  le cas ou la vignette/plein ecran restait noir (le serveur ne servait que la page).
- **Serveur de sync** : sert desormais aussi les fichiers statiques du dossier
  (images…), avec protection anti path-traversal.
- Le mapping est un element CONSOLE UNIQUEMENT : il n'est jamais envoye a la
  matrice/firmware (la dalle est pilotee par la manette, la console ne fait que
  refleter/projeter).
- Badge du nombre d'effets rendu dynamique. Sauvegarde avant edition :
  `console-backup-avant-mapping.html`.

## V19
- **LIGNE refaite en particules PERPENDICULAIRES** : au lieu de points qui
  scintillent sur place, des particules TRAVERSENT la ligne centrale
  perpendiculairement, chacune a une position ALEATOIRE le long de la ligne.
  Elles sont les plus vives au passage sur la ligne (ce qui la fait deviner) et
  renaissent ailleurs en fin de course. Pot = amplitude de la traversee ;
  variante = orientation H/V.
- **Halo du CUBE sur le ruban LED** : l'effet CUBE etant centre, le cadre restait
  sombre. Desormais le halo du cube DEBORDE sur le ruban : tout le cadre respire,
  synchronise avec l'expansion des carres (`cubePh`).
- **VIE : le bouton 3 (variante) RESET la vie** — nouveau semis immediat (le type
  de semis suit toujours la variante : soupe / amas / planeurs).
- **Deux nouveaux effets a CARACTERES** (police 5x7 integree) -> **25 effets en
  service** (`EFF_ACTIVE 25`, cote manette aussi) :
  - **CARACT** : ton TEXTE (`CARACT_TXT`, personnalisable) est ETALE sur la
    surface (grille 10x8) et revele par le bruit deux-tons a derive erratique de
    THRESH : le texte apparait/disparait par plaques mouvantes. Defile d'une ligne
    si le texte depasse une page. Pot = densite (seuil de revelation).
  - **MOTS** : une particule TRACE les lettres d'un mot pixel par pixel (colonne
    par colonne) ; chaque pixel allume s'estompe ensuite, donc les premieres
    lettres s'effacent pendant que les dernieres s'ecrivent. Mot fini -> mot
    suivant, CENTRE. Liste `MOTS_LISTE` personnalisable ; pot = vitesse.
  - Note : CARACT + EMPIRE (version precedente de V19) ont ete FUSIONNES en un
    seul CARACT personnalisable ; EMPIRE (bandeau defilant) est retire.
- Snapshots de l'etat precedent dans `versions/` (`matrice_effets_v18.ino`,
  `manette_capteurs_v18.ino`).

## V18
- **La manette devient aussi une manette OSC sans fil pour TouchDesigner**, en
  PLUS de piloter les matrices en ESP-NOW (les deux tournent en meme temps).
  Modifie uniquement `manette_capteurs` (snapshot de l'etat precedent dans
  `versions/manette_capteurs_v17.ino`).
  - **Activation A LA DEMANDE, pas a chaque boot** : le mode OSC change le canal
    radio de TOUT le systeme, on ne l'allume donc que si on le demande. Il faut
    **maintenir un bouton enfonce pendant le reset/mise sous tension**
    (`WIFI_BOOT_BUTTON`, defaut = bouton GLITCH / GPIO16, pendant
    `WIFI_BOOT_HOLD_MS` = 400 ms). Sinon la manette demarre normalement (ESP-NOW
    seul, canal `RADIO_CHANNEL`). Mettre `WIFI_BOOT_BUTTON -1` = WiFi toujours ON
    au boot ; `WIFI_ENABLE 0` = retire la partie WiFi/OSC du binaire.
  - Reglages en tete : `WIFI_SSID` / `WIFI_PASS` (a remplir), `PC_IP` (l'ordi qui
    fait tourner TD), `OSC_PORT` (defaut 9000), `OSC_HZ` (50).
  - Envoi OSC **encode a la main, sans aucune librairie** (fidele a l'esprit du
    sketch). Cote TD : un `OSC In CHOP` sur `OSC_PORT`. Adresses :
    - continu (chaque trame) : `/manette/pot` `/sensorA` `/sensorB` (float 0..1),
      `/manette/effet` `/variante` `/glitch` `/boutons` (int) ;
    - impulsion a l'appui (facon note-on) : `/manette/next` `/prev`
      `/variante_trig` `/glitch_trig` (int 1).
  - **Cohabitation radio** : en mode OSC on se connecte a la box AVANT
    `esp_now_init()`, on ne force plus le canal ni `WiFi.disconnect()`, et le peer
    de diffusion passe a `channel 0` (= canal courant). CONSEQUENCE : le canal
    ESP-NOW devient celui de la box. La manette imprime ce canal au boot -> le
    reporter dans `RADIO_CHANNEL` de `matrice_effets.ino` (ou fixer la box sur un
    canal 2,4 GHz stable), sinon les matrices ne recoivent plus rien.
  - Repli automatique : si la box ne repond pas (`WIFI_TIMEOUT_MS`), la manette
    revient a l'ESP-NOW seul sur `RADIO_CHANNEL`. Reconnexion box suivie en loop.
  - **Le recepteur `matrice_effets` n'est pas modifie** : seul `RADIO_CHANNEL`
    est a ajuster au canal de la box quand on travaille en mode OSC.

## V17
- **CARRE retire de la rotation** (garde en reserve avec TUNNEL/STROBE).
- **FENETRE eclatee en 6 effets distincts** dans la liste principale : CONTOURS,
  NAPPES, DIAGO, DAMIER, GRILLE, THRESH (bruit deux-tons erratique). Plus de
  selection par bouton 3.
- Deux nouveaux effets : **CADRE** (carre blanc + particule sur le perimetre,
  pot = taille) et **FORME** (circuit electrique orthogonal a 6-8 virages +
  particule, pot = choix du circuit).
- **TOUT MONOCHROME par defaut** : `MONO_SAT 0` (blanc pur, plus de teinte). VIE,
  ONDE, SPECTRE, VCARRES, VISAGE forces en gris pur.
- **ONDE** : bien plus lente, pot = vitesse (gamme lente).
- **VIE** : pot = vitesse (cadence) ; densite de semis fixe.
- **ZONES** : luminosite -20 %.
- **ECLAIRS** (apercu console) : forme plus longiligne (zigzag fin pleine hauteur).
- **22 effets en service** (`EFF_ACTIVE 22`). console.html a jour (22 vignettes).

## V15
- **Cadre LED WS2812 synchronise avec l'image** ajoute au recepteur
  (`matrice_effets`). Un cadre de **36 LED (9 par cote : gauche/haut/droite/bas)**
  cable en serie autour de la matrice REFLETE les bords de l'image : a chaque
  frame on echantillonne les bandes de bord du framebuffer et on prend le pixel
  le plus lumineux de chaque bande. Consequences directes :
  - un effet qui touche un bord (ONDE, VERTICAL, ZONES, POINTS...) allume les LED
    de ce bord ; un effet centre (CARRE, ECLIPSE) laisse le cadre sombre ;
  - le SENS de l'effet se retrouve dans le cadre (une bande qui descend a l'ecran
    descend sur les LED). Synchro AUTOMATIQUE avec tous les effets, sans code par
    effet. Lissage temporel (nblend) pour eviter le clignotement ; le cadre
    "casse" aussi quand le glitch est actif.
  - Pilotage via RMT (bibliotheque **FastLED**), independant du I2S/DMA du HUB75
    -> aucun conflit avec l'affichage.
  - Reglages en tete de sketch : `LED_STRIP_ENABLE` (0 = compiler sans le ruban
    ni dependance FastLED), `LED_STRIP_PIN` (defaut **9** ; libres sur S3 :
    9/10/11/12/13), `LED_PER_SIDE` (10), `LED_STRIP_BRIGHT` (60), `LED_EDGE_DEPTH`
    (profondeur d'echantillonnage), `LED_STRIP_GAIN` (reactivite), et le mapping
    du cablage `LED_SIDE_ORDER` / `LED_SIDE_REVERSE` (a ajuster apres test visuel).
  - Cablage : DATA sur `LED_STRIP_PIN`, **alim 5 V dediee** (~60 mA/LED en blanc
    plein, 36 LED -> jusqu'a ~2,2 A theorique ; bien moins a brightness 60),
    **GND commun** avec l'ESP ; resistance ~330 Ω en serie sur la data recommandee.
  - Protocole ESP-NOW **inchange** : rien a modifier cote manette.
- Deux nouveaux effets -> **16 effets en service** :
  - **CUBE** : cube central plein + carres qui s'etendent en s'estompant (halo
    floute). Pot = taille du cube.
  - **LIGNE** : ligne centrale seulement SUGGEREE par des points scintillants,
    concentres pres d'elle. Pot = etalement ; bouton 3 = orientation H/V.
- **FENETRE** : nouvelle version (bouton 3, v5) = bruit THRESHOLD deux-tons a
  mouvement erratique, zone en carres (mosaique, forme conservee), flou de bouge
  par moments.
- **POINTS** : nouvelle version (bouton 3, v3) = va-et-vient horizontal sur
  plusieurs rangees, a la meme vitesse.
- console.html : versions ajoutees (apercus Points/Fenetre cyclent), cartes CUBE
  et LIGNE ; 16 effets.

## V14
- Nouvel effet **VIE** (jeu de la vie de Conway) : automate cellulaire torique,
  cellules mortes en fondu (trainee), re-semis auto a l'extinction/stagnation.
  Vitesse = cadence ; pot = densite ; bouton 3 = type de semis. -> 14 effets.
- **VCARRES** : colonnes toujours reparties sur toute la largeur ; le pot regle
  desormais la LARGEUR des blocs (largeur de ligne), plus leur nombre.
- **ZONES** : le pot regle le CONTRASTE (gris plat -> franc noir/blanc), plus le
  zoom (zoom fige a une valeur moyenne).
- **FENETRE** : glitch integre RETIRE (le bouton glitch general reste libre de
  l'ajouter). Bouton 3 = 5 VERSIONS : contours organiques, nappes organiques,
  diagonales, damier, grille de points.
- **POINTS** : bouton 3 = 3 VERSIONS : grille + mobiles H/V, grille + mobiles
  diagonaux, constellation libre.
- console.html : toutes les vignettes a la meme resolution 64×64 ; Points/Fenetre/
  Vie ajoutees, les apercus de Points et Fenetre cyclent leurs versions.

## V13
- Deux nouveaux effets monochromes, penses pour explorer d'autres registres :
  - **POINTS** : un fond de points FIXES discrets (constellation immobile) que
    traversent quelques points MOBILES vifs en LIGNE DROITE (vitesse constante),
    avec une courte trainee soulignant l'axe. Pot = densite du fond ; variante =
    mode de bord (enroulement torique / rebond) + nombre de mobiles (3 ou 5).
  - **FENETRE** : la matrice comme fenetre sur une SURFACE plus grande. Un motif
    geometrique dessine dans l'espace-monde defile en translation derriere la
    fenetre ; par moments, une rafale de GLITCH decale des bandes de lignes en X
    (signal casse) puis l'image se recale. Variante = motif (points / diagonales
    / damier / croix / briques) ; pot = taille de la tuile (zoom).
  -> 13 effets en service (`EFF_ACTIVE 13`). Snapshots V12 dans versions/.

## V12
- GLITCH progressif au potard : d'abord rien, puis le decalage en X monte, puis
  des traits et des points apparaissent (plus de plancher d'intensite).
- Effet SQUARES retire (l'ancien "parcours de carres"). -> 11 effets en service.
- ECLAIRS : apparition par a-coups (rafales) ; chaque coup tire au sort simple /
  ramifie / double.
- ZONES : les nappes naissent au centre et se propagent ; rendu plus sombre et
  monochrome pur (blanc, sans teinte).
- CARRE : le potard fait davantage evoluer densite + vitesse des motifs.
- ONDE : le potard fait evoluer le nombre d'anneaux ET la vitesse.

## V11
- GLITCH refait : dessin dans un tampon d'image (FBr/FBg/FBb) puis present() qui
  DECALE horizontalement des bandes de lignes (facon signal casse) + quelques
  artefacts. Avant : que des artefacts additifs.
- Nouvel effet SQUARES : parcours de LED sur des carres concentriques avec
  trainee (l'effet "carre" d'origine de squares_64x64). -> 12 effets en service.
- Page web console.html : recap des 12 effets (apercus animes dot-matrix) + de la
  telecommande, plein ecran, detail au clic. Publiee en Artifact.

## V10
- ECLIPSE : le potard regle desormais la POSITION de la lune (de gauche a droite
  du soleil) ; soleil moins diffusant (couronne reduite a deux anneaux fins).
- ZONES : plasma refait a partir d'un VALUE-NOISE anime (2 octaves + interpolation
  temporelle) ; le potard regle le ZOOM (frequence spatiale).
- Nouvel effet VCARRES : vertical a carres pleins de 5x5 avec trainee ; potard =
  nombre de blocs. -> 11 effets en service.
- Effet VISAGE : affiche desormais la silhouette de visage_src.png (bitmap
  visage.h), sur laquelle le glitch s'applique.

## V9
- Correctif panneau : PANEL_RES_X est la largeur d'UN module. Config remise a
  1 panneau 64x64 (RES_X 64, CHAIN 1) -> fin du scintillement / image hors ecran.
- Recepteur : quand la manette est perdue, le glitch se coupe (plus de glitch
  fantome fige en mode demo).
- Manette (ESP32 CLASSIQUE) : potentiometre deplace de GPIO4 (=ADC2, mort avec la
  radio) vers GPIO34 (ADC1). C'est LA raison pour laquelle le pot marchait dans
  le test (sans radio) mais pas dans la manette.
- compiler.bat : FQBN par sketch — matrice = esp32:esp32:esp32s3 ; manette et
  test = esp32:esp32:esp32 (ESP32 classique). 3e argument pour forcer un FQBN.

## V8
- ECLAIRS plus naturels : le canal principal descend puis "atterrit" en se
  divisant en 2 ou 3 ramifications qui divergent jusqu'au bas (le potard choisit
  2 ou 3).
- Manette ramenee a 4 BOUTONS + 1 POTENTIOMETRE (config minimale) :
  12 = SUIVANT, 14 = PRECEDENT, 27 = VARIANTE, 16 = GLITCH. Plus de selection
  directe d'effet (navigation SUIVANT/PRECEDENT sur les 10 effets).
- SENSOR_COUNT passe a 0 (pas de capteurs A/B) : vitesse et couleur restent aux
  valeurs medianes cote recepteur. Le potard garde son role (reglage effet, ou
  intensite du glitch quand le glitch est actif).

## V7
- 5 nouveaux effets : ECLAIRS, ZONES (ancien plasma monochrome remis en
  service), VISAGE (fixe, support des glitchs), CIEL (etoiles + filantes),
  ECLIPSE. -> 10 effets en service (EFF_ACTIVE 10). TUNNEL/STROBE toujours codes
  mais hors service.
- Surcouche GLITCH globale, activee par un BOUTON dedie (GPIO13) : a l'appui,
  les glitchs (dechirures, blocs de bruit, pixels parasites) apparaissent
  par-dessus l'effet en cours. Le potentiometre regle alors leur INTENSITE ;
  quand le glitch est OFF, le potentiometre regle l'effet comme avant.
- Flag glitch ajoute dans la trame (flags bit2), taille inchangee.
- Manette : 8e bouton (GPIO13) pour le glitch.

## V6
- Variante MEMORISEE PAR EFFET : la manette garde variantOf[effet]. Revenir sur
  un effet retrouve sa variante (au lieu d'un compteur global partage).
- Reduction a 5 effets en service (EFF_ACTIVE 5) : CARRE, ONDE, VERTICAL,
  OSCILLO, SPECTRE. Le bouton SUIVANT et la demo ne cyclent que sur ces 5 ;
  TUNNEL et STROBE restent dans le code du recepteur mais ne sont plus proposes.
- Le potentiometre (GPIO4, ADC1) agit sur chaque effet (deja cable en V5) ;
  probleme materiel de soudure corrige cote manette.

## V5
- Protocole PROTO_VER 2 : ajout d'une VARIANTE (compteur) et d'un POTENTIOMETRE
  (0..255) dans la trame (champs pad/pad2 reutilises, taille inchangee).
- Manette : declenchement A L'APPUI (front descendant), plus au relachement.
  Nouveau role des boutons — 12/14/27/16/17 = selection directe (Carre, Onde,
  Vertical, Oscillo, Spectre) ; PIN18 = effet SUIVANT (cycle) ; PIN5 = VARIANTE
  de l'effet en cours.
- Potentiometre ajoute sur la manette (PIN_POT = GPIO4, ADC1) : 3e reglage
  continu, propre a chaque effet.
- Chaque effet gagne une variante et un parametre "pot" :
  CARRE tailles/densite, ONDE sens/espacement, VERTICAL axe/nombre,
  OSCILLO forme d'onde/harmonique, SPECTRE miroir/hauteur, TUNNEL sens+spirale/
  nombre, STROBE motif/rapport cyclique.

## V4
- Effet CARRE refondu pour scintiller beaucoup moins : plus de particule
  rapide qui file, mais trois carres concentriques STABLES de tailles
  differentes (18/38/58). Chaque carre est rempli d'un motif (points, lignes,
  damier, carres imbriques) dont la densite "respire" (le pas oscille), et les
  motifs se succedent dans le temps, decales d'un carre a l'autre — donc chaque
  carre a sa propre densite.
- compiler.bat : detection automatique du port COM de l'ESP (par VID du pont
  USB-serie) ; saisie manuelle si plusieurs cartes.

## V3
- VERTICAL : remplace les bandes arc-en-ciel par le mouvement lineaire vertical
  de la simulation matrix squares (particules a trainee).
- Rendu MONOCHROME global (option `MONOCHROME`, defaut true) : blanc teintable,
  le capteur couleur decale une teinte peu saturee. `MONOCHROME false` = couleur.
- 4 nouveaux effets monochromes pour musique electronique : OSCILLO (forme
  d'onde), SPECTRE (egaliseur a barres), TUNNEL (starfield), STROBE (damier
  pulse).
- Manette : passe de 3 a 7 boutons, un par effet — CARRE=12, ONDE=14,
  VERTICAL=27, OSCILLO=16, SPECTRE=17, TUNNEL=5, STROBE=18.

## V2
Effets 1 et 2 remplaces par ceux de la simulation "matrix squares", a la
demande : CARRE (LED parcourant des carres concentriques, porte de
squares_64x64) et ONDE (anneaux concentriques depuis le centre, porte de
l'effet "Ondes" du simulateur). L'effet VERTICAL (bandes) est conserve.
Renommage coherent des deux cotes (enum, boutons). Broches boutons de la
manette : CARRE=12, ONDE=14, VERTICAL=27.

## V1
Premiere version. Deux sketches :

- **matrice_effets** — recepteur HUB75 (ESP32-S3 + adaptateur Seengreat), rend
  3 effets couleur plein ecran (64x64) : ONDE (plasma), BANDES HORIZONTALES,
  BANDES VERTICALES. Ecoute une manette en ESP-NOW ; sans manette, les trois
  effets defilent tout seuls (mode demo).
- **manette_capteurs** — emetteur (n'importe quel ESP32), 3 boutons (un par
  effet) + 2 capteurs resistifs (vitesse / couleur), diffusion ESP-NOW.

Protocole PROTO_VER 1 (magic 0x4D45). Appairage automatique : le recepteur
s'accroche au premier emetteur valide entendu. Etat latche (effet + capteurs)
renvoye ~50 Hz -> tolerant aux pertes de trame.
