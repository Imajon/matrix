# Manette sans fil — Nunchuk sur un second ESP

Deux cartes, deux rôles :

```
[ESP n°2]  Nunchuk (I2C)  ──ESP-NOW, canal 1──►  [ESP n°1]  SIGNAL + panneaux 128x64
 nunchuk_emetteur.ino          ◄──accusé──          signal_128x64.ino
```

- **Émetteur** : [`nunchuk_emetteur/`](nunchuk_emetteur) — ne fait que lire le
  Nunchuk et diffuser son état. N'importe quel ESP32 / ESP32-S3.
- **Récepteur** : le jeu lui-même. Les commandes locales (P1, P2,
  potentiomètre) **restent actives en parallèle** : même jeu, deux façons d'y
  jouer, et une manette à plat n'interrompt pas la soirée.

## Pourquoi ESP-NOW

|  | ESP-NOW | WiFi UDP | BLE | Liaison série filaire |
|---|---|---|---|---|
| Infrastructure | aucune | box/AP + DHCP | aucune | un câble |
| Latence 1 sens | **2–5 ms** | 20–50 ms | 15–40 ms | < 1 ms |
| Reprise après coupure | trame suivante | plusieurs secondes | renégociation | — |
| RAM sur l'ESP du jeu | ~25 Ko | ~50 Ko | ~90 Ko | 0 |
| Appairage | aucun (diffusion) | adressage IP | pairing | — |

Un saut se juge à la milliseconde : c'est le seul critère qui tranche. ESP-NOW
envoie une trame 802.11 brute, sans association ni pile IP. En WiFi classique
il faudrait une box sur scène (un point de panne de plus) et une reconnexion
prend des secondes ; en BLE, l'intervalle de connexion ajoute 15 à 40 ms,
sensibles à la manette.

## Le point de vigilance : radio + panneaux

Le jeu pilote deux panneaux HUB75 en DMA continu. Allumer la radio sur la même
carte n'est pas gratuit. Ce qui est fait pour la calmer :

- station **non associée** (aucun réseau cherché, aucun scan, aucun beacon) ;
- **canal fixe** (`RADIO_CHANNEL`, 1 par défaut) des deux côtés ;
- **pas d'économie d'énergie** (`WIFI_PS_NONE`) : pas de réveils radio ;
- radio initialisée **après** les panneaux ;
- trafic minuscule : ~20 octets à 100 Hz dans un sens, 4 octets à 2 Hz dans
  l'autre.

Le potentiomètre reste lisible : GPIO 9 est sur **ADC1**, le seul bloc ADC
utilisable quand la radio tourne (ADC2 est réquisitionné par le WiFi).

**Si un scintillement apparaît malgré tout** : `REMOTE_ENABLE false` en tête de
`signal_128x64.ino` rend exactement le comportement précédent. Plan B : garder
`nunchuk_emetteur` tel quel, ajouter un **troisième ESP récepteur** qui écoute
l'ESP-NOW et recrache l'état sur une UART vers l'ESP du jeu (2 fils + masse).
Le jeu ne lit ses commandes que par `mergeInputs()` / `takeJump()` /
`takeFlip()` : le changement de transport tient dans cette seule fonction.

## Le protocole

Trame émetteur → jeu, **20 octets**, diffusée à 100 Hz *et* immédiatement à
chaque changement de bouton (un saut n'attend pas la trame périodique) :

```c
uint16_t magic;      // 0x434E "NC"
uint8_t  ver;        // 1 — le jeu ignore proprement les versions inconnues
uint8_t  pad;        // n° de manette (0) — réservé pour un futur 2 joueurs
uint32_t seq;        // rejette doublons et trames arrivées en retard
uint8_t  jx, jy;     // manche brut 0..255
uint8_t  buttons;    // bit0 = Z enfoncé, bit1 = C enfoncé
uint8_t  cntZ, cntC; // COMPTEURS d'appuis
uint8_t  ax, ay, az; // accéléromètre (réservé)
uint8_t  flags;      // bit0 = Nunchuk présent, bit1 = secousse
```

**Le point important, ce sont les compteurs.** On n'envoie jamais « le bouton
vient d'être pressé » : on envoie *combien de fois* il a été pressé depuis le
démarrage, et le jeu regarde de combien le compteur a avancé. Une trame perdue
ne fait donc jamais disparaître un saut — la suivante rattrape le compte. C'est
ce détail qui sépare une manette agréable d'une manette qui « rate des appuis ».

Retour jeu → émetteur, 4 octets à 2 Hz : un simple accusé, qui sert uniquement
à allumer la LED de diagnostic de l'émetteur.

### Appairage

Aucune adresse MAC à saisir. L'émetteur diffuse ; le jeu **s'accroche au
premier émetteur valide entendu** (bon magic, bonne version) et lui répond en
unicast. La MAC retenue est tracée sur le port série du jeu.

### Failsafe

Sans trame pendant `REMOTE_TIMEOUT_MS` (300 ms), la manette est déclarée
perdue : boutons relâchés, dernière fréquence conservée, bandeau
**« MANETTE PERDUE »** à l'écran — et la partie continue avec les commandes
locales. Au retour de la liaison, les compteurs sont resynchronisés : pas de
salve de sauts en rattrapage.

## Correspondance des commandes

| Nunchuk | Local | Effet |
|---|---|---|
| **Z** | P1 | saut (maintenu = plus haut) |
| **C** | P2 | inverser la gravité |
| **manche gauche/droite** | potentiomètre | fréquence d'accord |

Le manche agit en position **absolue**, comme une molette : l'aiguille du
bandeau suit le pouce, il n'y a rien à apprendre.

## Câblage du Nunchuk

Connecteur vu de face, ergot vers le bas :

```
   SDA  ·  3V3
        ·          (broche du milieu inutilisée)
   GND  ·  SCL
```

Un adaptateur « WiiChuck » évite de couper le câble. **Alimenter en 3V3, jamais
en 5 V.** Si l'adaptateur n'a pas de résistances de tirage, en ajouter deux de
4,7 kΩ (SDA→3V3 et SCL→3V3) : les pull-ups internes de l'ESP sont trop faibles
pour le câble du Nunchuk.

Broches par défaut dans le sketch : **SDA = 8, SCL = 9** (ESP32-S3 nu). Sur un
ESP32 classique, mettre 21 / 22.

## Mise en route

1. Flasher l'émetteur sur son propre port :
   `compiler-nunchuk_emetteur.bat COM8`
   (au démarrage, **ne pas toucher au manche** : le centre est relevé à ce
   moment-là).
2. Flasher le jeu : `compiler-signal_128x64.bat` (COM7).
3. Vérifier `RADIO_CHANNEL` **identique** des deux côtés — c'est la panne
   numéro un en ESP-NOW.
4. Le témoin `NC` s'allume en haut à droite de l'écran d'attente dès que la
   manette parle.

Diagnostic sans ordinateur, sur la LED de l'émetteur (`STATUS_LED_PIN`, à
renseigner selon la carte) : fixe = tout va bien, clignotement rapide = Nunchuk
lu mais jeu muet, lent = pas de Nunchuk.
