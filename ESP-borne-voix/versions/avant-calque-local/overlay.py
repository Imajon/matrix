# Calque dessiné par le serveur par-dessus l'image du jeu (le jeu s'assombrit pendant qu'il est actif) :
#   - quand on parle : le CUBE central (repris de matrice_effets) respire avec la voix, ses halos s'étendent ;
#   - quand l'IA travaille : petit cube violet, comète en orbite, temps écoulé affiché ;
#   - la phrase transcrite reste en filigrane (très discrète) derrière l'animation ;
#   - puis le résultat (OK / ECHEC...) avec le temps total.
import math, time, unicodedata

W = H = 64
LARGEUR = 15      # caractères par ligne (4 px chacun)
LIGNES_MAX = 6
CX, CY = 32, 27   # centre de l'animation


def c565(r, g, b):
    return ((int(r) & 0xF8) << 8) | ((int(g) & 0xFC) << 3) | (int(b) >> 3)


def teinte(rgb, f):
    return c565(rgb[0] * f, rgb[1] * f, rgb[2] * f)


CYAN, VIOLET, VERT, ROUGE, ORANGE = (0, 215, 245), (165, 105, 255), (0, 215, 110), (255, 70, 70), (255, 160, 40)
FILIGRANE = c565(44, 44, 62)       # texte de la commande : à peine visible
TEMPS = c565(120, 105, 170)

# Assombrissement du jeu : par canal, via un grand entier (rapide). Niveaux : 1, 3/4, 1/2, 1/4.
_M1 = int.from_bytes(b"\xEF\x7B" * (W * H), "little")   # 0x7BEF : ÷2 sans débordement entre canaux
_M2 = int.from_bytes(b"\xE7\x39" * (W * H), "little")   # 0x39E7 : ÷4


def assombrir(frame, niveau):
    if niveau <= 0:
        return bytearray(frame)
    x = int.from_bytes(frame, "little")
    if niveau == 1:
        y = ((x >> 1) & _M1) + ((x >> 2) & _M2)     # 3/4
    elif niveau == 2:
        y = (x >> 1) & _M1                          # 1/2
    else:
        y = (x >> 2) & _M2                          # 1/4
    return bytearray(y.to_bytes(W * H * 2, "little"))


# Police 3x5 : 5 lignes de 3 points, séparées par "/".
POLICE = {c: s.replace("/", "") for c, s in {
    "A": "010/101/111/101/101", "B": "110/101/110/101/110", "C": "011/100/100/100/011",
    "D": "110/101/101/101/110", "E": "111/100/110/100/111", "F": "111/100/110/100/100",
    "G": "011/100/101/101/011", "H": "101/101/111/101/101", "I": "111/010/010/010/111",
    "J": "001/001/001/101/010", "K": "101/101/110/101/101", "L": "100/100/100/100/111",
    "M": "101/111/111/101/101", "N": "110/101/101/101/101", "O": "010/101/101/101/010",
    "P": "110/101/110/100/100", "Q": "010/101/101/110/011", "R": "110/101/110/101/101",
    "S": "011/100/010/001/110", "T": "111/010/010/010/010", "U": "101/101/101/101/111",
    "V": "101/101/101/101/010", "W": "101/101/111/111/101", "X": "101/101/010/101/101",
    "Y": "101/101/010/010/010", "Z": "111/001/010/100/111",
    "0": "111/101/101/101/111", "1": "010/110/010/010/111", "2": "110/001/010/100/111",
    "3": "110/001/010/001/110", "4": "101/101/111/001/001", "5": "111/100/110/001/110",
    "6": "011/100/111/101/111", "7": "111/001/010/010/010", "8": "111/101/111/101/111",
    "9": "111/101/111/001/110",
    ".": "000/000/000/000/010", ",": "000/000/000/010/100", "!": "010/010/010/000/010",
    "?": "110/001/010/000/010", "'": "010/010/000/000/000", "-": "000/000/111/000/000",
    ":": "000/010/000/010/000", " ": "000/000/000/000/000",
}.items()}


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
        self.mode = None          # None | "parle" | "attente" | "resultat"
        self.niveau = 0.0         # volume brut de la voix, 0..1
        self.lisse = 0.0          # volume adouci (l'animation ne saccade pas)
        self.phase = 0.0          # avancée des halos du cube
        self.lignes = []
        self.statut, self.fin, self.t_att, self.duree_ia = "", 0.0, None, None
        self.fondu = 0.0          # 0 = jeu normal, 1 = jeu assombri

    # --- événements envoyés par le serveur ---
    def parle(self):
        self.mode, self.lignes, self.niveau, self.t_att = "parle", [], 0.0, None

    def entend(self, rms):
        self.niveau = max(self.niveau, min(1.0, rms / 3000))

    def attente(self):
        self.mode, self.lignes, self.t_att = "attente", [], time.monotonic()

    def texte(self, t):
        self.lignes = decouper(t)

    def resultat(self, statut, duree=3.5):
        now = time.monotonic()
        self.duree_ia = (now - self.t_att) if self.t_att else None      # temps total affiché avec le résultat
        self.mode, self.statut, self.fin = "resultat", statut, now + duree

    # --- dessin ---
    def appliquer(self, frame):
        now = time.monotonic()
        if self.mode == "resultat" and now > self.fin:
            self.mode = None
        cible = 1.0 if self.mode else 0.0
        self.fondu += max(-0.12, min(0.12, cible - self.fondu))      # fondu enchaîné ~0,4 s
        if self.mode is None and self.fondu <= 0:
            return frame
        buf = assombrir(frame, min(3, int(self.fondu * 3.99)))
        m = memoryview(buf).cast("H")

        if self.lignes:                                              # filigrane, derrière l'animation
            y0 = 32 - 3 * len(self.lignes)
            for i, l in enumerate(self.lignes):
                self._texte(m, (W - 4 * len(l) + 1) // 2, y0 + 6 * i, l, FILIGRANE)

        self.lisse += (self.niveau - self.lisse) * 0.4
        self.niveau *= 0.85
        if self.mode == "parle":
            v = math.sqrt(self.lisse)
            self.phase += 0.25 + 0.55 * v
            base = 6 + int(14 * v + 1.2 * math.sin(now * 3))         # le cube respire avec la voix
            self._cube(m, base, CYAN, 1.0)
        elif self.mode == "attente":
            self.phase += 0.2
            self._cube(m, 8 + int(1.5 * math.sin(now * 2.5)), VIOLET, 0.75)
            self._orbite(m, now, VIOLET)
            self._centrer(m, 51, "%.1f S" % (now - self.t_att), TEMPS)
        elif self.mode == "resultat":
            ok = self.statut == "OK"
            coul = VERT if ok else ROUGE if self.statut.startswith("ECHEC") else ORANGE
            self.phase += 0.3
            self._cube(m, 8, coul, 0.8)
            et = self.statut if self.duree_ia is None else "%s %.1f S" % (self.statut, self.duree_ia)
            self._centrer(m, 51, et, teinte(coul, 0.6))
        return bytes(buf)

    def _cube(self, m, base, rgb, force):
        """Cube plein au centre, dont naissent des carrés qui s'étendent en s'estompant."""
        h = base // 2
        for y in range(CY - h, CY + h + 1):
            for x in range(CX - h, CX + h + 1):
                self._px(m, x, y, teinte(rgb, 0.50 * force))
        h2 = h // 2
        for y in range(CY - h2, CY + h2 + 1):                        # cœur un peu plus clair
            for x in range(CX - h2, CX + h2 + 1):
                self._px(m, x, y, teinte(rgb, 0.78 * force))
        periode = 14.0
        for k in range(4):
            r = (self.phase + k * periode / 4) % periode
            f = (1 - r / periode) ** 2
            cote = base + int(r * 3)
            self._contour(m, cote, teinte(rgb, 0.60 * f * force))
            self._contour(m, cote + 1, teinte(rgb, 0.35 * f * force))   # contour épais : aspect flou

    def _orbite(self, m, now, rgb):
        """Comète qui tourne autour du cube : l'IA travaille."""
        for k in range(16):
            a = now * 3.4 - k * 0.2
            x, y = CX + int(round(18 * math.cos(a))), CY + int(round(18 * math.sin(a)))
            f = (1 - k / 16) ** 1.5
            for dx, dy, g in ((0, 0, 1.0), (1, 0, 0.7), (0, 1, 0.7), (1, 1, 0.5)):   # point de 2x2 : visible de loin
                self._px(m, x + dx, y + dy, teinte(rgb, 0.8 * f * g))

    @staticmethod
    def _px(m, x, y, c):
        if 0 <= x < W and 0 <= y < H:
            m[y * W + x] = c

    def _contour(self, m, cote, c):
        h = cote // 2
        for i in range(-h, h + 1):
            self._px(m, CX + i, CY - h, c); self._px(m, CX + i, CY + h, c)
            self._px(m, CX - h, CY + i, c); self._px(m, CX + h, CY + i, c)

    def _centrer(self, m, y, s, c):
        self._texte(m, (W - 4 * len(s) + 1) // 2, y, s, c)

    def _texte(self, m, x, y, s, couleur):
        for k, c in enumerate(s):
            g = POLICE.get(c)
            if g:
                for r in range(5):
                    for col in range(3):
                        if g[r * 3 + col] == "1":
                            self._px(m, x + 4 * k + col, y + r, couleur)
