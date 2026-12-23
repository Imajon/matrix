# Changements — ESP-matrix-squares

Snapshots numérotés dans [`versions/`](versions) : on y copie le `.ino` **avant**
d'itérer dessus, pour pouvoir revenir en arrière sans dépendre de git.

## enigme_64x64

### v4 — 28 sept 2026 — attraction vidéo « influenceuseV1 »

Retour à une vidéo en boucle hors jeu (comme la v2), mais sur toute la
mécanique corrigée de la v3 (plus aucun des bugs de la v2). Vidéo source :
`_Proto2026/ESP-matrix-video/Video64x64/influenceuseV1.mp4`, convertie via
`convert_video.py --seconds 6 --fps 24` → `bibliotheque/influenceuseV1.h`
(144 frames, 64x64, 1,1 Mo de flash) copiée en `video_frames.h`.

- Partition **huge_app** à nouveau nécessaire (vidéo embarquée) —
  `compiler-enigme_64x64.bat` (déjà configuré ainsi, défaut COM21).
- Aucun changement de mécanique : grammaire badge/question, fenêtre 5 s,
  logs série, textes recentrés — tout ça reste celui de la v3.

### v3 (suite) — 24 sept 2026 — bug « TROP LENT » instantané

**Vrai bug**, pas un souci de rythme : dans `loop()`, `now = millis()` était
capturé **avant** `pollNFC()`. Quand ce même appel déclenchait
`startQuestion()` (badge de réveil), `roundStartAt` recevait un `millis()`
plus récent que ce `now` déjà en main. Juste après, `now - roundStartAt`
(entiers non signés `uint32_t`) était donc négatif en théorie → débordement
vers une valeur énorme → la fenêtre de réponse était jugée dépassée
**instantanément**, dès le tout premier badge, à chaque essai. Fix : `now`
est recalculé après `pollNFC()`.

Ajouté en parallèle pour le diagnostic : logs `[REVEIL]` / `[TAP]` /
`[IGNORE]` / `[RESULT]` sur le port série (115200 bauds), et fenêtre de
réponse allongée à 5 s (plafond 15 s) pour les tests manuels.

### v3 — 24 sept 2026 — retour à une attraction minimale (sans vidéo)

Vidéo mise de côté temporairement pour observer la mécanique badge/question
sans la complexité de la vidéo par-dessus. Attraction = écran noir, invite
« BADGE ? » (taille 2, cyan) qui respire. Partition par défaut (plus besoin
de `huge_app`, la vidéo ne pesait plus sur la flash) — `compiler.bat
enigme_64x64 COM21` suffit à nouveau ; la v2 reste dans `versions/` pour
réactiver la vidéo plus tard.

**Bug corrigé au passage (déjà présent en v1 et v2)** : l'écran de résultat
(`ST_RESULT`) n'était dessiné qu'une fois à l'entrée de l'état ; avec le
double buffer actif, chaque tick suivant faisait alterner l'affichage entre
cet écran et le dernier visuel d'attraction dessiné avant lui — d'où le
clignotement « TROP LENT / vidéo » observé en v2. Toutes les frames sont
maintenant redessinées à chaque tick, y compris pendant le résultat.

### v2 — 23 sept 2026 — attraction vidéo

Remplace les effets particules par une vraie vidéo en boucle (repris de
`_Proto2026/ESP-matrix-video`) : `video_frames.h` (copie de
`bibliotheque/video_journal5.h`) rejoue en boucle continue tant qu'aucun
badge n'est passé. Le premier badge coupe la vidéo et lance la question,
comme en v1 ; au retour en attraction après un round, la vidéo reprend là où
elle en était (pas de redémarrage).

- Moteur d'effets particules (CARRÉS/HORIZONTAL) retiré, plus utilisé.
- Partition **huge_app** requise (la vidéo embarquée occupe ~1,1 Mo de
  flash) : `compiler-enigme_64x64.bat` dédié (défaut port COM21, la carte
  Seengreat v2 de test), au lieu du `compiler.bat` générique du dossier.
- Compilé OK (`esp32:esp32:esp32s3:PartitionScheme=huge_app`).

### v1 — 23 sept 2026 — premier prototype testable

Premier module de la série d'énigmes icebreaker PÉPITE (10 modules à
crescendo prévus, voir discussion). Grammaire d'entrée commune à toute la
série : **on compte les passages de badge**.

- Visuel hors jeu repris de `squares_64x64` (effets CARRÉS + HORIZONTAL
  uniquement), avec invite « BADGE ? » en fondu.
- Un premier badge réveille la borne et affiche une question (ne compte pas
  comme réponse) ; la fenêtre de réponse s'ouvre aussitôt — rythme rapide,
  matérialisé par une barre de temps en bas d'écran (verte → ambre → rouge).
- OUI/NON : passages **impairs = OUI**, **pairs = NON** (1 = OUI, 2 = NON).
  NOMBRE : le nombre de passages **est** la réponse.
- Anti-rebond 350 ms entre deux passages comptés ; fenêtre glissante 2,8 s
  sans nouveau passage, plafonnée à 9 s depuis le réveil (le jeu ne traîne
  jamais).
- 8 questions de test (4 OUI/NON, 4 NOMBRE), tirage sans répétition immédiate.

Matériel identique à `ESP-nfc-pn532/pn532_matrix_pcf8575` (PN532 I2C SDA=11
SCL=13, adresse 0x24).

## signal_128x64

### v4 — 3 août 2026 — fond allégé

Le fond entrait en concurrence avec ce qu'il faut lire vite (sol, items,
joueur). Il ne raconte plus rien, il donne juste la profondeur.

- **Onde de porteuse supprimée** de l'aire de jeu (et sa jumelle pointillée
  pendant les bugs). L'accord se lit désormais uniquement dans le bandeau —
  crochet + aiguille — plus l'amplitude du dérèglement lui-même.
- Dans le bandeau au repos, la sinusoïde est remplacée par une **réglette +
  curseur**, au même endroit que l'accordeur : un seul emplacement à apprendre.
- Grandes figures géométriques lointaines remplacées par de simples poussières
  (7 points, v=16) ; trame intermédiaire allégée (un pointillé tous les 32 px
  au lieu de 24, plus les bornes verticales supprimées).
- Pluie : 20 gouttes au lieu de 46, plus courtes (2–5 px) et plus sombres.
- **Parallaxe conservée** : les trois vitesses (0,12 / 0,30 / 0,55 contre 1
  pour le sol) sont intactes — c'est l'écart de vitesse qui donne la
  profondeur, pas la quantité de motifs.
- Rappel « P2 PLAFOND » (ou « C PLAFOND » avec le Nunchuk) pendant les 4
  premières secondes d'une partie : sans lui, le premier passage sans sol
  prenait le joueur en traître.

Construit avec le cœur **esp32 3.3.11** (les versions précédentes l'étaient
avec le 2.0.17 — la mise à jour s'est faite entre-temps, d'où le binaire qui
passe de 55 % à 69 % de flash).

### v3 — 3 août 2026 — manette sans fil

Ajout du récepteur ESP-NOW : le jeu accepte un Nunchuk branché sur un **second
ESP** ([`nunchuk_emetteur/`](nunchuk_emetteur), v1), tout en gardant P1/P2 et le
potentiomètre actifs en parallèle. Choix du transport et protocole documentés
dans [PROTOCOLE-SANSFIL.md](PROTOCOLE-SANSFIL.md).

- Z = saut, C = gravité, manche gauche/droite = fréquence d'accord (position
  absolue, comme une molette).
- Appairage automatique par diffusion : aucune adresse MAC à saisir.
- Les appuis voyagent en **compteurs**, pas en fronts : une trame perdue ne
  fait pas disparaître un saut.
- Failsafe à 300 ms : boutons relâchés, bandeau « MANETTE PERDUE », la partie
  continue avec les commandes locales. Compteurs resynchronisés au retour.
- Toutes les entrées passent par `mergeInputs()` / `takeJump()` / `takeFlip()` :
  le jeu ne sait plus d'où vient un appui, ce qui rend le plan B (récepteur
  déporté en UART) local à une seule fonction.
- Tampon de saut de 7 images au passage : un appui juste avant l'atterrissage
  est conservé au lieu d'être perdu.
- `REMOTE_ENABLE false` rend exactement le comportement de la v2.

Coût : 55 % de flash (contre 24 %), 16 % de RAM (contre 9 %) — la pile WiFi.

### v2 — 3 août 2026

- Image retournée de 180° à l'envoi (`FLIP_X` / `FLIP_Y` en tête du `.ino`) :
  sur l'installation les panneaux sont montés tête-bêche par rapport au câblage
  de référence. Le retournement est fait **au moment de l'envoi au panneau
  uniquement** — la logique de jeu reste dans le sens normal, donc rien d'autre
  n'est à ajuster. Si un jour un seul axe est faux, passer l'autre à `false`.

### v1 — 3 août 2026

Premier jet du jeu de plateforme monochrome sur les deux panneaux chaînés
(128x64), boutons P1/P2 du PCF8575 et potentiomètre sur GPIO 9.

- Coureur vers la droite : P1 saute (hauteur dosable au maintien), P2 **inverse
  la gravité**, y compris en l'air — c'est le deuxième verbe du jeu et le
  rattrapage au-dessus d'un trou.
- Passages **sans sol du tout** (annoncés par des chevrons) : il faut courir au
  plafond. Dents de plafond ailleurs, pour que la bascule ne soit pas gratuite.
- Pas de vies ni de mort instantanée : une jauge d'**intégrité du signal**. Un
  obstacle ne bloque pas, il abîme et repousse sur son sommet ; sortir de
  l'écran coûte cher et fait repartir sur une passerelle (« resync »).
- **Bugs à raccorder au potentiomètre** : décalage, écho, inversion, trame,
  sens inversé. Le dérèglement visible est proportionnel à l'écart de réglage,
  et il ronge l'intégrité tant qu'il dure. Accordeur dans le bandeau du haut
  (crochet + aiguille) et sinusoïdes superposées dans l'aire de jeu.
- Paquets sains (losange) contre paquets **corrompus** (contour qui tremble) :
  gros points, mais déclenchent un bug.
- Décor : pluie du sketch `pluie_pcf8575` passée en monochrome + deux couches
  géométriques lointaines — quatre vitesses de défilement (0,12 / 0,30 / 0,55 /
  1) pour la parallaxe. La pluie tombe vers le haut quand la gravité est
  inversée.
- Rendu via un tampon monochrome 8 bits : les dérèglements travaillent sur
  l'image finie au moment de l'envoi au panneau, d'où leur aspect « panne
  d'appareil ». L'inversion vidéo plafonne à un gris moyen (deux panneaux tout
  blancs = des ampères pour rien).

Compilé et téléversé (COM7) : 24 % de flash, 9 % de RAM.
