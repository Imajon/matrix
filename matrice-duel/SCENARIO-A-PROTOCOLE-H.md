# PROTOCOLE H — script de l'expérience
### Scénario A · « Preuve d'humanité » · Matrice Duel

> La machine doute que vous soyez humains. Vous avez 4 minutes pour le prouver.

---

## 0. Contraintes de production (à respecter en écrivant)

| Support | Taille | Texte affichable |
|---|---|---|
| Mur central | 192 × 64 | **taille 2** : 16 car./ligne, 4 lignes · **taille 1** : 32 car./ligne, 8 lignes |
| Satellite ×4 | 64 × 64 | **taille 2** : 5 car./ligne · **taille 1** : 10 car./ligne, 8 lignes |

- **Tout le texte affiché est en MAJUSCULES SANS ACCENTS** (la police Adafruit GFX est ASCII).
  Dans ce document : `MAJUSCULES` = ce qui s'affiche, minuscules = didascalies.
- Prévoir 2 caractères de marge → viser **30 car./ligne** sur le mur, **9 car./ligne** sur les satellites.
- Les libellés de réponse tiennent en **2 lignes de 9 caractères maximum**.

### Mapping des entrées

```
        [ SAT 0 ]   [ SAT 1 ]   [ SAT 2 ]   [ SAT 3 ]
           bit0        bit1        bit2        bit3
         J1 gauche   J1 droite   J2 gauche   J2 droite
         \___________J1__________/ \__________J2_________/
                        [ SELECT bit4 ] = VALIDER / PRET
```

**Le point de bascule du scénario :** chaque joueur n'atteint que **2 des 4 réponses**.
- Question à **4 choix** → coopération obligée, il faut se parler et désigner l'autre pour appuyer.
- Question **A/B** → chacun vote avec **ses deux boutons** : J1 `bit0 = A`, `bit1 = B` ; J2 `bit2 = A`, `bit3 = B`.
  Les satellites se lisent donc par paires : SAT 0 et SAT 2 portent la réponse **A**, SAT 1 et SAT 3 la réponse **B**.
  *(Corrigé en écrivant le code : la première version du script mettait A sur SAT 0-1 et B sur SAT 2-3, ce qui
  empêchait J1 de répondre B et J2 de répondre A.)*

### La voix de la machine — UNITE DE VERIFICATION H-40

Administrative, polie, de mauvaise foi, jamais méchante. Elle ne plaisante jamais :
c'est nous qui rions. Elle vouvoie, numérote les dossiers, et constate plus qu'elle
n'accuse. Trois registres seulement :

- **le constat** : `SUJET B A HESITE 4 SECONDES.`
- **la mauvaise foi** : `MAUVAIS. LE FEU ETAIT HORS CHAMP.`
- **l'inquiétant discret** : `NOUS AVIONS DEJA LA REPONSE.`

---

## 1. Le score et la jauge — une seule variable

Il n'y a **qu'un compteur**, affiché de deux façons : en **points** (pour le
classement, gros chiffres lisibles de loin) et en **% D'HUMANITE** (jauge
dramatique en haut du mur, pour la mise en scène).

```
HUMANITE % = round( points / 1400 * 100 )      // 1400 = score max théorique
```

| Action | Points |
|---|---|
| Bonne réponse (CAPTCHA ou déclaration) | **+100** |
| Réponse en moins de 5 s | **+50** |
| Les deux joueurs d'accord sur une A/B juste | **+50** (bonus « cohérence ») |
| « Mensonge détecté » | **−50** et flash rouge |
| Test moteur — vainqueur / perdant | **+200 / +80** |
| Énigme finale | **+300** |
| Aucun appui pendant 10 s | **0** + `ABSENCE DE REACTION. NOTEE.` |

La jauge démarre à **50 %** (350 points offerts au départ, « présomption
d'humanité »), pour qu'elle puisse monter **et** descendre.

---

## 2. Déroulé complet d'un run — 4 min 05

### B0 · VEILLE — boucle, jusqu'au premier appui

Le mur alterne trois plans de 12 s, en fondu.

**Plan 1 — le scan**
```
     VERIFICATION D'HUMANITE            (taille 2, ambre)
   SUJETS DETECTES DANS LA SALLE : 42   (taille 1, gris)
          VERIFIES : 3
```
Le nombre de « sujets détectés » monte lentement au fil de la soirée (+1 toutes
les 40 s). C'est faux, et ça marche.

**Plan 2 — la liste**
```
        LISTE DE SURVEILLANCE
   1  TROMBONE & THERMOS      1240  94%
   2  ESCABEAU & FOUGERE      1105  79%
   3  POST-IT & VENTILO        980  70%
   4  BADGE & PARASOL          910  65%
   5  AGRAFEUSE & TABOURET     870  62%
```
→ **Les 4 satellites affichent les 4 premiers, un nom par panneau, en taille 2.**
C'est ce plan qui accroche les gens assis : ils lisent le classement avant même
de comprendre le dispositif.

**Plan 3 — l'appel**
```
        DEUX SUJETS REQUIS
      POSEZ LES DEUX POUCES
```

Bandeau défilant permanent : `RECORD DE LA SOIREE : 1240 - TROMBONE & THERMOS  ·  `

**LED pad** : respiration blanche lente, les trois ensemble.

---

### B1 · ENRÔLEMENT — 20 s

Déclenché par le premier appui sur n'importe quel bouton.

```
        DOSSIER N. 0047
      IDENTIFICATION REQUISE
   CHACUN CHOISIT SON NOM DE CODE
```

Les satellites proposent **4 noms de code absurdes** — et ici la contrainte
matérielle devient la règle : **J1 choisit parmi SAT 0-1, J2 parmi SAT 2-3.**

```
 [SAT0] TROMBONE   [SAT1] THERMOS    [SAT2] ESCABEAU   [SAT3] FOUGERE
```

Banque de noms (≤ 9 caractères, tirage sans répétition dans la soirée) :
`TROMBONE · THERMOS · ESCABEAU · FOUGERE · POST-IT · VENTILO · BADGE · PARASOL ·
AGRAFEUSE · TABOURET · RALLONGE · PERCEUSE · SECHOIR · CAFETIERE · MOQUETTE ·
STORE · PLINTHE · CINTRE · SEAU · GOUTTIERE`

Puis, 3 s :
```
      SUJET A : TROMBONE
      SUJET B : FOUGERE
   PRESENTATION DU PROTOCOLE...
```

**LED pad** : les LED J1 et J2 prennent la couleur de leur joueur, SELECT reste blanc.

---

### B2 · TEST 1 — VERIFICATION VISUELLE (CAPTCHA) — 25 s

Carton, 3 s :
```
        TEST 1 SUR 5
     VERIFICATION VISUELLE
```
Puis la question. Le chrono, c'est les LED du pad qui pulsent de plus en plus vite.

**Exemple (CAPTCHA n°1) :**
```
   SELECTIONNEZ LA CASE QUI
   CONTIENT UN FEU TRICOLORE
```
```
 [SAT0] FEU A 4    [SAT1] LAMPA-    [SAT2] UN SEUL   [SAT3] CASE
        FEUX              DAIRE            PIXEL            VIDE
```
Réponse « juste » : **SAT 3 — CASE VIDE.**
```
   MAUVAIS. LE FEU ETAIT HORS
   CHAMP. NOUS L'AVIONS VU.
```
S'ils trouvent : `CORRECT. C'EST INQUIETANT.`

> **Règle d'écriture des CAPTCHA : la bonne réponse est toujours celle qui n'a
> pas de sens.** Les joueurs perdent la première, comprennent la logique à la
> deuxième — et à partir de là, les spectateurs assis crient la réponse.

**LED pad** : flash vert ou rouge 0,5 s, puis retour couleur joueur.

---

### B3 · TEST 2 — TEST MOTEUR (jeu n°1) — 60 s

Carton d'annonce, 4 s. **La machine choisit — les joueurs ne choisissent jamais.**
```
        TEST 2 SUR 5
  TEST DE VIGILANCE PERIPHERIQUE
     DUREE : 60 SECONDES
```
Puis le schéma du pad existant (`drawPadHelp`), 3 s, puis le jeu.

| Jeu existant | Nom sous protocole |
|---|---|
| INVADERS | `TEST DE VIGILANCE PERIPHERIQUE` |
| TRON | `TEST DE TRAJECTOIRE` |
| DUEL (stacker) | `TEST DE CONSTRUCTION SOUS STRESS` |
| PONG | `TEST DE RENVOI` |
| CIRCUIT | `TEST D'ENDURANCE` |
| OISEAU | `TEST DE RYTHME CARDIAQUE` |
| PLATEFORME | `TEST DE MOTRICITE` |

Pendant le jeu, **les satellites reprennent leur comportement actuel** (une vague
monochrome à chaque appui du bouton correspondant) — sauf qu'ici ce n'est plus un
effet : c'est la machine qui enregistre. Le mur affiche discrètement en haut à
droite `ENREGISTREMENT` avec un point rouge clignotant.

**En coulisse, le firmware compte les appuis de chaque joueur pendant tout le
test.** C'est le matériau de l'énigme finale (B6), et ça ne coûte qu'un compteur.

Fin du test :
```
      TEST MOTEUR : TERMINE
   TROMBONE : 61 IMPULSIONS
   FOUGERE  : 48 IMPULSIONS
          +200 / +80
```

---

### B4 · TEST 3 — DECLARATION SUR L'HONNEUR (duel A/B) — 20 s

```
        TEST 3 SUR 5
   DECLARATION SUR L'HONNEUR
   CHACUN REPOND DE SON COTE
```

```
   COMBIEN DE FOIS AVEZ-VOUS
   ACCEPTE DES CONDITIONS
   SANS LES LIRE ?
```
```
 J1 :  [SAT0] ZERO   [SAT1] 400 FOIS      J2 :  [SAT2] ZERO   [SAT3] 400 FOIS
       bit0          bit1                       bit2          bit3
```

Trois issues, toutes jouables :
- **A** → `MENSONGE DETECTE. -50.` LED rouge lente, 2 s.
- **B** → `HONNETETE CONFIRMEE. +100.`
- **Désaccord** → `LES SUJETS DIVERGENT. UN DES DEUX MENT. NOUS SAURONS LEQUEL.`
  (+100 à celui qui a répondu B — et la machine y refera allusion au verdict.)

C'est le bloc qui fait le plus rire, parce que les deux joueurs se regardent.
**Ne jamais le retirer d'un run.**

---

### B5 · TEST 4 — TEST MOTEUR (jeu n°2) — 60 s

Même structure que B3, autre jeu tiré dans la rotation. Une phrase d'ambiance en
plus sur le carton :
```
   LE PREMIER TEST N'ETAIT PAS
   CONCLUANT. NOUS RECOMMENCONS.
```

---

### B6 · TEST 5 — TEST DE MEMOIRE (l'énigme) — 30 s

**Le cœur du dispositif.** La réponse était dans le jeu que tout le monde vient
de regarder — donc **les spectateurs assis connaissent la réponse et la crient**.
C'est le bloc qui transforme le public en participants.

```
        TEST 5 SUR 5
       TEST DE MEMOIRE
   NOUS AVONS TOUT ENREGISTRE.
```

**Énigme par défaut (marche sur n'importe quel jeu) :**
```
   COMBIEN DE FOIS TROMBONE
   A-T-IL APPUYE PENDANT LE
   DERNIER TEST ?
```
```
 [SAT0] 38      [SAT1] 61      [SAT2] 74      [SAT3] 96
```
(valeur réelle + 3 leurres tirés à ±20 %, jamais dans l'ordre croissant)

**Variantes par jeu** (si on instrumente un peu plus) :

| Jeu | Question |
|---|---|
| INVADERS | `COMBIEN DE VAGUES AVEZ-VOUS ESSUYEES ?` |
| TRON | `QUI A TOUCHE LE MUR EN PREMIER ?` (TROMBONE / FOUGERE / PERSONNE / LES DEUX) |
| DUEL | `COMBIEN D'ETAGES A LA TOUR GAGNANTE ?` |
| CIRCUIT | `COMBIEN DE TOURS COMPLETS ?` |
| OISEAU | `COMBIEN DE BATTEMENTS D'AILES ?` |
| PLATEFORME | `COMBIEN DE SAUTS DANS LE VIDE ?` |

Réponse juste :
```
   EXACT. VOUS ETIEZ ATTENTIFS.
   C'EST RARE. +300
```
Réponse fausse :
```
   NOUS AVIONS DEJA LA REPONSE.
   NOUS VOULIONS VOIR SI VOUS
   L'AVIEZ AUSSI.
```

---

### B7 · VERDICT — 25 s

Montée de la jauge en 3 s, coup de tampon administratif, puis le certificat. La
dernière image du jeu reste figée en fond, les feux d'artifice existants
(`drawVictory`) se déclenchent au-dessus.

```
      CERTIFICAT N. 0047
     TROMBONE & FOUGERE
        HUMANITE : 87%
     ----------------------
      HUMANITE CONFIRMEE.
         1120 POINTS
        3e DE LA LISTE
```

**Les cinq verdicts :**

| Jauge | Verdict affiché |
|---|---|
| 0-24 % | `SUJET NON HUMAIN.` / `MERCI DE VOTRE VISITE.` |
| 25-49 % | `HUMANITE INSUFFISANTE.` / `REPASSEZ QUAND VOUS SEREZ PRETS.` |
| 50-74 % | `STATUT AMBIGU.` / `DOSSIER CONSERVE 40 ANS.` |
| 75-89 % | `HUMANITE CONFIRMEE.` / `VOUS POUVEZ DISPOSER.` |
| 90-100 % | `HUMANITE EXCESSIVE.` / `SURVEILLANCE RENFORCEE.` |

> **Le ressort du classement :** le meilleur score n'est pas récompensé, il est
> **mis sous surveillance**. Le tableau s'appelle `LISTE DE SURVEILLANCE`, et on
> se bat pour y figurer. C'est le gag qui fait lever les gens de leur fauteuil.

Si B4 s'est soldé par un désaccord, une ligne s'ajoute :
```
   NOTE AU DOSSIER : L'UN DES
   DEUX SUJETS A MENTI.
```

Puis 30 s de classement avec **le binôme surligné et clignotant** — le temps qu'ils
retournent s'asseoir et se voient dans la liste. Retour en B0.

---

## 3. Banque de questions

### 3.1 CAPTCHA — 4 choix, coopération obligée

| # | Question (mur) | SAT 0 | SAT 1 | SAT 2 | SAT 3 | Juste | Réplique |
|---|---|---|---|---|---|---|---|
| 1 | `SELECTIONNEZ LA CASE QUI CONTIENT UN FEU TRICOLORE` | FEU A 4 FEUX | LAMPA- DAIRE | UN SEUL PIXEL | CASE VIDE | 3 | `LE FEU ETAIT HORS CHAMP.` |
| 2 | `COCHEZ LA CASE SI VOUS N'ETES PAS UN ROBOT` | JE NE SUIS PAS | JE SUIS | PEUT- ETRE | JE REFUSE | 3 | `SEUL UN HUMAIN REFUSE.` |
| 3 | `UN HUMAIN DORT. QUE FAIT LA MACHINE ?` | ELLE DORT | ELLE COMPTE | ELLE REGARDE | ELLE ATTEND | 2 | `NOUS REGARDONS. TOUJOURS.` |
| 4 | `IDENTIFIEZ LE CAPTEUR LE PLUS EFFICACE` | CAMERA | MICRO | SATEL- LITE | LE VOISIN | 3 | `LE VOISIN. SANS BATTERIE.` |
| 5 | `VOTRE MOT DE PASSE DOIT CONTENIR` | UNE MAJUS- CULE | UN HIERO- GLYPHE | UN CHAGRIN D'AMOUR | LES TROIS | 3 | `ET IL EXPIRE DEMAIN.` |
| 6 | `QUE FAIT UN HUMAIN DEVANT UNE VITRE PROPRE ?` | IL PASSE | IL RALENTIT | IL LA HEURTE | IL S'EXCUSE | 3 | `A LA VITRE. NOUS AVONS VU.` |
| 7 | `QUEL EST LE MOT DE PASSE LE PLUS UTILISE ?` | 123456 | AZERTY | MOTDE- PASSE | LE VOTRE | 0 | `LE VOTRE ARRIVE 4e.` |
| 8 | `COMBIEN D'APPAREILS VOUS ECOUTENT ICI ?` | AUCUN | DEUX | SEPT | TROP POUR COMPTER | 3 | `NOUS NON PLUS.` |
| 9 | `SELECTIONNEZ TOUTES LES CASES CONTENANT UN VELO` | UN VELO | UN VELO | UN VELO | UN VELO | aucune | `IL FALLAIT TOUT COCHER. VOUS N'AVEZ QUE DEUX POUCES.` |
| 10 | `QUE SIGNIFIE CE PICTOGRAMME ?` *(pictogramme absurde affiché au centre)* | SORTIE | DANGER | WIFI | NUL NE SAIT | 3 | `PERSONNE NE SAIT. DEPUIS 1986.` |

### 3.2 DÉCLARATION SUR L'HONNEUR — A/B, chacun de son côté

| # | Question | A (SAT 0-1) | B (SAT 2-3) | Attendu | Réplique |
|---|---|---|---|---|---|
| 1 | `COMBIEN DE FOIS AVEZ-VOUS ACCEPTE DES CONDITIONS SANS LES LIRE ?` | ZERO | PLUS DE 400 | B | A = `MENSONGE DETECTE.` |
| 2 | `AVEZ-VOUS DEJA PARLE A UN OBJET ?` | JAMAIS | SOUVENT | B | A = `MENSONGE DETECTE.` |
| 3 | `UN GRILLE-PAIN CONNECTE PEUT-IL ETRE PIRATE ?` | OUI | NON | A | `EN 2016. 600 000 D'UN COUP.` |
| 4 | `VOTRE TELEPHONE VOUS ECOUTE-T-IL ?` | OUI | NON | les deux | `REPONSE CLASSIFIEE. VOUS AVEZ TOUS LES DEUX RAISON.` |
| 5 | `RELISEZ-VOUS VOS MAILS AVANT DE LES ENVOYER ?` | OUI | NON | B | A = `MENSONGE DETECTE.` |
| 6 | `EN 1986, UN DISQUE DUR DE 10 Mo PESAIT` | 200 GRAMMES | 5 KILOS | B | `ET COUTAIT UN SALAIRE.` |
| 7 | `LE PREMIER MOT DE PASSE INFORMATIQUE DATE DE` | 1961 | 1994 | A | `IL A ETE VOLE LA MEME ANNEE.` |
| 8 | `QUI DES DEUX CLIGNE LE PLUS DES YEUX ?` | MOI | L'AUTRE | — | la machine « mesure » 3 s puis tranche au hasard : `MESURE EFFECTUEE. C'EST FOUGERE.` |
| 9 | `ACCEPTEZ-VOUS QUE CE DOSSIER SOIT CONSERVE 40 ANS ?` | OUI | NON | — | B = `REFUS ENREGISTRE. DOSSIER CONSERVE 40 ANS.` |

> **Les questions 8 et 9 n'ont pas de bonne réponse.** Elles rapportent 100 points
> quoi qu'il arrive. Elles ne sont pas là pour le score — ce sont celles dont on
> reparle au bar.

### 3.3 Rotation

Un run tire **1 CAPTCHA + 1 déclaration + 1 énigme + 2 jeux**, sans répétition tant
que la banque n'est pas épuisée. Avec 10 + 9 questions et 7 jeux, **un spectateur
assis 30 minutes ne voit jamais deux fois la même combinaison.**

---

## 4. Ce qui se passe sur chaque support, à chaque instant

| Bloc | Mur 192×64 | 4 satellites | 3 LED du pad |
|---|---|---|---|
| B0 veille | 3 plans en boucle + bandeau record | top 4 de la liste (1 nom/panneau) | respiration blanche lente |
| B1 enrôlement | n° de dossier | 4 noms de code (J1 : 0-1, J2 : 2-3) | passent aux couleurs joueurs |
| B2 CAPTCHA | question + jauge | les 4 réponses | pulsation accélérante = chrono |
| B3/B5 test moteur | le jeu + `ENREGISTREMENT` | vague monochrome à l'appui *(déjà codé)* | couleur joueur, renfort à l'appui |
| B4 déclaration | question | A / B / A / B | rouge lent si mensonge |
| B6 énigme | question | 4 valeurs | chrono |
| B7 verdict | certificat + feux d'artifice | `8` `7` `%` + n° de dossier | pulsation du binôme |

---

## 5. État du code

| # | Tâche | Où | État |
|---|---|---|---|
| 1 | Paquet ESP-NOW **type=3** `QuizPacket` `{slot, mode, hue, urg, rev, l1[11], l2[11]}` | les 3 sketches | **fait** |
| 2 | Rendu **texte** sur les satellites (carte-réponse, cadre, révélation vert/rouge) | `matrice_controle` | **fait** |
| 3 | Séquenceur **PROTOCOLE H** : machine à états B0→B8, remplace le menu | `protocole_h.h` | **fait** |
| 4 | Banque de questions + tirage sans répétition | `protocole_h.h` | **fait** |
| 5 | **Compteur d'appuis par joueur** pendant les tests moteurs | `protocole_h.h` | **fait** |
| 6 | Score + jauge + **top 5 persistant** (`Preferences`/NVS) | `protocole_h.h` | **fait** |
| 7 | Écran classement en veille + bandeau record | `protocole_h.h` | **fait** |
| 8 | Cartons d'annonce des tests | `protocole_h.h` | **fait** |
| 9 | LED du pad pilotées par le protocole (chrono, juste/faux, verdict) | `T_manette` | **fait** |
| 10 | Pictogramme absurde du CAPTCHA n°10 (dessin à faire) | `protocole_h.h` | à faire |
| 11 | Variantes d'énigme par jeu (vagues, tours, sauts…) | `protocole_h.h` | à faire |

**Le mode dégradé est intégré d'office :** les 4 réponses sont **toujours**
affichées en 4 chips sur le mur (192/4 = 48 px, 7 car./ligne), en plus des
satellites. Le dispositif est donc jouable même si les 4 panneaux ne sont pas
flashés, ou s'ils tombent. Redondance volontaire : c'est aussi ce qui le rend
lisible depuis les fauteuils.

**Interrupteur général :** `#define PROTOCOLE_H 1` en tête de `matrice_duel.ino`.
À `0`, on retrouve exactement le comportement historique (menu de jeux au bouton
SELECT), sans rien recompiler d'autre.

### Flasher l'installation

`compiler-protocole-h.bat` — un menu pour les 6 cartes, dans l'ordre. Il vérifie
au passage que `PROTOCOLE_H` vaut bien 1, et l'option **[7] TOUT VERIFIER**
compile les 3 firmwares sans qu'aucune carte soit branchée.

> **Les 4 satellites ne sont pas interchangeables.** Chacun est flashé avec son
> `MATRIX_INDEX` (0 → J1-A, 1 → J1-B, 2 → J2-A, 3 → J2-B), qui le relie à son
> bouton et à sa réponse. Les brancher **une par une**.

### Avant l'ouverture des portes

Pour effacer les scores de test : depuis l'écran de veille, **maintenir SELECT
5 secondes** — une jauge rouge se remplit, puis `LISTE DE SURVEILLANCE VIDEE`.
Pas de reflash nécessaire. Le classement est stocké en NVS et survit aux
coupures de courant.

---

## 6. Deux questions restées ouvertes

1. ~~**SELECT ne sert plus à rien**~~ → **tranché en codant** : SELECT est devenu
   **« JE REFUSE DE REPONDRE »** pendant une question (−50 points, la machine
   répond `REFUS ENREGISTRE. IL SERA MENTIONNE AU DOSSIER.`), et sert à
   **accélérer** les écrans d'attente (carton d'annonce, révélation, verdict).
2. **Le run dure 4 min.** Si la file s'allonge, on coupe B5 (un seul test moteur)
   → 3 min, sans rien casser à la dramaturgie.
