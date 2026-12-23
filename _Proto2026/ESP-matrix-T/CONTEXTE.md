# Installation en T — contexte du projet

## Jeu "Maillon" (état courant)
Totem lumineux : tout le T ONDULE en ambre (parois du pied + de la barre) en
mode VEILLE. Toucher la manette lance le jeu ; après 12 s sans commande ou après
la victoire, retour en veille. Parcours en deux temps sur TOUT le T :
1. **Pied (vertical)** — grimpe en wall-jump entre les deux parois ondulantes,
   au rythme d'une charge (l'onde porte le joueur et déplace la cible).
2. **Barre (horizontale)** — au sommet on débouche à gauche et on TRAVERSE en
   wall-jump haut/bas (même mécanique à 90°) jusqu'à l'arrivée à droite ; FREIN/
   POUSSÉE choisissent le sens. Prises à ramasser, arrivée = victoire.
Score (prises + bonus rapidité) lu dans l'AMPLITUDE de la vibration, pas en
barres. Avatar = rond + queue de maillons verlet ; +1 maillon par prise.
Le rendu est dans `common/T_game.h` (recopié dans chaque afficheur).

## But
Un jeu vidéo affiché sur **5 matrices HUB75 64×64** disposées en **forme de T** :
- **barre du haut** : 2 panneaux côte à côte (128×64) ;
- **pied vertical** : 3 panneaux empilés (affichage 64×192).

Thème fédérateur envisagé : la **gestion de l'énergie** (grimper une tour / une
ligne haute tension, gérer une jauge d'énergie, monter coûte cher, descendre
récupère). Le pied sert la verticalité (monter/descendre), la barre sert de
hub/objectif. **Rien de ce gameplay n'est encore codé** : à ce stade il n'y a
qu'un banc de test d'affichage et de synchro (voir plus bas).

## Architecture matérielle : 3 ESP
Un seul ESP32-S3 ne pilote qu'**une** chaîne HUB75 et la RAM DMA explose au-delà
de ~3 panneaux (conflit avec le WiFi/ESP-NOW). On répartit donc :

| ESP | Sketch | Carte (FQBN) | Rôle |
|-----|--------|--------------|------|
| Manette | `T_manette` | `esp32:esp32:esp32` (ESP32 classique) | 4 boutons → ESP-NOW |
| Barre | `T_horizontal` | `esp32:esp32:esp32s3` | **MAÎTRE** : logique + rediffusion |
| Pied | `T_vertical` | `esp32:esp32:esp32s3` | **ESCLAVE** : rend sa région |

Adaptateur HUB75 = **Seengreat V2** (même brochage que le projet
`ESP-matrix-controle/matrice_effets`).

## Communication (ESP-NOW, canal 1, en broadcast, sans appairage)
```
Manette  --InputPacket(type1)-->  MAÎTRE  --StatePacket(type2)-->  ESCLAVE
         (boutons)                (fait tourner l'état,          (suit l'état,
                                   déplace le joueur)             rend le pied)
```
- La manette diffuse l'état des 4 boutons à 50 Hz.
- Le maître écoute la manette, déplace le joueur, incrémente `seq` (compteur de
  frame), puis **rediffuse l'état complet** à chaque frame.
- L'esclave ne reçoit QUE l'état du maître (jamais la manette directement) → tout
  le monde partage le même `seq` et la même position ⇒ synchro garantie.
- On n'envoie **jamais de pixels** par ESP-NOW (trop gros), seulement l'état
  (quelques octets). Chaque afficheur redessine sa région localement.

### Protocole (bloc à garder IDENTIQUE dans les 3 sketches)
- `GAME_MAGIC 0x5447` ("TG"), `GAME_VER 1`, `RADIO_CHANNEL 1`.
- `InputPacket`  (type 1) : boutons — bit0 HAUT, bit1 BAS, bit2 GAUCHE, bit3 DROITE, bit4 action.
- `StatePacket`  (type 2) : `seq`, `playerX`, `playerY`, `hue`, `flags`.

## Repère logique du T (bloc à garder IDENTIQUE dans les 2 afficheurs)
Canvas logique 128×256. Une seule fonction `inT(x,y)` définit la forme :
- **barre** : `y ∈ [0,64)`, `x ∈ [0,128)` ;
- **pied**  : `y ∈ [64,256)`, `x ∈ [32,96)` (64 px centrés sous la barre).

**Principe clé** : les deux afficheurs exécutent le **même `drawScene()`** en
coordonnées logiques. Seule la fonction `put()` (mapping logique→physique) diffère :
- barre → mapping direct (128×64) ;
- pied → rotation 90° (la chaîne physique est 192×64, l'image voulue est 64×192).
Résultat : l'image est forcément cohérente d'un ESP à l'autre.

## Banc de test actuel (ce que `drawScene()` affiche)
1. **Contour bleu sombre du T** → vérifie l'étendue et le mapping de chaque ESP.
2. **Ligne de balayage qui descend, couleur qui tourne** → preuve de SYNCHRO :
   doit franchir la jonction barre/pied sans coupure ni décalage de couleur.
3. **Carré jaune 5×5 = le joueur**, piloté par la manette, doit traverser la
   jonction de façon continue.
4. **Pastilles rouge/vert/bleu** au coin de chaque panneau (coord. physiques) →
   repérer l'ordre et l'orientation des panneaux.
5. **Bordure rouge** = lien perdu (manette pour le maître, maître pour l'esclave).

## Réglages à ajuster après le 1er allumage (un flag chacun)
- Pied à l'envers / en miroir → `STEM_FLIP_DOWN` / `STEM_FLIP_ACROSS` (en tête de `T_vertical.ino`).
  **Valeur validée sur le matériel : `STEM_FLIP_DOWN 0`, `STEM_FLIP_ACROSS 1`.**
- Barre en miroir → `BAR_FLIP_X` / `BAR_FLIP_Y` (en tête de `T_horizontal.ino`).
- Boutons manette : broches 18=haut, 5=bas, 17=gauche, 16=droite (en tête de `T_manette.ino`).

## Compiler / téléverser
Lance **`compiler.bat`** : il demande quel sketch (→ la carte en découle) et
détecte le port (ou le demande). Non interactif : `compiler.bat T_horizontal COM8`.

**Ports actuels (ESP branchés en permanence) :** Horizontal = **COM14**,
Vertical = **COM6**, Manette = **COM10**. (Peuvent changer selon le branchement.)

## Fichiers
```
ESP-matrix-T/
  CONTEXTE.md            ← ce fichier
  compiler.bat           ← compilation/téléversement interactif
  T_manette/T_manette.ino
  T_horizontal/T_horizontal.ino   (MAÎTRE, barre 2 panneaux)
  T_vertical/T_vertical.ino       (ESCLAVE, pied 3 panneaux)
```

## État
- 04/09/2026 : squelette 3 ESP créé, les 3 sketches compilent (PASS). Test
  d'affichage/synchro **validé sur le matériel** : contour, balayage synchrone,
  et joueur alignés sur tout le T (barre + pied), après `STEM_FLIP_ACROSS 1`.
  Prochaine étape : le gameplay « énergie » (montée/descente + jauge).
