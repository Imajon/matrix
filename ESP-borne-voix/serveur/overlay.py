# État du calque vocal. Le DESSIN (jeu assombri, cube qui respire, comète, texte sur fond sombre) est fait par la
# matrice elle-même à 50 images/s : le serveur n'envoie que des ordres, donc l'animation reste fluide quelle que soit
# la charge du WiFi. Version précédente (dessin côté serveur) : versions/avant-calque-local/.
#   mode 0 rien | 1 on parle (volume) | 2 transcription de la voix | 3 retour de l'IA (OK / ECHEC + temps total + ce qu'elle a fait)
#   | 4 la phrase entendue, qui défile en entier
# Pendant que l'IA travaille (travaux > 0) le jeu reste jouable : la matrice affiche seulement une pastille en haut à droite.
# Message envoyé à la matrice : [2, mode, volume 0-255, durée en dixièmes de s (2 octets, 0xFFFF = aucune),
#                                drapeaux (bit 0 = jeu démarré, bit 1 = l'IA travaille), statut, 0, texte]
# « jeu démarré » : la matrice garde l'animation de connexion jusqu'au premier appui sur un bouton du jeu.
import asyncio, time, unicodedata

LARGEUR = 15      # caractères par ligne (4 px chacun)
LIGNES_MAX = 30   # tampon de 512 octets côté matrice
VITESSE_DEFIL = 30  # px/s : le texte défile sur une seule ligne, de droite à gauche (même valeur dans matrice.ino)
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
        self.mode, self.vol, self.demarre, self.travaux = 0, 0, False, 0
        self.file = []                # retours de l'IA en attente d'affichage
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

    def travail(self, n):
        """+1 quand une phrase part au traitement, -1 quand elle est finie : pastille tant que > 0."""
        self.travaux = max(0, self.travaux + n)
        self.change()

    @staticmethod
    def _duree(lignes):
        """Temps d'affichage : la ligne unique traverse l'écran (de 64 px à droite jusqu'à sortie à gauche), plus une marge."""
        return (64 + 4 * len(" ".join(lignes))) / VITESSE_DEFIL + 0.5

    def _fin(self, duree):
        self._h = asyncio.get_running_loop().call_later(duree, lambda: self._maj(mode=0))

    def texte(self, t):
        """La phrase entendue : elle défile en entier, puis le jeu reprend (l'IA, elle, travaille déjà)."""
        l = decouper(t)
        self._maj(mode=4, statut="TU AS DIT", duree_ia=None, lignes=l, vol=0)
        self._fin(self._duree(l))

    def resultat(self, statut, duree=3.5, total=None, resume=""):
        """Retour de l'IA (statut + temps total + résumé). Attend qu'on ait fini de parler et que la phrase entendue ait fini de défiler."""
        self.file.append((statut, duree, total, decouper(resume) if resume else []))
        self._vider()

    def _vider(self):
        if self.mode in (1, 4):                   # on parle ou la phrase entendue défile encore : on attend (mode 2 = ce retour est la suite)
            asyncio.get_running_loop().call_later(0.5, self._vider)
            return
        if not self.file:
            return
        statut, duree, total, l = self.file.pop(0)
        self._maj(mode=3, statut=statut, duree_ia=total, lignes=l, vol=0)
        self._fin(max(duree, self._duree(l)) if l else duree)

    # --- message pour la matrice ---
    def message(self):
        d = 0xFFFF if self.duree_ia is None else min(0xFFFE, int(self.duree_ia * 10))
        return (bytes((2, self.mode, self.vol, d & 255, d >> 8, int(self.demarre) | 2 * int(self.travaux > 0))) + self.statut.encode("ascii", "replace")
                + b"\0" + "\n".join(self.lignes).encode("ascii", "replace"))
