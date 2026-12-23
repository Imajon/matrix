#!/usr/bin/env python3
"""gen_fire.py — extrait des effets « FIRE nn » de _images/flame.gif (planche de 20 effets,
27 images) et les convertit en frames RGB565 64x64 pour enigme_64x64/fire_gifs.h.

Usage : python gen_fire.py            (pip install pillow numpy)
Chaque effet = une fenetre de la planche (hors etiquette) ; on recadre en CARRE sur
l'emprise maximale de l'effet sur toute l'animation, puis on met a 64x64 (pleine page).
"""
import os, sys
import numpy as np
from PIL import Image

HERE = os.path.dirname(os.path.abspath(__file__))
GIF = os.path.join(HERE, "..", "_images", "flame.gif")
OUT = os.path.join(HERE, "enigme_64x64", "fire_gifs.h")
SIZE = 64
THRESH = 40            # luminosite mini pour compter un pixel dans l'emprise
MARGIN = 4

# nom -> fenetre (x0, y0, x1, y1) dans la planche 658x1028, etiquette exclue
EFFECTS = {
    "fire9":  (438, 340, 658, 458),
    "fire14": (219, 625, 438, 750),
    "fire7":  (0,   340, 219, 458),
}

def main():
    im = Image.open(GIF)
    frames = []
    for i in range(im.n_frames):
        im.seek(i); frames.append(im.convert("RGB").copy())
    dur = im.info.get("duration", 40)
    n = len(frames)
    lines = ["// Genere par gen_fire.py depuis _images/flame.gif - NE PAS EDITER A LA MAIN",
             "#pragma once", "#include <pgmspace.h>", "",
             f"#define FIRE_FRAMES {n}", f"#define FIRE_FRAME_MS {dur}", ""]
    for name, (x0, y0, x1, y1) in EFFECTS.items():
        wins = []
        for f in frames:
            c = Image.new("RGB", f.size)
            c.paste(f.crop((x0, y0, x1, y1)), (x0, y0))      # tout le reste noir
            wins.append(c)
        # emprise maximale sur toute l'animation
        acc = np.zeros((f.size[1], f.size[0]), bool)
        for c in wins:
            acc |= np.asarray(c).max(axis=2) > THRESH
        ys, xs = np.where(acc)
        bx0, bx1, by0, by1 = xs.min(), xs.max() + 1, ys.min(), ys.max() + 1
        side = max(bx1 - bx0, by1 - by0) + 2 * MARGIN
        cx, cy = (bx0 + bx1) / 2, (by0 + by1) / 2
        box = (int(cx - side / 2), int(cy - side / 2), int(cx + side / 2), int(cy + side / 2))
        print(f"{name}: emprise {bx1-bx0}x{by1-by0}, carre {side}px")
        lines.append(f"const uint16_t {name}[FIRE_FRAMES][{SIZE*SIZE}] PROGMEM = {{")
        prev = []
        for k, c in enumerate(wins):
            img = c.crop(box).resize((SIZE, SIZE), Image.LANCZOS)
            a = np.asarray(img, dtype=np.uint16)
            v = ((a[..., 0] & 0xF8) << 8) | ((a[..., 1] & 0xFC) << 3) | (a[..., 2] >> 3)
            lines.append("  {" + ",".join(str(int(x)) for x in v.flatten()) + "},")
            prev.append(img)
        lines.append("};\n")
        sheet = Image.new("RGB", (9 * SIZE, 3 * SIZE))
        for k, img in enumerate(prev):
            sheet.paste(img, ((k % 9) * SIZE, (k // 9) * SIZE))
        sheet.resize((9 * SIZE * 2, 3 * SIZE * 2), Image.NEAREST).save(os.path.join(HERE, f"_apercu_{name}.png"))
    open(OUT, "w").write("\n".join(lines))
    print("ecrit", OUT, os.path.getsize(OUT) // 1024, "Ko source")

if __name__ == "__main__":
    main()
