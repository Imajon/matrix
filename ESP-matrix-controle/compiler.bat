@echo off
setlocal
cd /d "%~dp0"
title Compilation ESP32-S3 - matrice effets / manette

rem  Compile (et televerse, apres confirmation) un sketch du projet.
rem  Ce projet a DEUX sketches sur DEUX cartes :
rem     matrice_effets   -> recepteur HUB75 (ESP32-S3 + adaptateur Seengreat)
rem     manette_capteurs -> emetteur (boutons + capteurs resistifs)
rem  Usage   : compiler.bat [dossier_sketch] [port]
rem  Le PORT est DETECTE AUTOMATIQUEMENT s'il n'est pas fourni (voir :detect_port).
rem  Exemples: compiler.bat matrice_effets
rem            compiler.bat manette_capteurs COM8

rem  ---- Reglages par defaut --------------------------------------------
set "SKETCH=%~1"
if "%SKETCH%"=="" set "SKETCH=matrice_effets"
set "PORT=%~2"
rem  Si PORT est vide, il sera detecte automatiquement plus bas.
rem  FQBN par sketch : la matrice tourne sur un ESP32-S3 (adaptateur Seengreat),
rem  la manette et le test tournent sur un ESP32 CLASSIQUE. On choisit la bonne
rem  carte automatiquement (un 3e argument peut forcer un autre FQBN).
set "FQBN=esp32:esp32:esp32s3"
if /I "%SKETCH%"=="manette_capteurs" set "FQBN=esp32:esp32:esp32"
if /I "%SKETCH%"=="test_controleur"  set "FQBN=esp32:esp32:esp32"
if /I "%SKETCH%"=="test_pcf8575"     set "FQBN=esp32:esp32:esp32"
if not "%~3"=="" set "FQBN=%~3"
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
  echo   Sketches disponibles : matrice_effets, matrice_controle, manette_capteurs, test_controleur, test_pcf8575
  echo.
  pause
  exit /b 1
)

rem  Detection automatique du port si non impose en argument.
if "%PORT%"=="" call :detect_port
if "%PORT%"=="" (
  echo.
  echo   Aucun ESP detecte sur un port USB-serie.
  echo   - Branchez la carte et laissez le pilote s'installer, ou
  echo   - imposez le port : %~nx0 %SKETCH% COMx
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
  echo   - Au besoin : %~nx0 %SKETCH% COMx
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
rem  :detect_port
rem  Cherche le port COM d'un ESP par le VID de son pont USB-serie :
rem    10C4 = CP210x (Silicon Labs)   1A86 = CH340 / CH343 (QinHeng)
rem    0403 = FTDI                    303A = USB natif ESP32-S3 (Espressif)
rem    067B = Prolific
rem  - un seul trouve      -> PORT est renseigne
rem  - plusieurs trouves   -> on affiche la liste et on demande lequel
rem  - aucun               -> PORT reste vide (l'appelant affiche l'aide)
rem  ====================================================================
:detect_port
echo   Detection automatique du port de l'ESP...
set "DETECT="
powershell -NoProfile -ExecutionPolicy Bypass -Command "$re='VID_(10C4|1A86|0403|303A|067B)'; $p=Get-CimInstance Win32_PnPEntity | Where-Object { $_.PNPDeviceID -match $re -and $_.Name -match '\(COM\d+\)' } | ForEach-Object { if($_.Name -match '\((COM\d+)\)'){$matches[1]} } | Sort-Object -Unique; if(@($p).Count -eq 0){'NONE'} elseif(@($p).Count -eq 1){\"$p\"} else {'MULTI ' + ($p -join ' ')}" > "%TEMP%\esp_port.txt" 2>nul
if exist "%TEMP%\esp_port.txt" set /p DETECT=<"%TEMP%\esp_port.txt"
del "%TEMP%\esp_port.txt" 2>nul
if not defined DETECT goto :eof
if /I "%DETECT%"=="NONE" goto :eof
if /I "%DETECT:~0,5%"=="MULTI" (
  echo   Plusieurs cartes ESP detectees : %DETECT:~6%
  set /p "PORT=  Entrez le port a utiliser ^(ex COM8^) : "
  goto :eof
)
set "PORT=%DETECT%"
echo   Port detecte : %PORT%
goto :eof
