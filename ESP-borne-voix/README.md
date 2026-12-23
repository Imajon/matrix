# Borne voix (matrice 64x64 programmée à la voix)

Le pad (ESP32 + micro) envoie boutons et voix au serveur ; le serveur fait tourner `jeu.py`, envoie les images à la matrice (ESP32-S3, HUB75) et, quand on parle, demande à l'IA (Mistral) de réécrire `jeu.py`.

```
pad (WiFi, WebSocket /pad) ──► serveur (Raspberry Pi, port 8080) ──► matrice (USB série, ou WiFi /matrice)
                                  │  jeu.py (sous-processus, 20 img/s)
                                  └► Mistral : voix → texte (voxtral) → nouveau jeu.py (mistral-5-flash)
```

| Dossier | Contenu |
|---|---|
| `serveur/` | `server.py` (tout le serveur), `runner.py` (lance le jeu), `overlay.py` (calque vocal), `encodeur.py`, `jeu.py` (le jeu en cours), `versions/` (historique des jeux) |
| `matrice/matrice.ino` | firmware de la dalle ; `const bool USB = true` = liaison USB, `false` = WiFi |
| `pad/pad.ino` | firmware du pad (joystick GPIO19/21/5/18, boutons A=12 B=13, PARLER=27, micro INMP441 SCK26/WS32/SD33) |
| `versions/` | sauvegardes des sketchs |

## Le serveur sur le Raspberry Pi

- Machine : `fablab@192.168.1.25` (clé SSH enregistrée), dossier `/home/fablab/borne-voix`. **Un seul cœur à 1 GHz** : garder le serveur léger.
- Service systemd `borne-voix` : démarre au boot, redémarre tout seul. Il lance `lancer-serveur.sh` (venv Python, clé Mistral dans `clef.txt`, token dans `token.txt`, puis `server.py`).
- `serie.txt` : port USB de la matrice (`auto` = la carte CH343, ou `/dev/ttyACM0`). Sans ce fichier, la matrice est attendue en WiFi.

```powershell
ssh fablab@192.168.1.25 "sudo systemctl restart borne-voix"     # redémarrer
ssh fablab@192.168.1.25 "systemctl is-active borne-voix"        # tourne ?
ssh fablab@192.168.1.25 "tail -f /home/fablab/borne-voix/serveur.log"   # journal en direct
```

Mettre à jour le serveur : `serveur\mettre-a-jour-pi.bat` (copie server/runner/overlay/encodeur, relance, suit le journal ; ne copie pas `jeu.py`).
Flasher la matrice depuis le Pi : `serveur\televerser-matrice-depuis-pi.bat`.

## Savoir si l'IA répond (lire le journal)

Le journal contient du binaire : toujours `grep -a`. Pour ne voir que la chaîne vocale :

```powershell
ssh fablab@192.168.1.25 "grep -a -E 'PARLER|STT|IA|jeu modifi|code refus|abandon|plante|annul' /home/fablab/borne-voix/serveur.log | tail -30"
```

Une commande normale donne, dans l'ordre :

| Ligne du journal | Sens | Si absente / en erreur |
|---|---|---|
| `PARLER : début` / `fin (x s d'audio)` | le pad envoie bien la voix | bouton PARLER (GPIO27) ou pad déconnecté (`pad connecté`) |
| `audio enregistré … volume moyen` | l'audio est reçu (`ATTENTION : micro quasi muet` = câblage micro) | micro |
| `STT (1.0 s)` puis `« la phrase »` | Mistral a transcrit | `STT ERREUR` = clé / réseau / quota ; `rien compris` = audio vide |
| `IA, tentative 1/2...` | la demande part à l'IA | |
| `IA (xx s) : N lignes de code` | **l'IA a répondu** (compter 20 à 80 s) | `IA ERREUR` = clé, quota ou réseau ; rien pendant > 2 min = Mistral bloqué |
| `jeu modifié -> versions/jeu-NNN.py` | nouveau jeu en place | `code refusé`, `le jeu plante au démarrage` = l'IA a mal écrit, 2e essai ; `abandon : version précédente conservée` = échec |

À savoir : pendant que l'IA travaille, on continue de jouer (pastille violette en haut à droite de la dalle). Une commande donnée pendant qu'une autre est en cours attend son tour. « Annule » revient à la version précédente. `DEBUG=1` dans l'environnement du service ajoute la réponse brute de l'IA.

Nombre d'erreurs Mistral (STT ou IA) depuis le début du journal :

```powershell
ssh fablab@192.168.1.25 "cd /home/fablab/borne-voix && grep -a -c 'IA ERREUR\|STT ERREUR' serveur.log"
```

## Jeux nommés (stockés sur le Pi)

Dossier `jeux/` sur le Pi (`/home/fablab/borne-voix/jeux/<nom>.py`), géré à la voix (maintenir PARLER) :

| Dire | Effet |
|---|---|
| « sauvegarde snake » / « enregistre sous le nom snake » | copie le jeu en cours dans `jeux/snake.py` (même nom = écrase) |
| « charge snake » / « ouvre le jeu snake » / « lance snake » | remplace le jeu en cours par `jeux/snake.py` (nom approché accepté : la transcription n'est pas exacte) |
| « liste des jeux » | affiche les noms sur la matrice |

Si « charge/lance/ouvre … » ne correspond à aucun jeu sauvegardé, la phrase part à l'IA comme une demande normale (« lance une balle rouge »). L'historique automatique `versions/jeu-NNN.py` (une version par modification, « annule » = retour d'un cran) reste en plus. Copier un jeu vers le PC : `scp fablab@192.168.1.25:/home/fablab/borne-voix/jeux/snake.py .` ; en déposer un : même commande dans l'autre sens. `mettre-a-jour-pi.bat` ne touche pas à `jeux/`.

## Mode phrase

Dire « mode phrase » : chaque phrase dite s'affiche ensuite en toutes lettres dans un décor animé inspiré de son sens (l'IA écrit un nouveau `jeu.py` à chaque phrase, avec `fb.phrase(...)` de `runner.py` pour le texte). « mode jeu » revient au mode normal. Le mode est gardé dans `mode.txt` sur le Pi (`jeu` ou `phrase`) ; « annule » et les jeux nommés marchent dans les deux modes. Version d'avant : `versions/avant-mode-phrase/`.

## Texte affiché sur la matrice

La phrase entendue (et le résumé de l'IA) défile sur **une seule ligne**, de droite à gauche, en gris-bleu peu lumineux. Réglages : couleur `terne` (`c565(95, 95, 110)`) et `VITESSE_DEFIL` (px/s, 30) dans `matrice/matrice.ino` ; la même vitesse est dans `serveur/overlay.py` (elle fixe la durée d'affichage : changer l'une = changer l'autre). Il faut reflasher la matrice ET mettre à jour le serveur. Version d'avant : `versions/avant-defilement-ligne/`.

## Consommation de jetons

Chaque requête Mistral ajoute une ligne à `serveur/tokens.csv` (sur le Pi : `/home/fablab/borne-voix/tokens.csv`) et au journal (`JETONS IA : entrée …, sortie …, total …`) : `date, etape (STT ou IA), modele, jetons_entree, jetons_sortie, jetons_total, audio_s` (secondes d'audio pour la transcription). Le total du jour : `awk -F, '$1 ~ /2026-12-08/ && $2=="IA" {s+=$6} END {print s}' tokens.csv`. Le fichier grossit lentement (quelques lignes par commande vocale) ; il survit aux redémarrages et à `mettre-a-jour-pi.bat`.

## Pannes courantes

- **La dalle reste sur l'accueil avec « USB » en bas** : le serveur ne voit pas la matrice. `ssh … "lsusb; ls /dev/ttyACM*"` doit montrer `1a86:…` et `/dev/ttyACM0`. Sinon : câble de données (pas charge seule), bon port du Pi Zero (celui du milieu, pas PWR IN), bon port de la carte (CH343, pas l'USB natif). Le serveur se reconnecte seul. Journal : `matrice USB : en attente (aucune carte CH343 trouvée)` = pas détectée ; `matrice USB ouverte` = OK.
- **Ça rame** : regarder les lignes `PERF` (jeu), `PI` (charge, °C), `STAT` (serveur, `matrices: N`) toutes les 5 s. Le Pi a un seul cœur : c'est lui le suspect, pas le pad ni le WiFi.
- **Le pad ne répond pas** : `pad connecté` / `PAD SILENCIEUX` / `pad déconnecté` dans le journal ; le token du sketch doit être celui de `token.txt`.
- **Clé Mistral** : première ligne de `clef.txt` (ne jamais l'afficher ni la committer).
