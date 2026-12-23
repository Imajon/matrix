@echo off
setlocal
cd /d "%~dp0"
title Compilation ESP32-S3 - enigme_64x64

rem  enigme_64x64 embarque une video en PROGMEM (video_frames.h, ~1.1 Mo) :
rem  ca depasse le schema de partitions par defaut, d'ou huge_app ici (a la
rem  difference de compiler.bat generique).
rem  Usage : compiler-enigme_64x64.bat [port]   (sans port : demande)

set "SKETCH=enigme_64x64"
set "PORT=%~1"
if not "%PORT%"=="" goto :port_ok
echo.
echo   Ports actuels :
powershell -NoProfile -Command "Get-PnpDevice -Class Ports -PresentOnly | ForEach-Object { '    ' + $_.FriendlyName }"
echo.
set /p "PORT=  Port de la carte (ex : COM21) : "
if "%PORT%"=="" (
  echo   Aucun port saisi.
  pause
  exit /b 1
)
:port_ok
set "FQBN=esp32:esp32:esp32s3:PartitionScheme=huge_app"
set "BAUD=115200"

set "CLI=%ProgramFiles%\Arduino IDE\resources\app\lib\backend\resources\arduino-cli.exe"
if not exist "%CLI%" set "CLI=%LOCALAPPDATA%\Programs\Arduino IDE\resources\app\lib\backend\resources\arduino-cli.exe"
if not exist "%CLI%" for %%I in (arduino-cli.exe) do set "CLI=%%~$PATH:I"
if not exist "%CLI%" (
  echo.
  echo   arduino-cli est introuvable.
  echo   Installez l'IDE Arduino 2 ^(https://www.arduino.cc/en/software^)
  echo   puis relancez ce fichier.
  echo.
  pause
  exit /b 1
)

if not exist "%SKETCH%\%SKETCH%.ino" (
  echo.
  echo   Sketch introuvable : %SKETCH%\%SKETCH%.ino
  echo.
  pause
  exit /b 1
)
if not exist "%SKETCH%\video_attract.h" (
  echo.
  echo   video_attract.h absent de %SKETCH%\ - copier une video de
  echo   _Proto2026\ESP-matrix-video\bibliotheque\*.h sous ce nom ^(et video_game.h^) avant de compiler.
  echo.
  pause
  exit /b 1
)

echo ================================================================
echo   Sketch : %SKETCH%  (partition huge_app, video embarquee)
echo   Carte  : %FQBN%
echo   Port   : %PORT%
echo ================================================================
echo.
echo [1/2] Compilation...
echo.
"%CLI%" compile --fqbn %FQBN% "%SKETCH%"
if errorlevel 1 (
  echo.
  echo   ECHEC DE LA COMPILATION - rien n'a ete envoye a la carte.
  echo.
  pause
  exit /b 1
)
echo.
echo   Compilation OK.
echo.

choice /c ON /n /m "[2/2] Televerser sur %PORT% ? (O/N) "
if errorlevel 2 goto :fin
echo.
"%CLI%" upload -p %PORT% --fqbn %FQBN% "%SKETCH%"
if errorlevel 1 (
  echo.
  echo   ECHEC DU TELEVERSEMENT.
  echo   - %PORT% est-il bien le port de la carte ^(voir Gestionnaire de peripheriques^) ?
  echo   - Un moniteur serie ouvert ^(IDE Arduino^) garde le port et bloque l'envoi.
  echo   - Au besoin : compiler-enigme_64x64.bat COMx
  echo.
  pause
  exit /b 1
)
echo.
echo   Televersement OK.
echo.

choice /c ON /n /m "Ouvrir le moniteur serie a %BAUD% bauds ? (O/N) "
if errorlevel 2 goto :fin
echo.
echo   Ctrl+C pour quitter le moniteur.
echo.
"%CLI%" monitor -p %PORT% -c baudrate=%BAUD%

:fin
echo.
pause
exit /b 0
