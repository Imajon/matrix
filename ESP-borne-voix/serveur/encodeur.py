# Compression des images, dans un module à part pour tourner dans un autre processus (un autre cœur du Pi) sans bloquer le serveur.
# Le travail est fait en C (20 ms -> moins de 1 ms sur le Pi Zero) : encodeur.so est compilé tout seul au premier import, puis réutilisé.
# Sans gcc (PC Windows) ou si ça échoue : version Python, même résultat. Vérification : python encodeur.py
import ctypes, hashlib, os, subprocess, tempfile
from itertools import groupby
from pathlib import Path

SOURCE_C = r"""
/* n = octets de l'image (pixels de 2 octets) ; out = 1 + 3 octets par pixel au pire. Renvoie la taille ecrite. */
int encoder(const unsigned char *f, int n, unsigned char *out) {
    int i = 0, o = 0;
    out[o++] = 1;
    while (i + 1 < n) {
        unsigned char a = f[i], b = f[i + 1];
        int k = 1;
        i += 2;
        while (k < 255 && i + 1 < n && f[i] == a && f[i + 1] == b) { k++; i += 2; }
        out[o++] = k; out[o++] = a; out[o++] = b;
    }
    return o;
}
"""


def encoder_py(f):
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


def charger_c():
    """La fonction C, compilée si besoin (le nom du .so dépend du source : une modification le recompile) ; None si impossible."""
    if os.name != "posix":
        return None
    so = Path(__file__).resolve().parent / ("encodeur-%s.so" % hashlib.md5(SOURCE_C.encode()).hexdigest()[:8])
    try:
        if not so.exists():
            with tempfile.TemporaryDirectory(dir=so.parent) as d:
                tmp = Path(d) / "e.so"
                subprocess.run(["gcc", "-O2", "-shared", "-fPIC", "-x", "c", "-", "-o", str(tmp)],
                               input=SOURCE_C.encode(), check=True, capture_output=True, timeout=60)
                tmp.replace(so)
        fct = ctypes.CDLL(str(so)).encoder
        fct.argtypes, fct.restype = (ctypes.c_char_p, ctypes.c_int, ctypes.c_char_p), ctypes.c_int
        return fct
    except Exception as e:
        print("encodeur : pas de version C (%r), version Python" % e, flush=True)
        return None


_c = charger_c()


def encoder(f):
    """Même résultat que encoder_py, en C si possible."""
    if _c is None:
        return encoder_py(f)
    f = bytes(f)
    out = ctypes.create_string_buffer(1 + len(f) // 2 * 3)
    n = _c(f, len(f), out)
    return ctypes.string_at(out, n) if n < len(f) else b"\x00" + f


if __name__ == "__main__":
    import random, time
    N, essais = 64 * 64, [b"\0" * 8192, bytes(random.randrange(256) for _ in range(8192))]
    for long_max in (2, 3, 4, 20, 254, 255, 256, 600, 5000):      # suites autour des limites (255) et du seuil image brute
        for _ in range(5):
            b = b""
            while len(b) < 8192:
                b += bytes((random.randrange(256), random.choice((0, 7)))) * random.randint(1, long_max)
            essais.append(b[:8192])
    for k in (254, 255, 256, 510, 511):
        essais.append(b"\1\2" * k + b"\3\4" * (N - k))
    for f in essais:
        assert encoder(f) == encoder_py(f)
    for nom, fct in (("Python", encoder_py), ("C" if _c else "Python (pas de C)", encoder)):
        t = time.process_time()
        for f in essais[7:12] * 4:
            fct(f)
        print("%s : %.2f ms par image" % (nom, (time.process_time() - t) * 50))
    print("OK, %d images identiques" % len(essais))
