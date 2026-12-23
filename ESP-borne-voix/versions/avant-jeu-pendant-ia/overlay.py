# État du calque vocal. Le DESSIN (jeu assombri, cube qui respire, comète, texte sur fond sombre) est fait par la
# matrice elle-même à 50 images/s : le serveur n'envoie que des ordres, donc l'animation reste fluide quelle que soit
# la charge du WiFi. Version précédente (dessin côté serveur) : versions/avant-calque-local/.
#   mode 0 rien | 1 on parle (volume) | 2 l'IA travaille | 3 résultat (OK / ECHEC ... + temps total)
# Message envoyé à la matrice : [2, mode, volume 0-255, durée en dixièmes de s (2 octets, 0xFFFF = aucune), jeu démarré 0/1,
#                                statut, 0, texte]
# « jeu démarré » : la matrice garde l'animation de connexion jusqu'au premier appui sur un bouton du jeu.
import asyncio, time, unicodedata

LARGEUR = 15      # caractères par ligne (4 px chacun)
LIGNES_MAX = 4
POLICE = set("ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789.,!?'-:/ ")


def decouper(texte):
    """Texte -> lignes de 15 caractères max, en majuscules sans accents."""
    t = "".join(c for c in unicodedata.normalize("NFD", texte) if not unicodedata.combining(c)).upper()
    t = "".join(c if c in POLICE else " " for c in t)
    lignes, cur = [], ""
    for mot in t.split():
        while len(mot) > LARGEUR:               # mot trop long : on le coupe
            if cur:
                lignes.append(cur); cur = ""
            lignes.append(mot[:LARGEUR]); mot = mot[LARGEUR:]
        if cur and len(cur) + 1 + len(mot) > LARGEUR:
            lignes.append(cur); cur = mot
        else:
            cur = (cur + " " + mot) if cur else mot
    if cur:
        lignes.append(cur)
    if len(lignes) > LIGNES_MAX:
        lignes = lignes[:LIGNES_MAX]
        lignes[-1] = lignes[-1][:LARGEUR - 3] + "..."
    return lignes


class Calque:
    def __init__(self):
        self.mode, self.vol, self.demarre = 0, 0, False
        self.lignes, self.statut, self.duree_ia, self.t_att = [], "", None, None
        self.change = lambda: None    # appelé à chaque modification (le serveur le branche sur l'envoi aux matrices)
        self._h = None

    def _maj(self, **k):
        if self._h:
            self._h.cancel(); self._h = None
        self.__dict__.update(k)
        self.change()

    # --- événements envoyés par le serveur ---
    def parle(self):
        self._maj(mode=1, lignes=[], vol=0, t_att=None)

    def entend(self, rms):
        self.vol = min(255, int(rms / 3000 * 255))
        self.change()

    def demarrer(self):
        if not self.demarre:
            self._maj(demarre=True)

    def attente(self):
        self._maj(mode=2, lignes=[], t_att=time.monotonic())

    def texte(self, t):
        self.lignes = decouper(t)
        self.change()

    def resultat(self, statut, duree=3.5):
        d = (time.monotonic() - self.t_att) if self.t_att else None      # temps total affiché avec le résultat
        self._maj(mode=3, statut=statut, duree_ia=d, vol=0)
        self._h = asyncio.get_running_loop().call_later(duree, lambda: self._maj(mode=0))

    # --- message pour la matrice ---
    def message(self):
        d = 0xFFFF if self.duree_ia is None else min(0xFFFE, int(self.duree_ia * 10))
        return (bytes((2, self.mode, self.vol, d & 255, d >> 8, int(self.demarre))) + self.statut.encode("ascii", "replace")
                + b"\0" + "\n".join(self.lignes).encode("ascii", "replace"))
