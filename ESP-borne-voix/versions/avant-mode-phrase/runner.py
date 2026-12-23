# Fait tourner un jeu.py : lit les boutons sur stdin (un entier par ligne),
# écrit des images 64x64 RGB565 sur stdout, 20 par seconde. Lancé par server.py.
import cProfile, importlib.util, os, pstats, struct, sys, threading, time

W = H = 64
out = sys.stdout.buffer
sys.stdout = sys.stderr            # les print() du jeu vont dans runner.err, pas dans le flux d'images


class FB:
    W, H = W, H
    _cache = {}                        # couleur (r,g,b) -> 2 octets RGB565 : évite de recalculer pour chaque rect/pixel

    def __init__(self):
        self.buf = bytearray(W * H * 2)

    @classmethod
    def _p(cls, c):
        v = cls._cache.get(c)
        if v is None:
            r, g, b = c
            v = struct.pack("<H", ((int(r) & 0xF8) << 8) | ((int(g) & 0xFC) << 3) | (int(b) >> 3))
            if len(cls._cache) < 4096:
                cls._cache[c] = v
        return v

    def pixel(self, x, y, c):
        x, y = int(x), int(y)
        if 0 <= x < W and 0 <= y < H:
            try:
                v = self._cache[c]
            except (KeyError, TypeError):             # couleur inconnue, ou liste au lieu d'un tuple
                v = self._p(tuple(c))
            i = (y * W + x) * 2
            self.buf[i:i + 2] = v

    def rect(self, x, y, w, h, c):                    # appelée des centaines de fois par image : pas de max/min/appels inutiles
        try:
            v = self._cache[c]
        except (KeyError, TypeError):
            v = self._p(tuple(c))
        x0, x1, y0, y1 = int(x), int(x + w), int(y), int(y + h)
        if x0 < 0: x0 = 0
        if x1 > W: x1 = W
        if y0 < 0: y0 = 0
        if y1 > H: y1 = H
        if x1 <= x0:
            return
        ligne, buf = v * (x1 - x0), self.buf
        for j in range(y0, y1):
            i = j * W
            buf[(i + x0) * 2:(i + x1) * 2] = ligne

    def clear(self, c=(0, 0, 0)):
        self.buf[:] = self._p(tuple(c)) * (W * H)


btn = 0
appuis = 0                         # boutons appuyés depuis le dernier tour, même si relâchés entre-temps : un appui bref (< 50 ms) n'est plus perdu


def lire():
    global btn, appuis
    for ligne in sys.stdin:
        try:
            btn = int(ligne)
            appuis |= btn
        except ValueError:
            pass
    os._exit(0)                    # le serveur est parti : on s'arrête


threading.Thread(target=lire, daemon=True).start()
spec = importlib.util.spec_from_file_location("jeu", sys.argv[1])
jeu = importlib.util.module_from_spec(spec)
jeu.GAUCHE, jeu.DROITE, jeu.HAUT, jeu.BAS, jeu.A, jeu.B = 1, 2, 4, 8, 16, 32   # bits envoyés par le pad
spec.loader.exec_module(jeu)
jeu.setup()
fb, t = FB(), time.time()
tperf, nperf, calc_max, calc_tot, tour_max, cpu_tot = time.time(), 0, 0.0, 0.0, 0.0, 0.0
prof, prof_n, prof_fait = None, 0, False       # profileur : se déclenche une fois, sur 5 images, la première fois qu'une image dépasse 80 ms
while True:
    debut, cpu0 = time.time(), time.process_time()
    if prof:
        prof.enable()
    tour_max = max(tour_max, debut - t)           # écart réel entre deux tours (devrait être 50 ms)
    vu, appuis = btn | appuis, 0                  # état actuel + appuis brefs survenus depuis le dernier tour
    jeu.update(vu, debut - t)
    t = debut
    jeu.draw(fb)
    if prof:
        prof.disable()
        prof_n += 1
        if prof_n >= 5:                           # ligne PROF lue par le moniteur du serveur : où le temps passe, par image
            try:
                tops = sorted(pstats.Stats(prof).stats.items(), key=lambda kv: -kv[1][2])[:6]
                morceaux = ["%s:%d %.1f ms (%d appels)" % (f[2], f[1], v[2] / 5 * 1000, v[1] // 5) for f, v in tops]
                print("PROF par image : " + " | ".join(morceaux), file=sys.stderr, flush=True)
            except Exception as e:
                print("PROF impossible :", repr(e), file=sys.stderr, flush=True)
            prof, prof_fait = None, True
    calc = time.time() - debut                    # temps de update+draw
    if calc > 0.08 and not prof_fait and not prof:
        prof, prof_n = cProfile.Profile(), 0
    calc_max, calc_tot, nperf = max(calc_max, calc), calc_tot + calc, nperf + 1
    cpu_tot += time.process_time() - cpu0         # temps CPU réellement consommé : si "moy" (mur) >> "cpu", le Pi manque de CPU pour ce processus
    out.write(fb.buf)
    out.flush()                                   # bloque si le serveur ne vide pas le tuyau : visible dans "tour max"
    if time.time() - tperf >= 5:                  # lu par le moniteur du serveur (ligne PERF)
        print("PERF jeu: %d tours, update+draw moy %.1f ms (cpu %.1f ms = %.0f %% d'un cœur) max %.1f ms, écart max entre tours %.0f ms, boutons=%d"
              % (nperf, calc_tot / max(nperf, 1) * 1000, cpu_tot / max(nperf, 1) * 1000, cpu_tot / (time.time() - tperf) * 100, calc_max * 1000, tour_max * 1000, btn), file=sys.stderr, flush=True)
        tperf, nperf, calc_max, calc_tot, tour_max, cpu_tot = time.time(), 0, 0.0, 0.0, 0.0, 0.0
    time.sleep(max(0, 0.05 - (time.time() - debut)))
