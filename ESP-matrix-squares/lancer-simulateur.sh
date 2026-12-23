#!/usr/bin/env bash
# Lanceur du simulateur de matrice (macOS / Linux).
cd "$(dirname "$0")" || exit 1

if ! command -v node >/dev/null 2>&1; then
  echo "Node.js est introuvable. Installez-le depuis https://nodejs.org"
  exit 1
fi

echo "Demarrage du serveur sur http://localhost:3461 ..."
# Ouvre le navigateur apres un court delai, en tache de fond.
( sleep 2; { command -v xdg-open >/dev/null && xdg-open http://localhost:3461; } \
          || { command -v open >/dev/null && open http://localhost:3461; } ) >/dev/null 2>&1 &

# Serveur au premier plan : Ctrl+C ou fermeture du terminal l'arrete.
node server.js
