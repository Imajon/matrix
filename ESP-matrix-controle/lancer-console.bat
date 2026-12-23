@echo off
setlocal
cd /d "%~dp0"
title Console des effets - serveur + navigateur

rem  ─────────────────────────────────────────────────────────────────────────
rem  Lance, sur CE PC (le principal), le serveur de synchro + la console dans le
rem  navigateur. Les AUTRES PC du reseau n'ont qu'a ouvrir l'adresse affichee
rem  dans la fenetre du serveur (http://<ip-de-ce-PC>:8080/).
rem  Double-clique simplement ce fichier.
rem  ─────────────────────────────────────────────────────────────────────────

set "PORT=8080"

rem  1) Node.js present ?
where node >nul 2>nul
if errorlevel 1 (
  echo.
  echo   Node.js est introuvable.
  echo   Installe-le depuis https://nodejs.org puis relance ce fichier.
  echo.
  pause
  exit /b 1
)

rem  2) Serveur deja lance sur ce port ? (on ne le relance pas deux fois)
netstat -ano | findstr /r /c:":%PORT% .*LISTENING" >nul 2>nul
if not errorlevel 1 (
  echo.
  echo   Un serveur ecoute deja sur le port %PORT% : on ouvre juste la console.
  echo.
) else (
  rem  Lance le serveur dans SA PROPRE fenetre (il y affiche les adresses LAN).
  start "Console Sync (serveur) - NE PAS FERMER" cmd /k node "%~dp0console-sync-server.js"
  rem  Laisse au serveur le temps de demarrer.
  timeout /t 2 /nobreak >nul
)

rem  3) Ouvre la console dans le navigateur par defaut de ce PC.
start "" "http://localhost:%PORT%/"

echo.
echo   Console ouverte sur http://localhost:%PORT%/
echo   Sur les AUTRES PC du reseau local, ouvre l'adresse http://^<ip-de-ce-PC^>:%PORT%/
echo   (l'IP exacte est affichee dans la fenetre "Console Sync (serveur)").
echo.
echo   Pour tout arreter : ferme la fenetre du serveur.
echo.
timeout /t 4 /nobreak >nul
exit /b 0
