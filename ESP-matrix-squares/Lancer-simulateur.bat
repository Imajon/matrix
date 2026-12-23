@echo off
setlocal
cd /d "%~dp0"
title Simulateur matrice LED

set PORT=3461

where node >nul 2>nul
if errorlevel 1 (
  echo.
  echo   Node.js est introuvable.
  echo   Installez-le depuis https://nodejs.org puis relancez ce fichier.
  echo.
  pause
  exit /b 1
)

rem  Arrete un eventuel serveur deja present sur le port (evite EADDRINUSE).
for /f "tokens=5" %%a in ('netstat -ano ^| findstr ":%PORT% " ^| findstr "LISTENING"') do (
  echo Arret du serveur existant sur le port %PORT% ^(PID %%a^)...
  taskkill /F /PID %%a >nul 2>nul
)

echo Demarrage du serveur sur http://localhost:%PORT% ...
rem  Serveur dans sa propre fenetre (la fermer arrete le serveur).
start "Simulateur matrice LED - serveur" cmd /k node server.js
rem  Petit delai le temps que le serveur soit pret, puis ouverture du navigateur.
timeout /t 2 /nobreak >nul
start "" http://localhost:%PORT%
exit /b 0
