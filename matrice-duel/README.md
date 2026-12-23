# Matrice Duel — Stacker

Module **parallèle** : 2 dalles au-dessus, 3 dalles en dessous. Ce prototype teste
le jeu sur les **3 matrices du bas** (192 × 64 LEDs).

**Duel de stacker, dans la longueur.** On garde le principe du
[OASIS Stacker](../ESP-oasis-stacker) — empiler en alignant des plateformes —
mais pivoté de 90° : J1 (gauche) et J2 (droite) se font **face** au bout des
dalles. Chacun empile un **pont de barres verticales** qui **avance vers le
centre**. Chaque barre posée **tire droit devant sur sa hauteur** vers la pointe
adverse : plus tu poses **haut et aligné**, plus tu **érodes** l'autre. La pointe
adverse rongée à zéro **recule**.

**But :** atteindre le centre (portée 20) **ou** raser la tour d'en face.

## Lancer
Ouvrir `index.html` dans un navigateur.

## Contrôles (un bouton par joueur)
| | Poser la rangée |
|---|---|
| **J1** (gauche, vert) | `F` ou `Espace` |
| **J2** (droite, cyan) | `J` ou `Entrée` |
`Échap` = rejouer.

## Réglages
Tout est dans l'objet `CFG` en haut du `<script>` : `ROW_H`, `ROWS`,
`START_WIDTH`, `widthCap`, vitesses, `dmgDivisor` (dégâts par largeur),
`perfectBonus`, et le décor (feuilles : nombre / longueur 7 px / atténuation).
La logique est en pixels/grille pour un portage ESP32/FastLED direct.

Snapshots figés dans `versions/` (v1 = ancienne piste « murs/noyau », v2 = stacker duel).
