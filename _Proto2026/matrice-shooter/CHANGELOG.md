# Matrice Shooter — Changelog

## Simulateur 64x128 (simulateur-64x128.html)
- Rendu "vraie dalle" : 16x32 cellules = 64x128 LEDs rondes individuelles, portrait,
  fond de LEDs éteintes, teintes d'allées, ligne de défense fine, couture entre les 2 panneaux 64x64
- Contrôle au POTENTIOMÈTRE (slider) comme sur l'ESP32 (+ clavier/glisser)
- Même moteur que le jeu (blocage des tirs, paquets/barres/cubes, indexation puissance...)

## v18
- Cubes et barres STOPPENT tous les tirs (laser inclus) tant qu'ils ne sont pas détruits
  (le laser transperce toujours fantassins/brutes, mais est bloqué par les blocs)
- Portage ESP32 : nouveau sketch 64x128 (ESP-matrix-shooter, panneau virtuel 2x64x64), potentiomètre G/D

## v17
- Flux d'ennemis INDEXÉ SUR LA PUISSANCE prise (fireLevel + shotLevel + effectif) :
  plus le joueur monte, plus les spawns sont fréquents, les paquets gros et les blocs robustes
- Difficulté globale = score + niveau + puissance ; reste progressive

## v16
- Enchaînement chorégraphié (ALLÉES) : paquet DERRIÈRE une barre, puis paquet / barre / paquet /
  plus grosse barre ; paquets de plus en plus gros (selon step & niveau)
- CUBES : plus gros ennemis, blocs pleins NxN (PV partagé), descendent tout droit et bloquent
- ILLUMINATION COMPLÈTE au toucher pour tout bloc multi-cases (murs, cubes, barres bonus)
- Rendu des blocs par boîte englobante (drawBlock) -> gère barres 1 rangée ET cubes 2D

## v15
- Barres (murs ET bonus) à PV PARTAGÉ : tirer n'importe où sur la barre draine un compteur commun ;
  la barre rétrécit puis DISPARAÎT D'UN BLOC une fois assez tirée (plus de segments/trous individuels)
- Récompense de barre bonus accordée à la disparition du bloc
- En-tête d'allée : PV partagé compté une seule fois par barre

## v14
- BARRES DE BONUS horizontales fusionnées (couleur du type) : récompense UNIQUE accordée
  seulement quand toute la barre est cassée -> raréfie / espace la prise de bonus
- Rendu de fusion généralisé aux murs (acier) ET aux barres bonus ; un trou scinde la barre

## v13
- Classement déplacé CENTRÉ EN HAUT, seulement 3 entrées (chips), avec FLASH au changement de rang
- Murs / barres horizontales FUSIONNÉS en un seul bloc continu (plus 3 carrés espacés) ;
  un trou percé scinde la barre en deux segments distincts

## v12
- SCORE GÉANT centré avec halo
- PALIERS DE COULEUR du score : blanc <120 · vert <300 · cyan <600 · or <1000 · magenta >=1000
- CLASSEMENT TEMPS RÉEL (panneau à droite) : le score courant s'insère et se surligne à son rang,
  et grimpe en direct ; scores persistés (localStorage ms_scores), amorcés avec des valeurs par défaut

## v11
- Ennemi MUR : barre horizontale (segments acier) qui BLOQUE les tirs de ses colonnes ;
  il faut percer un trou pour atteindre ce qu'il y a derriere. Descend tout droit, -1 au contact.

## v10
- On tire AUSSI sur les bonus : ils deviennent des BARRIÈRES à casser
  (hp = nombre de tirs nécessaires, de 1 à 50 ; plus la récompense est forte, plus il faut tirer)
    troupe/+vie  = 1 tir
    +vitesse     = plusieurs tirs
    +nombre tir  = beaucoup de tirs (jusqu'à 50)
- La cadence et le nombre de tirs se GAGNENT en cassant ces bonus (plus dérivés de l'effectif)
- Tir SOUTENU dès le départ (cadence de base rapide)
- Ennemis : après la ligne, ils avancent DOUCEMENT (FREED_FALL relevé)
- CODE COULEUR des items : rouge/orange ennemis · vert +vie · or +vitesse · cyan +nombre de tirs
- En-têtes d'allée colorés par type ; bonus non cassés à temps = ratés (passent)

## v9
- Progression STAGÉE des débloquages (difficulté croissante & addictive) :
    Phase 1 (0-9)   Recrue   -> on banque des VIES (tir simple lent)
    Phase 2 (10-29) Tireur   -> la VITESSE de tir monte (cadence 34 -> 15)
    Phase 3 (30+)   Escouade/Peloton/Bataillon -> le NOMBRE de tirs monte (x2 -> large -> laser)
- HUD affiche la phase courante et le PROCHAIN débloquage (carotte de progression)
- Taille de l'avatar alignée sur les phases

## v8
- L'EFFECTIF fait office de vie : chaque impact ennemi = -1 effectif, partie finie à 0
  (retrait du compteur de vies séparé de la v7)
- Tir plus doux au début : démarrage au palier Recrue (cadence lente 42), seuils de paliers relevés
- SCORE GLOBAL cumulé et persistant (localStorage ms_global), affiché dans le HUD et à l'écran de fin

## v7
- Système de VIES (3). L'effectif ne sert plus de jauge de vie (il reste croissance + puissance de feu)
- Les ennemis ne blessent QU'AU CONTACT de l'avatar : au-delà de la ligne, ils QUITTENT leur colonne
  et convergent vers l'avatar -> -1 vie au contact
- Invulnérabilité brève après un coup (avatar clignote), game over à 0 vie

## v6
- Bonus ramassés AU CONTACT de l'avatar (ne se tirent plus) -> il faut se placer dessous pour grossir
- Ennemis tués au tir avec DISPARITION PROGRESSIVE (animation de mort qui s'estompe) + brutes plus coriaces
- Arrivée ralentie -> progression plus longue et lisible

## v5
- Troupes en mode ALLÉES : fantassins (1 coup, en GROUPE COMPACT) + brutes plus ou moins fortes
  (grosses, couleur orange->cramoisi selon la force, rétrécissent à chaque impact)
- LIGNE DE DÉFENSE basse : un ennemi qui la franchit SE LIBÈRE et fonce sur l'avatar
  (ligne + assaillants clignotants -> sensation forte même en LED)

## v4
- Deux STYLES qui alternent en vrais NIVEAUX (longs) :
  - ALLÉES : grille découpée en 4 couloirs typés (bonus / ennemi) -> tension spatiale
  - LIBRE : plus de couloirs, spawn partout
- Compteur de niveau + bandeau "NIVEAU n", difficulté qui monte (score ET niveau)
- Afficheur MATRICE : un seul chiffre cumulé en haut de chaque allée (somme du contenu),
  plus de chiffres par cellule (les cibles ne sont que des points colorés)
- Feedback explicite :
  - tir STOPPÉ par la 1re cible touchée + collision anti-tunneling (balle/cible qui se croisent)
  - ennemis qui s'enfoncent (rétrécissent) à chaque impact + flash blanc
  - éclats de LEDs (burst) à chaque kill et chaque catch
  - avatar qui pulse en blanc quand il grossit / clignote rouge quand il encaisse

## v3
- Avatar "effectif" : porte un NOMBRE qui grossit (bonus +/×) / rétrécit (dégâts)
- Apparence évolutive : pyramide de LEDs qui grandit avec le nombre
- Compétences par paliers, gagnées/perdues selon le nombre
  (tir simple -> double -> large -> laser)
- Game over quand le nombre atteint 0

## v2
- Ennemis qui ripostent (tirs violets)
- Power-ups : rafale / tir large / laser (via bonus verts)
- Combos (multiplicateur de score)
- Vagues d'ennemis, high-score sauvegardé (localStorage)

## v1
- Base : canon en bas, tir auto vers le haut
- Ennemis rouges (PV) + bonus verts, rendu matrice LED, 3 vies, montée de niveau
