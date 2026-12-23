"""Images PNG -> cartes/cartes_img.h (RGB565 64x64 PROGMEM, fond noir).
Usage : python gen_cartes_img.py nom1.png nom2.png ...   (fichiers dans cartes/)
Le fond (blanc ou sombre) autour de la carte est rogne, la carte est centree en 60 px de haut.
"""
import sys, os
from PIL import Image, ImageDraw, ImageEnhance

H = 60          # hauteur de la carte sur la dalle (2 px de marge haut/bas)
DIR = os.path.join(os.path.dirname(os.path.abspath(__file__)), "cartes")

out = ["// Genere par gen_cartes_img.py - ne pas editer.", "#pragma once", "#include <Arduino.h>"]
for name in sys.argv[1:]:
    im = Image.open(os.path.join(DIR, name)).convert("RGB")
    for c in [(0, 0), (im.width - 1, 0), (0, im.height - 1), (im.width - 1, im.height - 1)]:
        ImageDraw.floodfill(im, c, (0, 0, 0), thresh=60)   # fond blanc exterieur -> noir
    im = im.crop(im.convert("L").point(lambda v: 255 if v > 50 else 0).getbbox())
    w = round(im.width * H / im.height)
    im = im.resize((w, H), Image.LANCZOS)
    im = ImageEnhance.Color(ImageEnhance.Contrast(im).enhance(1.3)).enhance(1.3)   # les LED aplatissent les teintes sombres
    frame = Image.new("RGB", (64, 64))
    frame.paste(im, ((64 - w) // 2, (64 - H) // 2))
    frame.resize((512, 512), Image.NEAREST).save(os.path.join(DIR, "_apercu_" + name))
    ident = "IMG_" + os.path.splitext(name)[0].upper()
    px = [((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3) for r, g, b in frame.get_flattened_data()]
    out.append(f"const uint16_t {ident}[4096] PROGMEM = {{")
    out += ["  " + ",".join(f"0x{v:04X}" for v in px[i:i + 16]) + "," for i in range(0, 4096, 16)]
    out.append("};")
open(os.path.join(DIR, "cartes_img.h"), "w").write("\n".join(out) + "\n")
print("cartes_img.h :", ", ".join(sys.argv[1:]))
