from PIL import Image

SRC = r"C:/Users/info/Dropbox/Dossier_AntiFaktory/2026/ClaudeRepo/ESP-matrix-controle/LOGO_40_ANS_EPS-noir.jpg"
PW = 64           # largeur du panneau
MAXH = 46         # hauteur max reservee au bloc logo (le reste : texte annee)
THRESH = 128      # < THRESH (sombre) -> pixel allume
# Bloc "40 ANS + eps" dans la source 128x128 (bandeau annee lignes ~85-97 exclu :
# il est redessine en police nette sous le logo cote firmware).
BLOCK = (0, 26, 128, 80)

src = Image.open(SRC).convert("L").crop(BLOCK)
# Recadrage au plus juste sur les pixels sombres (retire les marges blanches),
# pour garder les PROPORTIONS a la mise a l'echelle.
mask = src.point(lambda v: 255 if v < THRESH else 0)
bbox = mask.getbbox()
if bbox:
    src = src.crop(bbox)
w0, h0 = src.size

# Mise a l'echelle UNIFORME (meme facteur X et Y) pour tenir dans PW x MAXH.
scale = min(PW / w0, MAXH / h0)
nw, nh = max(1, round(w0 * scale)), max(1, round(h0 * scale))
small = src.resize((nw, nh), Image.LANCZOS)
sp = small.load()

# Canevas PW de large, logo centre horizontalement ; hauteur du bitmap = nh.
W, H = PW, nh
ox = (W - nw) // 2
bits = [0] * (W * H)
for y in range(nh):
    for x in range(nw):
        if sp[x, y] < THRESH:
            bits[y * W + (x + ox)] = 1

# Preview PNG (blanc = allume) sur panneau 64x64 : logo en haut (oy=1) + annee simulee.
prev = Image.new("L", (64, 64), 0); pp = prev.load()
for y in range(H):
    for x in range(W):
        if bits[y * W + x]:
            pp[x, 1 + y] = 255
prev.resize((256, 256), Image.NEAREST).save("logo_preview.png")

# Emballage 1 bit/pixel, 8 octets/ligne, MSB = gauche (comme visage.h).
bpr = (W + 7) // 8
out = []
for y in range(H):
    for bx in range(bpr):
        b = 0
        for k in range(8):
            x = bx * 8 + k
            if x < W and bits[y * W + x]:
                b |= (0x80 >> k)
        out.append(b)

lines = [
    "// Logo 40 ANS eps (bloc haut de LOGO_40_ANS_EPS-noir.jpg, sans le bandeau annee),",
    "// %dx%d, mise a l'echelle UNIFORME (proportions gardees), 1 bit/pixel (MSB = gauche)." % (W, H),
    "// Genere par conv_logo.py. Bit a 1 = allume. Le \"1986-2026\" est redessine en",
    "// police nette sous le logo (renderLogo).",
    "#pragma once",
    "#include <Arduino.h>",
    "",
    "#define LOGO_W %d" % W,
    "#define LOGO_H %d" % H,
    "",
    "const uint8_t LOGO_BITS[] PROGMEM = {",
]
for i in range(0, len(out), 8):
    lines.append("  " + ", ".join("0x%02X" % v for v in out[i:i+8]) + ",")
lines.append("};")
with open("logo.h", "w") as f:
    f.write("\n".join(lines) + "\n")
print("bbox", bbox, "-> logo", nw, "x", nh, "(scale %.3f)" % scale, "->", len(out), "octets")
