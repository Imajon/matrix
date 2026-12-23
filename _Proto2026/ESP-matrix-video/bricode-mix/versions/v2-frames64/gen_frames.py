#!/usr/bin/env python3
"""Genere mix_frames.h : 15 cases 64x64 x NF images RGB565 (memes videos/decalages que mix.c).
Usage : python gen_frames.py [dossier_videos]   (ffmpeg dans le PATH)"""
import glob, os, subprocess, sys

NT, NF, FPS, T = 15, 20, 10, 64          # 15*20*8 Ko = 2,4 Mo (partition huge_app = 3 Mo)
here = os.path.dirname(os.path.abspath(__file__))
d = sys.argv[1] if len(sys.argv) > 1 else os.path.join(here, "..", "..", "Video64x64")
vids = sorted(glob.glob(os.path.join(d, "*.mp4")))
assert vids, "aucun mp4"
n = len(vids)
size = T * T * 3
with open(os.path.join(here, "mix_frames.h"), "w") as h:
    h.write("// genere par gen_frames.py - ne pas editer\n#pragma once\n#include <stdint.h>\n")
    h.write("#define NT %d\n#define NF %d\n#define FRAME_MS %d\n" % (NT, NF, 1000 // FPS))
    h.write("static const uint16_t FR[NT][NF][%d] = {\n" % (T * T))
    for i in range(NT):
        raw = subprocess.run(
            ["ffmpeg", "-v", "error", "-ss", str((i // n) * 3), "-i", vids[i % n],
             "-vf", "scale=%d:%d:flags=neighbor,fps=%d" % (T, T, FPS), "-frames:v", str(NF),
             "-f", "rawvideo", "-pix_fmt", "rgb24", "-"],
            capture_output=True, check=True).stdout
        raw += b"\0" * (size * NF - len(raw))     # clip trop court : fin noire
        h.write("{\n")
        for f in range(NF):
            px = raw[f * size:(f + 1) * size]
            h.write("{" + ",".join(str(((px[k] & 0xF8) << 8) | ((px[k + 1] & 0xFC) << 3) | (px[k + 2] >> 3))
                                   for k in range(0, size, 3)) + "},\n")
        h.write("},\n")
        print(i, os.path.basename(vids[i % n]))
    h.write("};\n")
