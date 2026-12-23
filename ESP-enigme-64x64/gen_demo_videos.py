#!/usr/bin/env python3
"""gen_demo_videos.py — assemble demo_videos/videos.h a partir de la bibliotheque
_Proto2026/ESP-matrix-video/bibliotheque/*.h (64x64 RGB565, 24 i/s, 144 images).
On garde les N premieres images de chaque video (le flash du S3 en huge_app = 3 Mo,
une image = 8 Ko) et on donne a chacune un nom de tableau distinct.
Usage : python gen_demo_videos.py [--frames 72] [--step 1] [--out demo_videos/videos.h] [video1 video2 ...]
  --step 2 : une image sur deux, relue a 12 i/s (moitie moins de flash, un peu plus saccade)
"""
import argparse, os, sys
HERE = os.path.dirname(os.path.abspath(__file__))
LIB = os.path.join(HERE, "..", "_Proto2026", "ESP-matrix-video", "bibliotheque")
ap = argparse.ArgumentParser()
ap.add_argument("--frames", type=int, default=72, help="images gardees par video (apres --step)")
ap.add_argument("--step", type=int, default=1)
ap.add_argument("--out", default=os.path.join(HERE, "demo_videos", "videos.h"))
ap.add_argument("names", nargs="*", default=["influenceuseV1", "fluid2", "TechnoMix", "Space1"])
args = ap.parse_args()
N, STEP, NAMES, OUT = args.frames, args.step, args.names, args.out

out = ["// Genere par gen_demo_videos.py — NE PAS EDITER", "#pragma once", "#include <pgmspace.h>", "",
       f"#define DEMO_FRAMES {N}", f"#define DEMO_FPS {24 // STEP}", f"#define DEMO_COUNT {len(NAMES)}", ""]
for i, name in enumerate(NAMES):
    frames = []; k = 0
    with open(os.path.join(LIB, name + ".h"), encoding="utf8", errors="ignore") as f:
        for line in f:
            if line.startswith("  {") and line.rstrip().endswith("},"):
                k += 1
                if (k - 1) % STEP == 0: frames.append(line.rstrip())
                if len(frames) == N: break
    assert len(frames) == N, f"{name}: {len(frames)} images seulement"
    out.append(f"const uint16_t demoVid{i}[DEMO_FRAMES][4096] PROGMEM = {{   // {name}")
    out += frames; out.append("};\n")
out.append("const uint16_t *const DEMO_PTR[DEMO_COUNT] = {" + ",".join(f"&demoVid{i}[0][0]" for i in range(len(NAMES))) + "};")
out.append("const char *const DEMO_NAME[DEMO_COUNT] = {" + ",".join(f'"{n}"' for n in NAMES) + "};")
open(OUT, "w", encoding="utf8").write("\n".join(out) + "\n")
print(f"{len(NAMES)} videos x {N} images = {len(NAMES)*N*8} Ko de flash -> {OUT}")
