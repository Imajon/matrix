@echo off
setlocal
cd /d "%~dp0"
rem  ====================================================================
rem  MOTEUR de compilation de l'installation MATRICE DUEL.
rem  Ne pas double-cliquer directement : passer par un des DEUX menus, qui
rem  couvrent chacun les 6 cartes d'une configuration complete :
rem     compiler-JEU-SIMPLE.bat  -> jeu + pad + 4 matrices  (menu de jeux)
rem     compiler-JEU-ENIGME.bat  -> jeu + pad + 4 enigmes   (Protocole H)
rem  (les anciens scripts un-par-carte sont dans versions/anciens-compilateurs/)
rem
rem  On COMPILE toujours (aucune carte requise). Le televersement n'est
rem  propose QUE si une carte est detectee (ou si un port est passe en arg).
rem
rem  Usage interne : compiler.bat "<dossier_sketch>" <FQBN> [port] [defines] [tag]
rem     [defines] : -D a passer au compilateur, ex "-DPROTOCOLE_H=0". Passe
rem                 via build.defines (la SEULE propriete sur laquelle le coeur
rem                 ESP32 accepte des -D en plus : ecraser compiler.cpp.extra_flags
rem                 casse la detection des librairies).
rem                 (laisser "" si aucun mais qu'on veut un tag)
rem     [tag]     : suffixe du dossier de build, pour qu'une variante ne recycle
rem                 pas le binaire d'une autre (ex "idx2")
rem  ====================================================================
set "SKETCHDIR=%~1"
set "FQBN=%~2"
set "PORT=%~3"
set "XFLAGS=%~4"
set "TAG=%~5"
set "BAUD=115200"

if "%SKETCHDIR%"=="" ( echo   Usage : compiler.bat "<dossier_sketch>" ^<FQBN^> [port] & echo. & pause & exit /b 1 )
if "%FQBN%"=="" set "FQBN=esp32:esp32:esp32s3"

rem  Nom du sketch = dernier element du chemin (dossier == fichier .ino attendu).
for %%I in ("%SKETCHDIR%") do set "SKNAME=%%~nxI"
title Compilation - %SKNAME% (%FQBN%)

rem  arduino-cli fourni avec l'IDE Arduino 2 ; sinon celui du PATH.
set "CLI=%ProgramFiles%\Arduino IDE\resources\app\lib\backend\resources\arduino-cli.exe"
if not exist "%CLI%" set "CLI=%LOCALAPPDATA%\Programs\Arduino IDE\resources\app\lib\backend\resources\arduino-cli.exe"
if not exist "%CLI%" for %%I in (arduino-cli.exe) do set "CLI=%%~$PATH:I"
if not exist "%CLI%" (
  echo.
  echo   arduino-cli introuvable. Installez l'IDE Arduino 2 puis relancez.
  echo.
  pause & exit /b 1
)

if not exist "%SKETCHDIR%\%SKNAME%.ino" (
  echo.
  echo   Sketch introuvable : %SKETCHDIR%\%SKNAME%.ino
  echo.
  pause & exit /b 1
)

rem  Dossier de build dedie : une VARIANTE (define different) ne doit jamais
rem  reutiliser le binaire d'une autre, et upload doit televerser CE binaire.
if not "%TAG%"=="" set "TAG=-%TAG%"
set "BUILDPATH=%TEMP%\mduel-build\%SKNAME%%TAG%"
set "XPROP="
rem  La valeur DOIT rester entre guillemets : sans eux, un deuxieme -D est
rem  pris par cmd pour un argument separe et arduino-cli le refuse
rem  ("unknown shorthand flag: D").
if not "%XFLAGS%"=="" set XPROP=--build-property "build.defines=%XFLAGS%"

echo ================================================================
echo   Element : %SKNAME%
echo   Carte   : %FQBN%
if not "%XFLAGS%"=="" echo   Defines : %XFLAGS%
echo ================================================================
echo.
echo [1/3] Compilation...
"%CLI%" compile --fqbn %FQBN% %XPROP% --build-path "%BUILDPATH%" "%SKETCHDIR%"
if errorlevel 1 (
  echo.
  echo   ECHEC COMPILATION - rien n'a ete televerse.
  echo.
  pause & exit /b 1
)
echo.
echo   Compilation OK.
echo.

rem  --- Televersement (facultatif : seulement si une carte est la) -----
if "%PORT%"=="" call :detect_port
if "%PORT%"=="" (
  echo   [2/3] Aucune carte detectee : compilation seule.
  echo         Branche l'ESP puis relance, ou impose le port : %~nx0 COMx
  echo.
  pause & exit /b 0
)

echo [2/3] Carte detectee sur %PORT%.
choice /c ON /n /m "        Televerser sur %PORT% ? (O/N) "
if errorlevel 2 goto :fin
"%CLI%" upload -p %PORT% --fqbn %FQBN% --input-dir "%BUILDPATH%" "%SKETCHDIR%"
if errorlevel 1 (
  echo.
  echo   ECHEC TELEVERSEMENT ^(port occupe par un moniteur ? mauvais COM ?^).
  echo.
  pause & exit /b 1
)
echo.
echo   Televersement OK.
echo.

echo [3/3] Moniteur serie
choice /c ON /n /m "        Ouvrir le moniteur a %BAUD% bauds ? (O/N) "
if errorlevel 2 goto :fin
echo   Ctrl+C pour quitter le moniteur.
"%CLI%" monitor -p %PORT% -c baudrate=%BAUD%

:fin
echo.
pause
exit /b 0

rem  ====================================================================
rem  :detect_port  -- cherche un ESP par le VID de son pont USB-serie
rem    10C4 CP210x   1A86 CH340/CH343   0403 FTDI   303A USB natif S3   067B Prolific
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
  set /p "PORT=  Entrez le port a utiliser (ex COM5) : "
  goto :eof
)
set "PORT=%DETECT%"
echo   Port detecte : %PORT%
goto :eof
