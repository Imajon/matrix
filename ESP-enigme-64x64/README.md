# ESP-enigme-4x64 — 4 matrices indépendantes

Ouvrir `proto.html`. Souris = capteur · clic = badge · clic droit / H = indice.

## Principe (v2)
Plus de quiz : **le visuel de la borne est l'énigme**, le capteur sert à agir
dessus. Aucun texte d'énoncé. Chaque borne résolue révèle un **chiffre** (en
grand, puis en sceau dans le coin) ; la 4ᵉ est la **serrure** qui attend les trois
→ les convives doivent aller lire les autres bornes.

| Borne | Capteur | L'énigme |
|---|---|---|
| CARRÉ | badge (**4 badges différents**) | 4 carrés emboîtés désalignés. Chaque badge *différent* en range un ; le même badge deux fois ne compte pas (les carrés tremblent). L'alignement se défait si on tarde (15 s) : il faut se regrouper. |
| PLUIE | ultrason (distance) | La pluie est un chiffre éclaté. À une distance précise, les colonnes se recollent et le chiffre se lit (effet stroboscope / mise au point). |
| BALAYAGE | ultrason (distance) | Deux balayages H/V à rythmes différents tracent une courbe qui se brouille. Seul un rapport exact les accorde en figure fermée et stable. |
| TRON | badge (comptage) | Serrure : saisir les 3 chiffres (nombre de passages par chiffre, 2,6 s de silence = validation). Erreur = le trait se brise, on reprend. |

**Indice** (badge maintenu 2 s) : 3 niveaux — phrase énigmatique en serif italique → jauge
discrète (cible + curseur) → tolérance élargie. Chaque indice pris laisse un
petit point rose en bas à gauche (comptabilisable pour un score).

**Finale** : les 4 verrouillées → balayage or sur les 4 matrices, puis nouvelle partie (nouveaux chiffres, nouvelles cibles).

## Typo
Serif **Georgia** (chiffres elzéviriens) rastérisée en alpha → rendu adouci, plus
éditorial que la 5×7. Pour le firmware : choisir la police définitive, générer
les bitmaps par script (comme `font_enigme.h`).

## Pour le firmware
Capteurs derrière une fonction `sensor()` unique (x,y ∈ [-1,1] ou d ∈ [0,1]) :
MPU6050/ADXL345 sur la rotule, HC-SR04/VL53L1X pour la proximité. Tolérances
(`tol`) à calibrer sur le matériel réel.

## Suivi web (`serveur/`)
`Lancer-serveur.bat` (ou `python serveur/server.py [port]`, stdlib seule) →
`http://IP:8080/` (téléphones des joueurs et écran d'animateur), `/proto` = simulateur relié au serveur.

- **Avancement** : une carte par équipe — 4 pastilles (à faire / en cours / résolue), indices pris, chrono du parcours,
  ★ meilleur temps, noms des joueurs (● = badge vu < 30 s). Classement : parcours finis (plus rapide d'abord), puis nombre de bornes.
- **Joueurs** : chaque badge vu apparaît ; le joueur choisit **son nom** et **son équipe** (noms d'équipe modifiables aussi).
  `/?uid=…` (URL écrite sur le tag NFC) ouvre directement sa ligne.
- **API** (ce qu'enverront les bornes / la passerelle ESP-NOW→USB) : `POST /api/event {type: badge|hint|fail|solved|finale, borne: 0-3, uid}` ;
  `GET /api/state` ; `POST /api/badge {uid,name,group}` ; `POST /api/group {id,name}` ; `POST /api/reset`.
- L'équipe d'un événement = l'équipe du badge (CARRÉ : le 1ᵉʳ badge de l'alignement). Badges non affectés = « Sans équipe ». Persistance : `state.json`.
