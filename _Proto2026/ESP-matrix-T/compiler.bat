@echo off
setlocal
cd /d "%~dp0"
title Compilation installation en T - manette / horizontal / vertical

rem  ====================================================================
rem  Compilateur INTERACTIF pour l'installation en T (3 ESP).
rem  Il demande :
rem    1) QUEL sketch  -> la CARTE (FQBN) en decoule automatiquement
rem    2) SUR QUEL PORT (detecte tout seul, ou saisi a la main)
rem  puis compile, propose le televersement, puis le moniteur serie.
rem
rem  Sketches :
rem    T_manette     -> manette 4 boutons        (ESP32 classique)
rem    T_horizontal  -> barre du T, 2 panneaux    (ESP32-S3, MAITRE)
rem    T_vertical    -> pied du T, 3 panneaux      (ESP32-S3, ESCLAVE)
rem
rem  Raccourci non interactif : compiler.bat T_horizontal COM8
rem  ====================================================================

set "SKETCH=%~1"
set "PORT=%~2"
set "BAUD=115200"

rem  ---- arduino-cli (fourni avec l'IDE Arduino 2, sinon dans le PATH) ----
set "CLI=%ProgramFiles%\Arduino IDE\resources\app\lib\backend\resources\arduino-cli.exe"
if not exist "%CLI%" set "CLI=%LOCALAPPDATA%\Programs\Arduino IDE\resources\app\lib\backend\resources\arduino-cli.exe"
if not exist "%CLI%" for %%I in (arduino-cli.exe) do set "CLI=%%~$PATH:I"
if not exist "%CLI%" (
  echo.
  echo   arduino-cli est introuvable.
  echo   Installez l'IDE Arduino 2 ^(https://www.arduino.cc/en/software^) puis relancez.
  echo.
  pause
  exit /b 1
)

rem  ---- 1) Choix du sketch (si non fourni en argument) ------------------
if not "%SKETCH%"=="" goto :have_sketch
echo.
echo   ================================================================
echo     QUEL ESP veux-tu compiler ?
echo   ================================================================
echo     [1] T_manette      manette 4 boutons        (ESP32 classique)
echo     [2] T_horizontal   barre du T, 2 panneaux    (ESP32-S3, MAITRE)
echo     [3] T_vertical     pied du T, 3 panneaux      (ESP32-S3, ESCLAVE)
echo   ================================================================
choice /c 123 /n /m "  Ton choix (1/2/3) : "
if errorlevel 3 set "SKETCH=T_vertical"   & goto :have_sketch
if errorlevel 2 set "SKETCH=T_horizontal" & goto :have_sketch
if errorlevel 1 set "SKETCH=T_manette"    & goto :have_sketch

:have_sketch
rem  ---- Carte (FQBN) deduite du sketch ---------------------------------
set "FQBN=esp32:esp32:esp32s3"
if /I "%SKETCH%"=="T_manette" set "FQBN=esp32:esp32:esp32"
if not "%~3"=="" set "FQBN=%~3"

if not exist "%SKETCH%\%SKETCH%.ino" (
  echo.
  echo   Sketch introuvable : %SKETCH%\%SKETCH%.ino
  echo   Sketches disponibles : T_manette, T_horizontal, T_vertical
  echo.
  pause
  exit /b 1
)

rem  ---- Sync du code de jeu partage vers l'afficheur -------------------
rem  Les 2 afficheurs partagent common\T_game.h (source unique). On recopie
rem  avant chaque compilation pour qu'ils soient toujours a jour.
if /I not "%SKETCH%"=="T_manette" (
  if exist "common\T_game.h" (
    copy /y "common\T_game.h" "%SKETCH%\T_game.h" >nul
    echo   T_game.h synchronise depuis common\.
  )
)

rem  ---- 2) Port (detecte, sinon demande) -------------------------------
if "%PORT%"=="" call :detect_port
if "%PORT%"=="" (
  echo.
  echo   Aucun ESP detecte automatiquement.
  set /p "PORT=  Entre le port a la main (ex COM8), ou laisse vide pour annuler : "
)
if "%PORT%"=="" (
  echo   Annule : aucun port.
  pause
  exit /b 1
)

echo.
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
  echo   - %PORT% est-il bien le port de la carte ^(Gestionnaire de peripheriques^) ?
  echo   - Un moniteur serie ouvert garde le port et bloque l'envoi.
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

rem  ====================================================================
rem  :detect_port  -  cherche le port COM d'un ESP par le VID du pont USB :
rem    10C4 = CP210x   1A86 = CH340/CH343   0403 = FTDI
rem    303A = USB natif ESP32-S3            067B = Prolific
rem  Plusieurs cartes branchees -> liste puis demande laquelle.
rem  ====================================================================
:detect_port
echo   Detection automatique du port de l'ESP...
set "DETECT="
powershell -NoProfile -ExecutionPolicy Bypass -Command "$re='VID_(10C4|1A86|0403|303A|067B)'; $p=Get-CimInstance Win32_PnPEntity | Where-Object { $_.PNPDeviceID -match $re -and $_.Name -match '\(COM\d+\)' } | ForEach-Object { if($_.Name -match '\((COM\d+)\)'){$matches[1]} } | Sort-Object -Unique; if(@($p).Count -eq 0){'NONE'} elseif(@($p).Count -eq 1){\"$p\"} else {'MULTI ' + ($p -join ' ')}" > "%TEMP%\esp_port_t.txt" 2>nul
if exist "%TEMP%\esp_port_t.txt" set /p DETECT=<"%TEMP%\esp_port_t.txt"
del "%TEMP%\esp_port_t.txt" 2>nul
if not defined DETECT goto :eof
if /I "%DETECT%"=="NONE" goto :eof
if /I "%DETECT:~0,5%"=="MULTI" (
  echo   Plusieurs cartes ESP detectees : %DETECT:~6%
  set /p "PORT=  Entre le port a utiliser ^(ex COM8^) : "
  goto :eof
)
set "PORT=%DETECT%"
echo   Port detecte : %PORT%
goto :eof
