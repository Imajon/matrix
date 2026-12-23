@echo off
setlocal
cd /d "%~dp0"
title Compilation ESP32-S3 - ENIGME 4x64

rem  Compile (et televerse, apres confirmation) un sketch du dossier.
rem  Usage : compiler.bat [dossier_sketch] [port]
rem  Exemple : compiler.bat sd_test COM21

rem  ---- Reglages par defaut --------------------------------------------
set "SKETCH=%~1"
if "%SKETCH%"=="" set "SKETCH=sd_test"
set "PORT=%~2"
rem  COM21 = carte matrice Seengreat v2 (a adapter).
if "%PORT%"=="" set "PORT=COM21"
set "FQBN=esp32:esp32:esp32s3"
set "BAUD=115200"
rem  ---------------------------------------------------------------------

rem  arduino-cli est fourni avec l'IDE Arduino 2 ; sinon on prend celui du PATH.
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
  echo   Usage : %~nx0 [dossier_sketch] [port]
  echo.
  pause
  exit /b 1
)

echo ================================================================
echo   Sketch : %SKETCH%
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
  echo   - Au besoin : compiler.bat %SKETCH% COMx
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
