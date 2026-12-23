# Matrices LED HUB75

Projets pour matrices LED HUB75 64x64 pilotées par ESP32 / ESP32-S3.

| Dossier | Contenu |
|---|---|
| `ESP-borne-voix` | Borne de jeu programmée à la voix : serveur Python (Raspberry Pi), matrice, pad |
| `ESP-enigme-64x64` | Énigme, cartes, démos vidéo, manettes ESP-NOW |
| `ESP-matrix-controle` | Effets et console de contrôle de plusieurs matrices |
| `ESP-matrix-squares` | Effets, jeux et simulateur dans le navigateur |
| `matrice-duel` | Jeux à deux, manettes, RFID, HuskyLens |
| `_Proto2026` | Prototypes : casse-briques, circuit, planète, pluie, sable, shooter, pong, matrices en T, vidéo, Leap Motion |

## À remplir avant de compiler

- WiFi : `TON_WIFI` et `TON_MOT_DE_PASSE` dans les sketchs qui se connectent.
- `ESP-borne-voix` : remplacer `A_REMPLIR` dans `matrice.ino` et `pad.ino` par le jeton du serveur (`token.txt`, créé au premier lancement) et mettre la clé Mistral dans `serveur/cle.txt`.

## Fichiers absents

Les images tirées de vidéos ou de logos ne sont pas publiées : `videos.h`, `video_attract.h`, `video_game.h`, `video_frames.h`, `mix_frames.h`, `logo.h`, `vid.bin`, `full.bin`.
Les sketchs qui les incluent ne compilent pas sans elles. Les vidéos se regénèrent avec `_Proto2026/ESP-matrix-video/convert_video.py`, le logo avec `ESP-matrix-controle/matrice_effets/conv_logo.py`.
