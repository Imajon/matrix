#!/usr/bin/env python3
"""
convert_video.py — Convertit une video en frames RGB565 pour matrice HUB75 64x64.

Sortie : video_player_64x64/video_frames.h  (tableau PROGMEM inclus par le sketch)

Prerequis :
  - ffmpeg installe et dans le PATH  (https://ffmpeg.org/download.html)
  - pip install pillow

Usage :
  python convert_video.py ma_video.mp4
  python convert_video.py ma_video.mp4 --fps 12 --seconds 3 --size 64

Conseils :
  - Garde fps bas (10-15) et duree courte : chaque frame = 8 Ko de flash.
    3 s @ 12 fps = 36 frames = ~294 Ko (OK sur ESP32-S3).
  - --size doit correspondre au panneau (64 par defaut).
"""
import argparse, os, subprocess, sys, tempfile, shutil
from PIL import Image, ImageEnhance

def find_ffmpeg():
    """ffmpeg du PATH, sinon binaire embarque par imageio-ffmpeg."""
    exe = shutil.which("ffmpeg")
    if exe:
        return exe
    try:
        import imageio_ffmpeg
        return imageio_ffmpeg.get_ffmpeg_exe()
    except Exception:
        return None

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("video", help="fichier video source (mp4, mov, gif, ...)")
    ap.add_argument("--fps", type=int, default=24, help="images par seconde (defaut 24)")
    ap.add_argument("--seconds", type=float, default=3.0, help="duree a extraire (defaut 3)")
    ap.add_argument("--size", type=int, default=64, help="cote du panneau en pixels (defaut 64)")
    ap.add_argument("--fit", choices=["cover", "contain"], default="cover",
                    help="cover=remplit en rognant, contain=image entiere avec bandes noires")
    ap.add_argument("--dither", action="store_true",
                    help="tramage Floyd-Steinberg : lisse les degrades en RGB565")
    ap.add_argument("--sharpen", type=float, default=0.0,
                    help="accentuation apres reduction (0=aucun, 1.5 conseille pour source nette)")
    ap.add_argument("--name", default=None,
                    help="nom du fichier bibliotheque (defaut = nom de la video)")
    args = ap.parse_args()

    ffmpeg = find_ffmpeg()
    if ffmpeg is None:
        sys.exit("ERREUR : ffmpeg introuvable (ni dans le PATH, ni via imageio-ffmpeg).\n"
                 "         Installe-le : pip install imageio-ffmpeg")
    if not os.path.isfile(args.video):
        sys.exit(f"ERREUR : fichier introuvable : {args.video}")

    tmp = tempfile.mkdtemp(prefix="matvid_")
    try:
        # Extraction des frames avec ffmpeg
        pattern = os.path.join(tmp, "f_%04d.png")
        cmd = [
            ffmpeg, "-y", "-i", args.video,
            "-t", str(args.seconds),
            "-vf", f"fps={args.fps}",
            pattern,
        ]
        print("Extraction :", " ".join(cmd))
        subprocess.run(cmd, check=True)

        files = sorted(f for f in os.listdir(tmp) if f.endswith(".png"))
        if not files:
            sys.exit("ERREUR : aucune frame extraite.")

        S = args.size
        frames = []
        for fn in files:
            img = Image.open(os.path.join(tmp, fn)).convert("RGB")
            img = fit_square(img, S, args.fit)
            if args.sharpen > 0:
                img = ImageEnhance.Sharpness(img).enhance(1.0 + args.sharpen)
            frames.append(img)

        root = os.path.dirname(os.path.abspath(__file__))
        name = args.name or os.path.splitext(os.path.basename(args.video))[0]
        # 1) copie permanente dans la bibliotheque (reutilisable sans reconvertir)
        libdir = os.path.join(root, "bibliotheque")
        os.makedirs(libdir, exist_ok=True)
        libheader = os.path.join(libdir, name + ".h")
        write_header(libheader, frames, S, args.fps, args.dither)
        # 2) copie active que le sketch compile
        active = os.path.join(root, "video_player_64x64", "video_frames.h")
        shutil.copyfile(libheader, active)
        total = len(frames) * S * S * 2
        print(f"\nOK : {len(frames)} frames")
        print(f"  bibliotheque : {libheader}")
        print(f"  active       : {active}")
        print(f"Taille flash utilisee par la video : {total/1024:.1f} Ko")
        if total > 3_000_000:
            print("ATTENTION : > 3 Mo, reduis --seconds ou --fps.")
    finally:
        shutil.rmtree(tmp, ignore_errors=True)

def fit_square(img, S, mode):
    w, h = img.size
    if mode == "cover":
        scale = max(S / w, S / h)
        img = img.resize((round(w * scale), round(h * scale)), Image.LANCZOS)
        x = (img.width - S) // 2
        y = (img.height - S) // 2
        return img.crop((x, y, x + S, y + S))
    else:  # contain
        scale = min(S / w, S / h)
        img = img.resize((round(w * scale), round(h * scale)), Image.LANCZOS)
        canvas = Image.new("RGB", (S, S), (0, 0, 0))
        canvas.paste(img, ((S - img.width) // 2, (S - img.height) // 2))
        return canvas

def rgb565(r, g, b):
    return ((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3)

def clamp(v, lo, hi):
    return lo if v < lo else hi if v > hi else v

def frame_codes(img, S, dither):
    """Retourne la liste des codes RGB565 d'une frame."""
    px = list(img.getdata())
    if not dither:
        return [rgb565(r, g, b) for (r, g, b) in px]
    # Floyd-Steinberg : diffusion d'erreur sur les 5/6/5 bits reels du panneau.
    buf = [[float(r), float(g), float(b)] for (r, g, b) in px]
    out = [0] * (S * S)
    for y in range(S):
        for x in range(S):
            i = y * S + x
            r, g, b = buf[i]
            r5 = clamp(round(r / 255 * 31), 0, 31)
            g6 = clamp(round(g / 255 * 63), 0, 63)
            b5 = clamp(round(b / 255 * 31), 0, 31)
            out[i] = (r5 << 11) | (g6 << 5) | b5
            er = r - r5 * 255 / 31
            eg = g - g6 * 255 / 63
            eb = b - b5 * 255 / 31
            for dx, dy, fct in ((1, 0, 7/16), (-1, 1, 3/16), (0, 1, 5/16), (1, 1, 1/16)):
                nx, ny = x + dx, y + dy
                if 0 <= nx < S and 0 <= ny < S:
                    n = ny * S + nx
                    buf[n][0] += er * fct
                    buf[n][1] += eg * fct
                    buf[n][2] += eb * fct
    return out

def write_header(path, frames, S, fps, dither=False):
    with open(path, "w") as f:
        f.write("// Genere par convert_video.py — NE PAS EDITER A LA MAIN\n")
        f.write("#pragma once\n")
        f.write("#include <pgmspace.h>\n\n")
        f.write(f"#define VID_W {S}\n")
        f.write(f"#define VID_H {S}\n")
        f.write(f"#define VID_FPS {fps}\n")
        f.write(f"#define VID_FRAMES {len(frames)}\n\n")
        f.write(f"const uint16_t videoData[VID_FRAMES][VID_W*VID_H] PROGMEM = {{\n")
        for img in frames:
            codes = frame_codes(img, S, dither)
            f.write("  {")
            f.write(",".join(str(c) for c in codes))
            f.write("},\n")
        f.write("};\n")

if __name__ == "__main__":
    main()
