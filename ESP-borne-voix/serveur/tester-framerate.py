# Framerate maximal du Pi vers la matrice USB, sans la limite de 20 images/s du jeu. ~50 s, service borne-voix ARRETE
# (tester-framerate.bat s'en occupe). Juge = la matrice, qui compte les images reçues et l'écrit toutes les 10 s :
# on change d'étape à chacune de ses lignes « stats ».
import re, sys, time
from pathlib import Path
from encodeur import encoder

ICI = Path(__file__).parent


def moteur():
    """La classe FB de runner.py, sans démarrer sa boucle de jeu."""
    src = (ICI / "runner.py").read_text(encoding="utf-8").split("\nbtn = 0\n")[0]
    src = src.replace("out = sys.stdout.buffer", "").replace("sys.stdout = sys.stderr", "")
    r = {}
    exec(src, r)
    return r["FB"]


def trame(m):                                      # même encadrement que server.py
    return b"\xa5\x5a" + len(m).to_bytes(2, "little") + m + bytes((sum(m) & 255,))


def etapes(FB):
    """(nom, fonction dessin -> tampon ou None, images déjà encodées ou None)"""
    fb, n = FB(), [0]

    def barre(fond):
        n[0] += 1
        fb.clear(fond)
        fb.rect(n[0] % 64, 0, 4, 64, (255, 80, 0))
        return fb.buf

    def bandes(k):                                 # 512 suites de couleur = 1,5 Ko, comme un vrai décor
        for y in range(64):
            for x in range(8):
                fb.rect(x * 8, y, 8, 1, ((x + k) % 8 * 32, y * 4, 120))
        return encoder(bytes(fb.buf))

    def bruit(k):                                  # incompressible : image brute de 8 Ko
        for y in range(64):
            for x in range(64):
                fb.pixel(x, y, ((x + k) % 8 * 32, (y % 16) * 16, (x ^ y) % 8 * 32))
        return encoder(bytes(fb.buf))

    jeu = {"GAUCHE": 1, "DROITE": 2, "HAUT": 4, "BAS": 8, "A": 16, "B": 32, "__name__": "jeu"}
    exec(compile((ICI / "jeu.py").read_text(encoding="utf-8"), "jeu.py", "exec"), jeu)
    jeu["setup"]()

    def vrai():
        jeu["update"](0, 0.05)
        jeu["draw"](fb)
        return fb.buf

    return [("Liaison seule, images de 1,5 Ko", None, [trame(bandes(k)) for k in range(4)]),
            ("Liaison seule, images de 8 Ko", None, [trame(bruit(k)) for k in range(4)]),
            ("Jeu tres simple (une barre)", lambda: barre((0, 0, 40)), None),
            ("Le jeu.py actuel", vrai, None)]


def mesurer(s, liste):
    """Renvoie [(nom, images/s reçues par la matrice, images/s envoyées, ms dessin, ms encodage, ms envoi, messages corrompus)]."""
    res, tampon, i, corrompus = [], b"", -1, 0     # i = -1 : on attend la première ligne « stats »
    t0 = debut = time.time()
    n, td, te, ts = 0, 0.0, 0.0, 0.0
    s.write(trame(bytes((2, 0, 0, 255, 255, 1, 0))))   # calque vide, « jeu démarré » : la matrice quitte son accueil
    while True:
        nom, dessin, pretes = liste[max(i, 0)]
        a = time.perf_counter()
        if pretes:
            b = c = a
            m = pretes[n % len(pretes)]
        else:
            img = bytes(dessin())
            b = time.perf_counter()
            m = trame(encoder(img))
            c = time.perf_counter()
        s.write(m)
        d = time.perf_counter()
        n += 1; td += b - a; te += c - b; ts += d - c
        if s.in_waiting:
            tampon += s.read(s.in_waiting)
            *lignes, tampon = tampon.split(b"\n")
            for l in lignes:
                l = l.decode(errors="replace")
                corrompus += "corrompu" in l or "invalide" in l
                vu = re.search(r"\(([\d.]+)/s\).*affichage ([\d.]+)/s", l)
                if not vu:
                    continue
                if i >= 0:
                    res.append((nom, float(vu[1]), n / (time.time() - t0), td / n * 1000, te / n * 1000, ts / n * 1000, corrompus))
                    print("  %-34s %5.1f images/s" % (nom, res[-1][1]), flush=True)
                i += 1
                if i == len(liste):
                    return res
                t0, n, td, te, ts, corrompus = time.time(), 0, 0.0, 0.0, 0.0, 0
        if time.time() - debut > 15 * (len(liste) + 1):
            raise SystemExit("La matrice ne répond pas : branchée en USB ? firmware USB ?")


def main():
    import serial
    from serial.tools import list_ports
    port = (ICI / "serie.txt").read_text().strip() if (ICI / "serie.txt").exists() else "auto"
    if port == "auto":
        port = next((p.device for p in list_ports.comports() if p.vid == 0x1A86), None) or sys.exit("Aucune matrice USB trouvée")
    print("Préparation...", flush=True)
    liste = etapes(moteur())
    s = serial.Serial()
    s.port, s.baudrate, s.timeout, s.write_timeout = port, 2000000, 0.5, 5
    s.dtr = s.rts = False                          # ne pas redémarrer la carte
    s.exclusive = True                             # refuse si un autre test tient déjà le port
    s.open()
    print("Test sur %s, environ 50 s : regarde la matrice." % port, flush=True)
    res = mesurer(s, liste)
    s.close()
    print("\n%-34s %8s %8s | %7s %8s %7s | %s" % ("(images/s ; ms par image)", "reçues", "envoyées", "dessin", "encodage", "envoi", "corrompus"))
    for r in res:
        print("%-34s %8.1f %8.1f | %7.1f %8.1f %7.1f | %d" % r)
    print("\nRappel : la matrice affiche au plus 50 images/s, et le jeu est réglé pour 20.")


if __name__ == "__main__":
    main()
