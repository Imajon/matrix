# Leap Smoke — fumée vivante perturbée par la main, sur matrice LED

PC (1x Leap Motion, suivi d'une main) → UDP → ESP32 (simulation + rendu de fumée).

## Concept

Une fumée évolue en permanence par elle-même sur la matrice (champ de
mouvement animé par bruit), même sans personne. Quand une main passe
au-dessus du capteur Leap Motion, elle injecte de la densité et "souffle"
la fumée localement selon sa position et son déplacement.

## Architecture

```
pc/                  # tourne sur le PC
  config.py          # constantes (terrain, réseau, calibration Leap)
  leap_client.py      # WebSocket Ultraleap, suit UNE main (verrouillée par id)
  network.py          # encodage binaire + envoi UDP de la position de la main
  main.py             # boucle principale (60 fps)

esp32/
  smoke_matrix/smoke_matrix.ino   # simulation de fumée + rendu (tout tourne ici)
  hockey_matrix/, wiring_test/    # ancien concept hockey 2 joueurs (conservé pour référence)
```

Le PC ne fait que suivre la main et transmettre sa position (17 octets par
paquet) — toute la simulation (grille de densité, écoulement, perturbation)
tourne sur l'ESP32. Ça reste léger sur le réseau et permet à terme d'ajouter
des matrices : chaque module reçoit la même position de main et son propre
`MATRIX_OFFSET_X` détermine la tranche qu'il anime.

## Étape 1 — calibrer le mapping main → position sur la matrice

Dans `pc/config.py` :
- `HAND_X_RANGE_MM`, `HAND_Z_RANGE_MM`, `INVERT_HAND_X/Y` : amplitude et sens
  des axes. Lance `python main.py`, bouge la main : si la position ne suit
  pas le bon axe ou va dans le mauvais sens, ajuste ici.
- Le log toutes les 0.5s affiche les mains brutes vues par le capteur et la
  position calculée de la main suivie — utile pour calibrer sans avoir à
  regarder la matrice en même temps.

## Étape 2 — premier test

1. Flash `esp32/smoke_matrix/smoke_matrix.ino` (renseigne `WIFI_SSID` /
   `WIFI_PASS`).
2. Note l'IP affichée au moniteur série, mets-la dans `config.ESP32_IP`.
3. `cd pc && pip install -r requirements.txt && python main.py`
4. La fumée doit déjà bouger toute seule sans main. Passe la main au-dessus
   du capteur : elle doit la perturber/souffler localement.

## Paramètres de la simulation (dans `smoke_matrix.ino`)

- `FLOW_SPEED` : vitesse de l'écoulement ambiant (fumée qui vit seule).
- `DECAY` : dissipation par frame (plus proche de 1 = fumée plus persistante).
- `HAND_RADIUS` : rayon d'influence de la main.
- `HAND_INJECT` : densité injectée sous la main.
- `HAND_PUSH_GAIN` : force du "souffle" en fonction de la vitesse de la main.
- `AMBIENT_SEED_RATE` : probabilité de naissance spontanée de fumée par pixel/frame.

## Historique : pourquoi un seul capteur, un seul joueur

On est passé par un concept hockey à 2 joueurs / 2 capteurs avant d'arriver
ici. Le blocage : le service Ultraleap standard ne suit qu'**un seul device
actif à la fois**, et l'API multi-device moderne de LeapC
(`LeapSubscribeEvents`) n'est exportée par **aucune** version du SDK
disponible (service installé, kit "multi-device" expérimental, kits 4.1.0 et
5.0.0-preview téléchargés). Plutôt que de continuer à dépendre d'un SDK
introuvable, le concept a été simplifié à un seul capteur et un seul joueur.

`pc/leapc-python-bindings/` et `pc/leapsdk_override/` sont des restes de
cette tentative (clone du repo officiel + reconstruction manuelle d'un SDK) —
plus utiles ici, tu peux les supprimer.

## Étendre à plusieurs matrices

1. Augmente `CANVAS_W`/`CANVAS_H` dans `config.py`.
2. Sur chaque nouvel ESP32, change `MATRIX_OFFSET_X` dans le `.ino`.
3. Le PC envoie le même paquet UDP à toutes les IP (passer `network.Sender`
   à une liste d'adresses, ou utiliser une diffusion broadcast/multicast).

## Limites connues / à affiner ensemble

- Le mapping 3D Leap → 2D est une hypothèse de montage (capteur à plat, face
  vers le haut) — à calibrer empiriquement (étape 1).
- Le bruit utilisé pour l'écoulement ambiant est une combinaison de sinus
  bon marché (pas un vrai Perlin/Simplex) — suffisant visuellement, mais on
  peut affiner si le mouvement paraît trop régulier/répétitif.
- Le scintillement WiFi (barres rouges, déchirement d'image) observé sur le
  concept hockey a été traité par `WiFi.setSleep(false)`, une vitesse I2S
  plus basse, et le double buffering — ces correctifs sont repris dans
  `smoke_matrix.ino`.
