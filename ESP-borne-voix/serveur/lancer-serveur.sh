#!/bin/sh
# Raspberry Pi / Linux : cree l'environnement virtuel Python (une fois), installe, lance le serveur.
# Cle Mistral : variable MISTRAL_API_KEY, sinon premiere ligne de cle.txt. Token : TOKEN, sinon token.txt (genere).
cd "$(dirname "$0")" || exit 1

[ -x .venv/bin/python ] || python3 -m venv .venv || { echo "Installe python3-venv : sudo apt install python3-venv"; exit 1; }
.venv/bin/python -m pip install -q -r requirements.txt || exit 1

if [ -z "$MISTRAL_API_KEY" ]; then
  CLE=cle.txt; [ -f cle.txt ] || CLE=clef.txt
  [ -f "$CLE" ] || { echo "Cree cle.txt avec la cle Mistral sur la premiere ligne"; exit 1; }
  MISTRAL_API_KEY=$(head -1 "$CLE" | tr -d '\r\n ')
fi
if [ -z "$TOKEN" ]; then
  [ -f token.txt ] || .venv/bin/python -c "import uuid; print(uuid.uuid4().hex)" > token.txt
  TOKEN=$(head -1 token.txt | tr -d '\r\n ')
fi
# Matrice branchee en USB : serie.txt contient le port (ex. /dev/ttyACM0) ou "auto". Sans ce fichier : matrice en WiFi.
[ -z "$MATRICE_SERIE" ] && [ -f serie.txt ] && MATRICE_SERIE=$(head -1 serie.txt | tr -d '\r\n ')
export MISTRAL_API_KEY TOKEN MATRICE_SERIE

echo "Serveur sur le port 8080. TOKEN a mettre dans les sketchs : $TOKEN"
# affiche un message quand le port repond vraiment (60 s max)
( for i in $(seq 60); do
    .venv/bin/python -c "import socket,sys; sys.exit(socket.socket().connect_ex(('127.0.0.1',${PORT:-8080})))" 2>/dev/null       && { echo ">>> SERVEUR PRET sur le port ${PORT:-8080}"; exit 0; }
    sleep 1
  done
  echo ">>> Le serveur ne repond toujours pas apres 60 s" ) &
exec .venv/bin/python server.py
