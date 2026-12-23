# Matrice Duel — ESP32-S3 / HUB75

Version matérielle du duel de stacker, sur **3 dalles HUB75 64×64 chaînées**
(192×64), pilotées par un **ESP32-S3 + adaptateur Seengreat**.

## Matériel
- ESP32-S3 (FQBN `esp32:esp32:esp32s3`), pont USB-série **CH343** → apparaît en
  général sur un COM différent du Nano (CH340).
- Lib **ESP32-HUB75-MatrixPanel-I2S-DMA** (installée via l'IDE Arduino 2).
- 3 modules 64×64 chaînés (`PANEL_CHAIN 3`). Adaptateur Seengreat V2 par défaut
  (`SEENGREAT_VERSION`).
- **Manette sans fil ESP-NOW** (recommandé) : la même que `ESP-matrix-controle`
  (`manette_capteurs`). Protocole identique — MAGIC `0x4D45`, VER 2, **canal 1**.
  1 manette, 2 boutons : **NEXT = J1**, **PREV = J2** (`REMOTE_BIT_P1/P2`).
- **Secours filaire** : 2 boutons vers GND — J1 = `GPIO0` (BOOT), J2 = `GPIO42`
  (`PIN_P1` / `PIN_P2`). Les deux sources marchent en même temps.

## Compiler / téléverser
Deux menus, un par configuration ; chacun couvre les **6 cartes** de
l'installation (le jeu, le pad, les 4 satellites) :
```
compiler-JEU-SIMPLE.bat        menu de jeux au bouton SELECT (historique)
compiler-JEU-ENIGME.bat        experience guidee « Protocole H »
compiler-JEU-ENIGME.bat COM6   (impose le port)
```
L'option **[7] TOUT VERIFIER** compile les 3 firmwares sans aucune carte
branchée. Ou l'IDE Arduino 2 : ouvrir `matrice_duel/matrice_duel.ino`, carte
« ESP32S3 Dev Module ».

## Jouer
Écran d'attente → **un bouton** lance. En jeu, chaque bouton **pose** la barre de
son joueur. Fin de partie (portée 20 atteinte ou tour rasée) → « J1/J2 GAGNE »,
un bouton relance.

Le comportement est calqué sur le prototype web `../index.html` (réglages dans
le bloc de constantes en tête du `.ino`).
