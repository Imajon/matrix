# Compression des images, dans un module à part pour tourner dans un autre processus (un autre cœur du Pi) sans bloquer le serveur.
from itertools import groupby


def encoder(f):
    """Image -> message pour la matrice. Octet 1 : suites [nombre, couleur 16 bits] (légère, tient dans une seule
    fenêtre TCP de l'ESP32) ; octet 0 : image brute si la compression ne gagne rien."""
    out = bytearray(b"\x01")
    for c, run in groupby(memoryview(f).cast("H")):
        n = len(tuple(run))                      # (plus rapide que sum(1 for _ in run) : pas de boucle Python par pixel)
        while n > 255:
            out += bytes((255, c & 255, c >> 8))
            n -= 255
        out += bytes((n, c & 255, c >> 8))
    return bytes(out) if len(out) < len(f) else b"\x00" + f
