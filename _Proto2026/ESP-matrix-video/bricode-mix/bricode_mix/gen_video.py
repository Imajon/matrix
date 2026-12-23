#!/usr/bin/env python3
"""Encode quelques clips en MJPEG 320x240 et ecrit vid.bin (a flasher dans la partition vid, partition 'vid').
Format : u32 'VID1', u32 nclips, u32 nframes, nclips*(u32 first,u32 count), (nframes+1)*u32 offsets, puis les JPEG.
Qualite : la plus haute (q ffmpeg le plus bas) qui tient dans 0x2E0000 octets. Usage : python gen_video.py"""
import os, struct, subprocess, tempfile, glob

HERE = os.path.dirname(os.path.abspath(__file__))
V = os.path.join(HERE, "..", "..")
FLUIDS = os.path.join(V, "DL", "MAGIC FLUIDS HDR __ 4K MACRO COLORS __ HDR VISUALS __ FLUID ART __.mp4")
TUNNEL = glob.glob(os.path.join(V, "DL", "*Neon-Blue-Glowing-Tunnel*.mp4"))[0]
JOURNAL = os.path.join(V, "Video64x64", "video_journal4.mp4")
FPS, SECS, LIMIT = 12, 6, 0x2E0000
CLIPS = [(FLUIDS, 55), (FLUIDS, 85), (FLUIDS, 130), (TUNNEL, 20), (JOURNAL, 30)]   # (fichier, debut en s)


def encode(q):
    frames, firsts = [], []
    for src, ss in CLIPS:
        with tempfile.TemporaryDirectory() as d:
            subprocess.run(["ffmpeg", "-v", "error", "-ss", str(ss), "-i", src, "-t", str(SECS),
                            "-vf", "fps=%d,scale=320:240:force_original_aspect_ratio=increase,crop=320:240" % FPS,
                            "-c:v", "mjpeg", "-pix_fmt", "yuvj420p", "-q:v", str(q), os.path.join(d, "f%04d.jpg")],
                           check=True)
            fs = sorted(glob.glob(os.path.join(d, "f*.jpg")))
            firsts.append((len(frames), len(fs)))
            frames += [open(p, "rb").read() for p in fs]
    head = 12 + 8 * len(CLIPS) + 4 * (len(frames) + 1)
    offs, o = [], head
    for fr in frames:
        offs.append(o); o += len(fr)
    offs.append(o)
    blob = struct.pack("<4sII", b"VID1", len(CLIPS), len(frames))
    blob += b"".join(struct.pack("<II", a, b) for a, b in firsts)
    blob += struct.pack("<%dI" % len(offs), *offs) + b"".join(frames)
    return blob, len(frames)


for q in range(7, 32):
    blob, n = encode(q)
    print("q=%d : %d images, %d octets" % (q, n, len(blob)))
    if len(blob) <= LIMIT:
        break
open(os.path.join(HERE, "vid.bin"), "wb").write(blob)
print("vid.bin ecrit (q=%d, %.1f s par clip)" % (q, SECS))
