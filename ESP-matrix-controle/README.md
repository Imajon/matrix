# ESP-matrix-controle

Piloter une matrice **HUB75** avec 3 effets couleur, depuis une **autre carte
ESP32** munie de **boutons** et de **capteurs résistifs**. Liaison sans fil
**ESP-NOW** (pas de box, pas de WiFi à configurer).

```
   MANETTE (ESP32)                         MATRICE (ESP32-S3 + Seengreat)
 ┌────────────────────┐   ESP-NOW        ┌──────────────────────────────┐
 │ 3 boutons (effets) │ ───────────────► │  HUB75 64×64                 │
 │ 2 capteurs résist. │   ~50 Hz         │  ONDE / BANDES-H / BANDES-V  │
 │  manette_capteurs  │ ◄─────────────── │      matrice_effets          │
 └────────────────────┘   accusé (LED)   └──────────────────────────────┘
```

## Les effets
Rendu **monochrome** par défaut (`MONOCHROME true` dans le récepteur ; le capteur
couleur décale une teinte peu saturée). Carré, Onde et Vertical sont portés de la
simulation *matrix squares* ; les quatre suivants illustrent une musique
électronique. Chaque effet a une **variante** (bouton PIN5) et un **3ᵉ réglage**
par le potentiomètre.

| Effet | Description | Variante (PIN5) | Potentiomètre |
|-------|-------------|-----------------|---------------|
| **CARRÉ** | Trois carrés concentriques, remplis d'un motif (points/lignes/damier/imbriqués) dont la densité respire ; motifs qui se succèdent. Stable, peu de scintillement | Jeu de tailles des carrés | Densité de base |
| **ONDE** | Anneaux concentriques depuis le centre | Sens (dehors/dedans) | Espacement des anneaux |
| **VERTICAL** | Particules à traînée sur des colonnes | Axe (vertical/horizontal) | Nombre de particules |
| **OSCILLO** | Forme d'onde qui vibre | Onde (sinus/carré/dent de scie/riche) | Quantité d'harmonique |
| **SPECTRE** | Égaliseur à barres | Depuis le bas / miroir centre | Hauteur globale |
| **ÉCLAIRS** | Éclair qui descend puis atterrit en 2-3 ramifications + flash | — | 2 ou 3 ramifications |
| **ZONES** | Plasma basé sur un **noise** animé (zones d'intensité qui évoluent) | — | **Contraste** (plat → tranché) |
| **VISAGE** | Silhouette de profil fixe (bitmap `visage.h`) — support des glitchs | — | — |
| **CIEL** | Ciel étoilé + étoiles filantes | — | Nombre d'étoiles |
| **ÉCLIPSE** | Soleil net + fine couronne, lune qui l'occulte | — | **Position de la lune** |
| **VCARRES** | Vertical à **blocs pleins**, colonnes réparties sur toute la largeur | — | **Largeur de ligne** |
| **POINTS** | Points mobiles à **trajectoire rectiligne** entre des points fixes | **Version** : grille H/V · grille diagonale · constellation libre · va-et-vient H | Espacement / densité |
| **FENETRE** | La matrice est une **fenêtre** sur une surface plus grande qui défile derrière elle | **Version** : contours · nappes organiques · diagonales · damier · grille · threshold erratique | Zoom (nappes/tuile) |
| **VIE** | **Jeu de la vie** de Conway (grille torique, cellules en fondu, re-semis auto) | **Version** : soupe · amas central · planeurs | Densité du semis |
| **CUBE** | Cube central plein + carrés qui s'étendent en s'estompant (**halo flouté**) | — | Taille du cube |
| **LIGNE** | Ligne centrale seulement **suggérée** par des points scintillants proches d'elle | Orientation (H / V) | Étalement autour de la ligne |
| *(TUNNEL)* | *hors service* — Starfield qui fonce | Sens + spirale | Nombre d'étoiles |
| *(STROBE)* | *hors service* — Motif qui pulse | Motif | Rapport cyclique |

Capteur A = vitesse, capteur B = couleur / paramètre principal.
**22 effets en service** (`EFF_ACTIVE 22`) ; Carré/Tunnel/Strobe restent codés mais
hors rotation. Pour repasser en couleur, `MONOCHROME false` dans `matrice_effets.ino`.

## Glitch (surcouche)
Un **bouton dédié (GPIO16)** bascule une **surcouche glitch** par-dessus
n'importe quel effet (déchirures, blocs de bruit, pixels parasites) :
- **Glitch ON** → le **potentiomètre règle l'intensité** des glitchs ;
- **Glitch OFF** → le potentiomètre règle le **3ᵉ paramètre de l'effet** (comme d'habitude).

L'effet **VISAGE** est surtout là pour être glitché (image fixe qui se déchire).

## Manette : 4 boutons + 1 potentiomètre (config minimale)
**Tout se déclenche à l'appui.** Pas de sélection directe d'effet : on parcourt
les 10 effets avec Suivant / Précédent.

| Broche | Rôle |
|--------|------|
| **GPIO12** | Effet **suivant** |
| **GPIO14** | Effet **précédent** |
| **GPIO27** | **Variante** de l'effet en cours (mémorisée par effet) |
| **GPIO16** | **Glitch** ON/OFF (surcouche, voir plus bas) |
| **GPIO4 (pot)** | Réglage de l'effet (glitch OFF) / intensité du glitch (glitch ON) |

Pas de capteurs A/B pour l'instant (`SENSOR_COUNT 0`) : **vitesse et couleur**
restent aux valeurs médianes côté récepteur. On pourra recâbler les capteurs
plus tard (repasser `SENSOR_COUNT` à 1 ou 2). La **variante est mémorisée par
effet**.

- **Capteur A → vitesse** de l'animation
- **Capteur B → couleur** (teinte de base) et épaisseur des bandes

Sans manette allumée, le récepteur passe en **mode démo** : les 3 effets
défilent tout seuls.

## Câblage — MANETTE (`manette_capteurs`)
Boutons : chacun entre sa broche et **GND** (pull-up interne, appui = niveau bas).
Broches (config 4 boutons) : `SUIVANT=12`, `PRECEDENT=14`, `VARIANTE=27`,
`GLITCH=16`.

> ⚠️ Sur un **ESP32 classique**, GPIO12 (MTDI) et GPIO5/15 sont des broches de
> *strapping*. GPIO12 doit être BAS au boot : avec un bouton relâché + pull-up
> interne il est HAUT, ce qui peut empêcher le démarrage. **Sans risque sur
> ESP32-S3** (12 n'y est pas strapping). Si la manette est un ESP32 classique,
> déplacer `BTN_CARRE` (12) vers un GPIO non-strapping (ex. 25/26/33). GPIO5,
> lui, est HAUT par défaut : bouton relâché = HAUT, donc pas de souci.

Capteurs résistifs en pont diviseur, lus sur **ADC1** (obligatoire avec la radio) :
```
   3V3 --- CAPTEUR ---+--- broche ADC (A=GPIO1, B=GPIO2)
                      |
                    R_FIXE --- GND
```
`R_FIXE` ≈ résistance médiane du capteur (ex. 10 k pour un FSR). Sur ESP32
classique, prendre des broches ADC1 (32/33/34/35/36/39).

**Potentiomètre** (3ᵉ réglage) : extrémités sur **3V3** et **GND**, curseur sur
`PIN_POT` (pas de R_FIXE). **Doit être sur ADC1** — l'ADC2 est mort quand la
radio est allumée. La manette étant un **ESP32 classique**, `PIN_POT = GPIO34`
(ADC1 ; **surtout pas GPIO4 = ADC2**). Autres ADC1 possibles : 32/33/35/36/39.
Mettre `POT_ENABLE 0` s'il n'est pas câblé ; calibrer `POT_MIN/POT_MAX` avec les
valeurs brutes `P=…` du moniteur.

> La **manette est un ESP32 classique** → elle se compile avec
> `esp32:esp32:esp32` (le `compiler.bat` le fait automatiquement pour
> `manette_capteurs` et `test_controleur`). La **matrice** est un ESP32-S3.

**Calibration** : le moniteur série affiche les valeurs brutes `A=… B=…`.
Relever le brut au repos et à fond, puis reporter dans `SENSOR_A_MIN/MAX` et
`SENSOR_B_MIN/MAX`. Inverser MIN et MAX retourne le sens du capteur.

Pas de capteur câblé ? Mettre `SENSOR_COUNT 0` : le pilotage se fait aux seuls
boutons, vitesse/couleur restant médianes.

## Câblage — MATRICE (`matrice_effets`)
ESP32-S3 + **adaptateur Seengreat RGB Matrix Adapter Board (E)**, brochage repris
de tes autres projets matrice (`SEENGREAT_VERSION 2` par défaut). Panneau **64×64**
simple (`PANEL_CHAIN 1`). Pour un autre format, ajuster `PANEL_RES_X/Y` et
`PANEL_CHAIN` en tête de sketch.

## Cadre LED WS2812 synchronisé avec l'image (optionnel)
Un **cadre de 40 LED** (10 par côté : gauche / haut / droite / bas) câblé **en
série** autour de la matrice. Les LED ne font pas un décor à part : elles
**reflètent les bords de l'image**. À chaque frame, on échantillonne les bandes
de bord du framebuffer (déjà rempli par l'effet) et on prend le pixel le plus
lumineux de chaque bande. Résultat :
- un effet qui **touche un bord** (ONDE, VERTICAL, ZONES, POINTS…) allume les LED
  de ce bord ; un effet **centré** (CARRÉ, ÉCLIPSE) laisse le cadre sombre ;
- le **sens** de l'effet se retrouve dans le cadre (une bande qui descend à
  l'écran descend sur les LED). Synchro **automatique** avec tous les effets,
  sans code par effet ; le cadre « casse » aussi quand le **glitch** est actif.

Piloté par le **RMT** (bibliothèque **FastLED**), indépendant du I2S/DMA qui
alimente le HUB75 → **aucun conflit** avec l'affichage. Protocole ESP-NOW
**inchangé** : rien à modifier côté manette.

**Réglages** (tête de `matrice_effets.ino`) : `LED_STRIP_ENABLE` (`0` = compiler
sans le ruban, sans dépendance FastLED), `LED_STRIP_PIN` (data, défaut **9**),
`LED_PER_SIDE` (10), `LED_STRIP_BRIGHT` (60), `LED_EDGE_DEPTH` (profondeur
d'échantillonnage), `LED_STRIP_GAIN` (réactivité), `LED_STRIP_TYPE`,
`LED_STRIP_ORDER`.

**Mapping du câblage** (`LED_SIDE_ORDER` / `LED_SIDE_REVERSE`) : les 4 côtés dans
l'ordre où le fil DATA les parcourt depuis le DIN, et si chacun est pris à
l'envers. Sens naturel : gauche/droite = haut→bas, haut/bas = gauche→droite.
Défaut = boucle horaire depuis le coin haut-gauche. **Si un bord défile à
l'envers ou qu'un côté est permuté, ajuster ces deux tables** (aucune resoudure).

**Câblage** — la data sur un GPIO **libre** de l'ESP32-S3 (le HUB75 occupe déjà
1/2/4/5/6/7/8/15/16/17/18/21/47/48) :
```
   ESP32-S3 GPIO9 ──[ ~330 Ω ]── DIN (1re LED du cadre)
   ALIM 5V dédiée ─────────────── +5V (ruban)
   GND ESP ──────────────┬─────── GND (ruban)     (masse COMMUNE obligatoire)
                         alim 5V GND
```
> ⚠️ **Alimentation** : ~60 mA/LED en blanc plein → 40 LED = jusqu'à **~2,4 A**
> en théorie, mais bien moins à `LED_STRIP_BRIGHT 60`. Ne pas alimenter le ruban
> depuis le régulateur de l'ESP : **alim 5 V dédiée** (ou la même que le
> panneau), **GND commun**. Résistance ~330 Ω en série sur la data recommandée.
> Nécessite la bibliothèque **FastLED** (Gestionnaire de bibliothèques Arduino).

## Réglages à vérifier avant de téléverser
- **`RADIO_CHANNEL` identique** dans les deux sketches (panne n°1 en ESP-NOW).
- `FLIP_X` / `FLIP_Y` dans le récepteur si l'image est retournée.
- `GLOBAL_BRIGHTNESS` selon l'alimentation du panneau.

## Compilation / téléversement
Carte : `esp32:esp32:esp32s3`. Le plus simple est **`compiler.bat`** (double-clic
ou ligne de commande), qui compile puis propose téléversement + moniteur série.
**Le port COM de l'ESP est détecté automatiquement** (par le VID du pont
USB-série : CP210x, CH340/CH343, FTDI, USB natif ESP32-S3, Prolific) — pas besoin
de le connaître :
```bat
compiler-matrice_effets.bat
compiler-manette_capteurs.bat
```
Si **deux cartes** sont branchées en même temps, le script liste les ports et
demande lequel utiliser ; on peut aussi l'imposer en argument :
```bat
compiler-manette_capteurs.bat COM8
```
En direct via arduino-cli :
```bash
"C:/Program Files/Arduino IDE/resources/app/lib/backend/resources/arduino-cli.exe" compile --fqbn esp32:esp32:esp32s3 ESP-matrix-controle/matrice_effets
```
(idem pour `manette_capteurs`). Ajouter `-u -p COMx` pour téléverser.

## Protocole (PROTO_VER 1, magic 0x4D45)
Trame `CtrlPacket` diffusée par la manette : `effect` (0..2, état latché),
`sensorA`/`sensorB` (0..255), `flags` (bit0 = capteurs valides). L'état complet
étant renvoyé ~50 fois/s, une trame perdue est sans conséquence. Le récepteur
s'appaire au **premier émetteur valide** entendu et lui renvoie un accusé
(`PongPacket`) pour sa LED de lien. Toute modif de structure ⇒ incrémenter
`PROTO_VER` **des deux côtés**.
