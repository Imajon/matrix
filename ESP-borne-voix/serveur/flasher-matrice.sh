#!/bin/sh
# Lancé sur le Pi par televerser-matrice-depuis-pi.bat : flashe /tmp/matrice-firmware.bin sur la matrice (ESP32-S3) branchée en USB.
# $1 = port facultatif (ex. /dev/ttyACM0).
outil() { command -v esptool || command -v esptool.py; }
if [ -z "$(outil)" ]; then
  echo "esptool absent : installation (attend si un autre apt tourne, jusqu'à 10 min)..."
  APT="sudo apt-get -o DPkg::Lock::Timeout=600 -y"
  $APT install esptool || { $APT update && $APT install esptool; }
fi
E=$(outil)
if [ -z "$E" ]; then
  echo "ECHEC : esptool introuvable et impossible à installer (le Pi a-t-il internet ?)"
  exit 1
fi
echo "outil : $E"
# port : celui donné, sinon le premier /dev/ttyACM* (la carte S3) ; sinon esptool cherche seul
P="$1"; [ -z "$P" ] && P=$(ls /dev/ttyACM* 2>/dev/null | head -1)
PORT=""; [ -n "$P" ] && PORT="--port $P"
sudo systemctl stop borne-voix          # le service tient le port USB de la matrice
# --no-stub : le paquet Debian d'esptool n'a pas le stub de l'ESP32-S3 (plus lent : ~40 s à 115200 bauds)
sudo $E --chip esp32s3 $PORT --no-stub write_flash 0x10000 /tmp/matrice-firmware.bin
RES=$?
sudo systemctl start borne-voix
[ $RES -eq 0 ] && echo "Téléversement OK" || echo "ECHEC du téléversement (code $RES)"
exit $RES
