@echo off
setlocal EnableDelayedExpansion
cd /d "%~dp0"
title Compilation ESP32 - ESP-enigme-64x64

rem  Un seul .bat pour tout le dossier : demande le sketch puis le port.
rem  Usage direct possible : compiler.bat [sketch] [port]
rem  Carte choisie selon le sketch :
rem    *telecommande* / *manette*        -> ESP32 classique (esp32:esp32:esp32)
rem    demo_videos* / enigme_64x64       -> ESP32-S3, partition huge_app (videos embarquees)
rem    autres                            -> ESP32-S3

set "SKETCH=%~1"
if not "%SKETCH%"=="" goto :sketch_ok
echo.
echo   Que compiler ?
set N=0
for /d %%D in (*) do if exist "%%D\%%D.ino" (
  set /a N+=1
  set "S!N!=%%D"
  echo     !N!. %%D
)
echo.
set /p "CH=  Numero : "
set "SKETCH=!S%CH%!"
if "%SKETCH%"=="" ( echo   Choix invalide. & pause & exit /b 1 )
:sketch_ok
if not exist "%SKETCH%\%SKETCH%.ino" ( echo   Sketch introuvable : %SKETCH% & pause & exit /b 1 )

set "FQBN=esp32:esp32:esp32s3"
echo %SKETCH% | findstr /i "telecommande manette" >nul && set "FQBN=esp32:esp32:esp32"
echo %SKETCH% | findstr /i "demo_videos enigme_64x64" >nul && set "FQBN=esp32:esp32:esp32s3:PartitionScheme=huge_app"

set "PORT=%~2"
if not "%PORT%"=="" goto :port_ok
echo.
echo   Ports actuels :
powershell -NoProfile -Command "Get-PnpDevice -Class Ports -PresentOnly | ForEach-Object { '    ' + $_.FriendlyName }"
echo.
set /p "PORT=  Port de la carte (ex : COM21) : "
if "%PORT%"=="" ( echo   Aucun port saisi. & pause & exit /b 1 )
if /i not "%PORT:~0,3%"=="COM" set "PORT=COM%PORT%"
:port_ok
set "BAUD=115200"

set "CLI=%ProgramFiles%\Arduino IDE\resources\app\lib\backend\resources\arduino-cli.exe"
if not exist "%CLI%" set "CLI=%LOCALAPPDATA%\Programs\Arduino IDE\resources\app\lib\backend\resources\arduino-cli.exe"
if not exist "%CLI%" for %%I in (arduino-cli.exe) do set "CLI=%%~$PATH:I"
if not exist "%CLI%" (
  echo   arduino-cli introuvable. Installez l'IDE Arduino 2 puis relancez.
  pause & exit /b 1
)

echo.
echo ================================================================
echo   Sketch : %SKETCH%
echo   Carte  : %FQBN%
echo   Port   : %PORT%
echo ================================================================
echo.
echo [1/2] Compilation...
"%CLI%" compile --fqbn %FQBN% "%SKETCH%"
if errorlevel 1 ( echo. & echo   ECHEC DE LA COMPILATION - rien n'a ete envoye. & pause & exit /b 1 )
echo   Compilation OK.
echo.
choice /c ON /n /m "[2/2] Televerser sur %PORT% ? (O/N) "
if errorlevel 2 goto :fin
"%CLI%" upload -p %PORT% --fqbn %FQBN% "%SKETCH%"
if errorlevel 1 (
  echo.
  echo   ECHEC DU TELEVERSEMENT.
  echo   - %PORT% est-il bien le port de la carte ?
  echo   - Un moniteur serie ouvert garde le port et bloque l'envoi.
  pause & exit /b 1
)
echo   Televersement OK.
echo.
choice /c ON /n /m "Ouvrir le moniteur serie a %BAUD% bauds ? (O/N) "
if errorlevel 2 goto :fin
echo   Ctrl+C pour quitter le moniteur.
"%CLI%" monitor -p %PORT% -c baudrate=%BAUD%
:fin
pause
exit /b 0
