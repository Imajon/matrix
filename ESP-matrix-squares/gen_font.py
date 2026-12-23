#!/usr/bin/env python3
"""gen_font.py — genere enigme_64x64/font_enigme.h (FONT_S / FONT_L) en Arial Bold
(clone metrique d'Helvetica Bold ; Helvetica n'est pas installee sur ce PC).

Meme format que l'ancienne police brush : glyphes alpha 8 bits, largeur variable,
yoff = decalage du haut du glyphe par rapport au haut des majuscules.
Usage : python gen_font.py [chemin.ttf]     (pip install pillow numpy)
Pour une vraie Helvetica Bold : python gen_font.py C:/chemin/Helvetica-Bold.ttf
Un apercu des textes du jeu est ecrit dans _apercu_font.png.
"""
import os, sys
import numpy as np
from PIL import Image, ImageDraw, ImageFont

HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.join(HERE, "enigme_64x64", "font_enigme.h")
TTF = sys.argv[1] if len(sys.argv) > 1 else r"C:\Windows\Fonts\arialbd.ttf"
CHARS = "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789+-='.:?!"
SS = 8              # sur-echantillonnage avant reduction (anti-aliasing propre)
THRESH = 24         # alpha mini pour garder une rangee / colonne
BOOST = 1.35        # renforce le contraste : en petit, les jambages gras ressortent mieux
# nom : (hauteur des majuscules, ecart entre lettres, largeur de l'espace)
FONTS = {"S": (7, 1, 3), "L": (11, 2, 4)}

# textes du jeu, pour verifier qu'ils tiennent dans 64 px
SAMPLES = {"S": ["LE FEU", "BRULE ?", "UN CHAT", "ABOIE ?", "1X = OUI", "2X = NON", "COMBIEN",
                 "DE FOIS ?", "TROP LENT", "REP: OUI", "TOI: 9", "PN532 KO", "ENIGME"],
           "L": ["1 + 2", "5 - 2", "2 X 3", "4 - 3", "9", "BRAVO", "RATE"]}

def build(cap):
    probe = ImageFont.truetype(TTF, 1000)
    ratio = -probe.getbbox("H", anchor="ls")[1] / 1000.0
    size = round(cap * SS / ratio)
    font = ImageFont.truetype(TTF, size)
    base = SS * (cap + 6)                      # ligne de base dans le canvas sur-echantillonne
    glyphs = {}
    for ch in CHARS:
        im = Image.new("L", (SS * (cap * 2 + 8), SS * (cap + 14)), 0)
        ImageDraw.Draw(im).text((SS * 4, base), ch, font=font, fill=255, anchor="ls")
        a = np.asarray(im.resize((im.width // SS, im.height // SS), Image.BOX), dtype=np.float32)
        a = np.clip(a * BOOST, 0, 255)
        rows = np.where(a.max(axis=1) > THRESH)[0]; cols = np.where(a.max(axis=0) > THRESH)[0]
        r0, r1, c0, c1 = rows.min(), rows.max() + 1, cols.min(), cols.max() + 1
        capTop = base // SS - cap
        glyphs[ch] = (c1 - c0, r1 - r0, r0 - capTop, a[r0:r1, c0:c1].astype(np.uint8))
    return glyphs

def width(g, s, gap, space):
    w = -gap
    for ch in s:
        w += space if ch == " " else g[ch][0] + gap
    return w

def main():
    lines = ["// Genere par gen_font.py (Arial Bold ~ Helvetica Bold). NE PAS EDITER.",
             "#pragma once", "#include <pgmspace.h>",
             "struct FGlyph { uint8_t w, h; int8_t yoff; const uint8_t *a; };",
             "struct FFont { const char *chars; const FGlyph *g; uint8_t cap, gap, space; };"]
    allg = {}
    for name, (cap, gap, space) in FONTS.items():
        g = build(cap); allg[name] = g
        for i, ch in enumerate(CHARS):
            w, h, yo, a = g[ch]
            lines.append(f"const uint8_t F{name}_{i}[] PROGMEM = {{" + ",".join(str(int(x)) for x in a.flatten()) + "};")
        lines.append(f"const FGlyph FG_{name}[] = {{")
        for i, ch in enumerate(CHARS):
            w, h, yo, a = g[ch]
            lines.append(f"  {{{w},{h},{yo},F{name}_{i}}},")
        lines.append("};")
        lines.append(f'const FFont FONT_{name} = {{"{CHARS}", FG_{name}, {cap}, {gap}, {space}}};')
    open(OUT, "w").write("\n".join(lines) + "\n")
    # rapport de largeur + apercu (fond noir, blanc)
    prev = Image.new("L", (64 * 3, 14 * 16 * 3), 0); y = 2
    over = False
    for name, (cap, gap, space) in FONTS.items():
        g = allg[name]
        for s in SAMPLES[name]:
            w = width(g, s, gap, space)
            flag = "  <-- TROP LARGE" if w > 64 else ""
            over |= w > 64
            print(f"{name} {w:3d}px  {s}{flag}")
            x = (64 - w) // 2
            for ch in s:
                if ch == " ": x += space; continue
                gw, gh, yo, a = g[ch]
                sub = Image.fromarray(a)
                prev.paste(sub, (x, y + yo), sub); x += gw + gap
            y += cap + 6
    prev.crop((0, 0, 64, y)).resize((64 * 6, y * 6), Image.NEAREST).save(os.path.join(HERE, "_apercu_font.png"))
    print("ecrit", OUT, os.path.getsize(OUT) // 1024, "Ko", "| ATTENTION textes trop larges" if over else "")

if __name__ == "__main__":
    main()
