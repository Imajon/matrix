# Changements

## v1 — 2026-10-05
Proto navigateur : 4 motifs, question/succès/échec, finale commune. Snapshot `versions/proto-v1.html`.

## v2 — 2026-10-05
Énigmes = le visuel (alignement, stroboscope, Lissajous, serrure à chiffres), capteurs, indices 3 niveaux, typo serif. Snapshot `versions/proto-v2.html`.

## v3 — 2026-10-05
CARRÉ = alignement par 4 badges différents (badges virtuels A–F dans le proto). Serveur de suivi `serveur/` (Python stdlib) + interface web : avancement par équipe, noms joueurs/équipes. Snapshot `versions/proto-v3.html`.

## cartes v2 — 2026-11-02
- `compiler.bat` unique (menu des sketchs + port, FQBN choisi selon le sketch) ; anciens .bat dans `versions/bat/`.
- `cartes` : le Space Invaders devient jouable par ESP-NOW (3 vies, score, vagues plus rapides, GAME OVER) ; un appui interrompt le diaporama, retour auto après GAME OVER ou 30 s d'inactivité. Snapshot avant : `versions/cartes-v1-diaporama.ino`.
- Nouveau sketch `cartes_manette` (ESP32) : GPIO 12 = gauche, 14 = tir, 27 = droite. Protocole `CJ` (0x434A), canal 1.

## cartes v3 — 2026-11-02
- Menu de sélection de jeu (gauche/droite = choisir, tir = lancer) : INVADERS ou **TRON** (1 joueur vs ordi, gauche/droite = tourner, grille 32×32). Snapshot avant : `versions/cartes-v2-invaders-seul.ino`.

## cartes v4 — 2026-11-02
- Jeu **TETRIS** au menu (3 jeux). Gauche/droite = déplacer (répétition), tir = tourner, gauche+droite = chute rapide. Grille 10×20, prochaine pièce, compteur de lignes, vitesse +1 niveau / 10 lignes. Snapshot avant : `versions/cartes-v3-menu-invaders-tron.ino`.

## cartes v5 — 2026-11-07
- Menu : haut/bas (bit3/bit4) choisissent aussi le jeu, pour le pad joystick `matrice-duel/J_manette` (même protocole `CJ`). Gauche/droite gardés pour `cartes_manette`. Snapshot avant : `versions/cartes-v4-avant-menu-haut-bas.ino`.

## cartes v6 — 2026-11-07
- TETRIS : **bas** (bit4) maintenu = chute rapide (gauche+droite marche toujours). Les lignes pleines clignotent en blanc 450 ms avant de disparaître (jeu en pause pendant ce temps). Snapshot avant : `versions/cartes-v5-avant-tetris-bas-clignote.ino`.

## cartes v7 — 2026-11-08
- Diaporama : les scènes cartes sont remplacées par les effets de `ESP-matrix-squares/squares_64x64` — **CARRÉS**, **HORIZONTAL**, **VERTICAL** (10 s chacun, traînées arc-en-ciel, vitesse en px/ms).
- **TRON** : trait de 1 px (grille 64×64), 1 px / 38 ms cadencé sur l'horloge (plus de saccades), ordi qui voit 16 cases devant.
- Nouveau jeu **PLATEFORME** (4ᵉ au menu) : gauche/droite = courir, tir ou haut = sauter (maintenu = plus haut). Niveau infini calculé (marches, trous, pièces +50), score = distance + pièces, 3 vies.
- Snapshot avant : `versions/cartes-v6-avant-demo-carres-plateforme.ino`.

## cartes v8 — 2026-11-08
- Diaporama : retour aux effets de démo de `matrice-duel/matrice_controle` — **POINTS** (billes verticales à rebond), **CARACT** (tableau de texte survolé), **CUBE** (carrés qui s'étendent), monochromes, ~18 s chacun avec fondu. Remplace les effets squares_64x64 de la v7. Snapshot avant : `versions/cartes-v7-avant-demo-matrice-controle.ino`.

## cartes v9 — 2026-11-08
- TRON : pilotage en **directions absolues** au joystick (haut/bas/gauche/droite = la moto part dans cette direction, demi-tour ignoré). Avec `cartes_manette` (pas de haut/bas), gauche/droite = aller à gauche/à droite.

## cartes v10 — 2026-11-08
- TETRIS : colonnes libres (gauche 1–15, droite 47–61) utilisées pour les effets — **faisceaux** arc-en-ciel qui jaillissent des lignes complètes vers les bords, **onde de choc** (aux couleurs de la pièce) quand une pièce est posée en chute rapide.
- Cadre = toute la matrice : il **pulse** aux couleurs de la pièce en cours, plus vite avec le niveau, et s'éclaire sur les lignes / poses rapides. Puits marqué par deux murs discrets.
- Score en **filigrane** (grand, très sombre) derrière le puits. Pièce suivante et compteur de lignes retirés.
- Snapshot avant : `versions/cartes-v9-avant-tetris-effets.ino`.

## cartes v10 — 2026-11-08
- Nouveau jeu **MOTS** (5ᵉ au menu) : tetris de lettres. Un mot de 6 lettres est affiché en haut, une lettre tombe à la fois (gauche/droite = déplacer, tir = échanger avec la suivante, bas ou gauche+droite = chute rapide). Une rangée ne disparaît que si elle **écrit le mot**. Si elle est pleine mais fausse, elle reste (en gris). Une lettre à la bonne place s'affiche en vert. Un mot réussi donne +100 × n° du mot et le mot suivant arrive, puis la chute accélère.
- **2 JOUEURS** dans tous les jeux : les manettes sont reconnues par leur adresse MAC (1ʳᵉ entendue = J1, 2ᵉ = J2). Si les deux sont allumées au menu, le titre affiche « 2 JOUEURS » et le jeu lancé passe en 2 joueurs. Invaders : 2 vaisseaux (J2 cyan), vies/score communs. Tron : J2 remplace l'ordi. Tetris : deux puits côte à côte, le premier qui déborde perd. Plateforme : coopératif, la caméra suit le premier. Mots : chacun son tour (case bleue J1, verte J2).
- TETRIS : l’onde de pose rapide traverse aussi le puits, dans les interlignes entre les cases (elle passe à travers les pièces sans les cacher).
- Même onde de choc dans les autres jeux : Invaders (envahisseur touché, vaisseau touché), Tron (crash), Plateforme (réception d’un grand saut, pièce, chute), Mots (lettre posée et mot réussi, dans les interlignes entre les rangées).
- Snapshot avant : `versions/cartes-v10-avant-mots.ino`.

## cartes v11 — 2026-11-08
- TETRIS : **pulsation continue** dans la grille éteinte entre les cases (l'interligne et l'intercolonne de 1 px) : un front diagonal traverse le puits à travers les pièces, aux couleurs de la pièce en cours, cadencé sur le battement du cadre (2 battements par passage, plus rapide avec le niveau). Marche aussi en 2 joueurs (dans chaque puits).
- **Choix 1 JOUEUR / 2 JOUEURS** après le choix de chaque jeu (n'importe quelle direction = basculer, tir = lancer). 2 J présélectionné si deux manettes sont allumées ; « MANETTE 2 ? » clignote si on choisit 2 J avec une seule. Le titre du menu redevient « CHOIX ».
- Snapshot avant : `versions/cartes-v10b-avant-onde-grille-choix-joueurs.ino`.

## cartes v12 — 2026-11-08
- TETRIS : la pulsation de grille n'est plus régulière, elle répond au jeu avec 5 formes différentes :
  - pièce posée → **anneau** qui s'élargit autour d'elle ;
  - pose rapide → **croix** qui part du point d'impact ;
  - ligne(s) complète(s) → **bande** qui remonte le puits (plus longue avec le nombre de lignes) ; tetris (4 lignes) → en plus **balayage** latéral + **diagonale** inverse ;
  - niveau +1 → deux **diagonales** croisées ;
  - de temps en temps (4 à 12 s, au hasard) une diagonale ou un balayage spontané, de couleur et durée variables.
- Snapshot avant : `versions/cartes-v11-avant-pulsations-evenements.ino`.
