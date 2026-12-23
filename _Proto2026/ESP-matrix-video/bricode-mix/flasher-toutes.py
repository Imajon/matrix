#!/usr/bin/env python3
"""Flashe le mixeur synchronise (firmware + videos) sur TOUTES les consoles ESP32-C3 branchees en USB, en parallele.
Prerequis : bricode_sync compile (compiler-sync.bat) et bricode_sync/vid.bin genere (gen_video.py).
Fabrique bricode_sync/full.bin = image 4 Mo complete (bootloader + partitions + app + videos en 0x120000)."""
import glob, json, os, subprocess, sys

HERE = os.path.dirname(os.path.abspath(__file__))
CLI = r"C:\Program Files\Arduino IDE\resources\app\lib\backend\resources\arduino-cli.exe"
VID = os.path.join(HERE, "bricode_mix", "vid.bin")
FULL = os.path.join(HERE, "bricode_sync", "full.bin")

merged = sorted(glob.glob(os.path.join(os.environ["LOCALAPPDATA"], "arduino", "sketches", "*", "bricode_sync.ino.merged.bin")),
                key=os.path.getmtime)
if not merged:
    sys.exit("Compile d'abord bricode_sync (compiler-sync.bat).")
img = bytearray(open(merged[-1], "rb").read())
vid = open(VID, "rb").read()
assert len(img) == 0x400000 and 0x120000 + len(vid) <= len(img), "image ou videos de mauvaise taille"
img[0x120000:0x120000 + len(vid)] = vid
open(FULL, "wb").write(img)

esptool = sorted(glob.glob(os.path.join(os.environ["LOCALAPPDATA"], "Arduino15", "packages", "esp32", "tools", "esptool_py", "*", "esptool.exe")))[-1]
ports = [e["port"]["address"] for e in json.loads(subprocess.run([CLI, "board", "list", "--format", "json"], capture_output=True, text=True).stdout)
         .get("detected_ports", []) if e["port"].get("properties", {}).get("vid", "").lower() == "0x303a"]   # USB natif Espressif (C3/S3)
if not ports:
    sys.exit("Aucune console ESP32 branchee.")
print("Consoles :", ", ".join(ports))
procs = [(p, subprocess.Popen([esptool, "--chip", "esp32c3", "--port", p, "--baud", "921600", "write-flash", "0x0", FULL],
                              stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)) for p in ports]
for p, pr in procs:
    out = pr.communicate()[0]
    print(p, "OK" if pr.returncode == 0 else "ECHEC\n" + out[-400:])
