# Matrice Pong — Changelog

## v1 — 2026-09-05
Prototype web du Pong à 4 boutons, pour le module double matrice (128×64).

- 2 raquettes (J1 gauche vert, J2 droite cyan), balle qui accélère à chaque
  échange, angle donné par le point d'impact sur la raquette. Premier à 7.
- Contrôles 4 boutons — J1 `W`/`S`, J2 `↑`/`↓` (manette : SAUT/RECOM. et
  FREIN/POUSSÉE).
- Même code couleur + décor atténué (comètes ambre/rouge + feuilles) que le duel.
- Score en filigrane sur la dalle + filet central pointillé.

Prévu : intégration au **menu multi-jeux** de la matrice (un bouton « switch »
bascule Duel ↔ Pong), puis portage ESP32/HUB75.
