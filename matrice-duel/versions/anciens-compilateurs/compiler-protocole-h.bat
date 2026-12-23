@echo off
setlocal enabledelayedexpansion
cd /d "%~dp0"
title PROTOCOLE H - installation complete
rem  ====================================================================
rem  === SCENARIO A : "PREUVE D'HUMANITE" (PROTOCOLE H) =================
rem  ====================================================================
rem  Flashe les 6 cartes de l'experience guidee, dans l'ordre.
rem  Script : SCENARIO-A-PROTOCOLE-H.md   Code : matrice_duel\protocole_h.h
rem
rem    1 x MUR DE JEU     matrice_duel      ESP32-S3  (3 dalles, 192x64)
rem    4 x SATELLITE      matrice_controle  ESP32-S3  (1 dalle 64x64 chacun)
rem    1 x PAD            T_manette         ESP32 classique
rem
rem  >>> LES 4 SATELLITES NE SONT PAS INTERCHANGEABLES <<<
rem  Chacun porte un MATRIX_INDEX different (0..3) qui le relie a SON bouton
rem  et a SA reponse. Se tromper = les reponses s'affichent au mauvais endroit.
rem
rem  Brancher les cartes UNE PAR UNE. Port detecte automatiquement ;
rem  pour l'imposer : compiler-protocole-h.bat COM6
rem  ====================================================================
set "PORT=%~1"

:menu
cls
echo.
echo   ================================================================
echo      P R O T O C O L E   H   -   Preuve d'humanite
echo      installation complete : 1 mur + 4 satellites + 1 pad
echo   ================================================================
echo.

rem  --- Garde-fou : le protocole doit etre ACTIF dans le firmware du mur ---
set "PHON="
findstr /c:"#define PROTOCOLE_H 1" "matrice_duel\matrice_duel.ino" >nul 2>&1 && set "PHON=1"
if defined PHON (
  echo      [OK]  PROTOCOLE_H = 1 dans matrice_duel.ino - experience guidee
) else (
  echo      [!!]  PROTOCOLE_H = 0 dans matrice_duel.ino
  echo            Le mur repartira en MENU DE JEUX, pas en experience guidee.
  echo            Passer la ligne "#define PROTOCOLE_H" a 1 avant de flasher.
)
echo.
echo      --- LE MUR ---------------------------------------------------
echo       [1]  MUR DE JEU        matrice_duel        ESP32-S3   (COM6)
echo.
echo      --- LES 4 SATELLITES (un MATRIX_INDEX par carte) -------------
echo       [2]  SATELLITE 0       reponse 1 - bouton J1-A   (vert)
echo       [3]  SATELLITE 1       reponse 2 - bouton J1-B   (vert)
echo       [4]  SATELLITE 2       reponse 3 - bouton J2-A   (cyan)
echo       [5]  SATELLITE 3       reponse 4 - bouton J2-B   (cyan)
echo.
echo      --- LE PAD ---------------------------------------------------
echo       [6]  PAD / MANETTE     T_manette           ESP32      (COM5)
echo.
echo      --- SANS CARTE -----------------------------------------------
echo       [7]  TOUT VERIFIER     compile les 3 firmwares, ne flashe rien
echo       [8]  AIDE / rappel du cablage et des gestes
echo       [0]  Quitter
echo.
if defined PORT echo      Port impose : %PORT%
echo.

choice /c 123456780 /n /m "      Votre choix : "
set "C=%errorlevel%"
if "%C%"=="1" ( call :flash "matrice_duel"     esp32:esp32:esp32s3 ""                  ""     & goto menu )
if "%C%"=="2" ( call :flash "matrice_controle" esp32:esp32:esp32s3 "-DMATRIX_INDEX=0"  "sat0" & goto menu )
if "%C%"=="3" ( call :flash "matrice_controle" esp32:esp32:esp32s3 "-DMATRIX_INDEX=1"  "sat1" & goto menu )
if "%C%"=="4" ( call :flash "matrice_controle" esp32:esp32:esp32s3 "-DMATRIX_INDEX=2"  "sat2" & goto menu )
if "%C%"=="5" ( call :flash "matrice_controle" esp32:esp32:esp32s3 "-DMATRIX_INDEX=3"  "sat3" & goto menu )
if "%C%"=="6" ( call :flash "T_manette"        esp32:esp32:esp32   ""                  ""     & goto menu )
if "%C%"=="7" ( call :verify & goto menu )
if "%C%"=="8" ( call :aide   & goto menu )
goto :eof

rem  ====================================================================
rem  :flash  <sketch> <fqbn> <defines> <tag>
rem  ====================================================================
:flash
cls
echo.
echo   ----------------------------------------------------------------
if not "%~3"=="" (
  echo     Branche MAINTENANT le satellite qui portera %~3
  echo     ^(et LUI SEUL : la detection prend la premiere carte trouvee^)
) else (
  echo     Branche MAINTENANT la carte : %~1
)
echo   ----------------------------------------------------------------
echo.
pause
call "%~dp0compiler.bat" "%~1" %~2 "%PORT%" "%~3" "%~4"
exit /b 0

rem  ====================================================================
rem  :verify -- compile les 3 firmwares, aucune carte requise
rem  ====================================================================
:verify
cls
set "CLI=%ProgramFiles%\Arduino IDE\resources\app\lib\backend\resources\arduino-cli.exe"
if not exist "%CLI%" set "CLI=%LOCALAPPDATA%\Programs\Arduino IDE\resources\app\lib\backend\resources\arduino-cli.exe"
if not exist "%CLI%" for %%I in (arduino-cli.exe) do set "CLI=%%~$PATH:I"
if not exist "%CLI%" ( echo   arduino-cli introuvable. & pause & exit /b 1 )

echo.
echo   === VERIFICATION DES 3 FIRMWARES DU PROTOCOLE H ===
echo.
set "KO="

echo   [1/3] MUR DE JEU  (matrice_duel + protocole_h.h)
"%CLI%" compile --fqbn esp32:esp32:esp32s3 --build-path "%TEMP%\mduel-build\matrice_duel" "matrice_duel"
if errorlevel 1 set "KO=1"
echo.
echo   [2/3] SATELLITE   (matrice_controle, MATRIX_INDEX=0)
"%CLI%" compile --fqbn esp32:esp32:esp32s3 --build-property compile.cpp.extra_flags=-DMATRIX_INDEX=0 --build-path "%TEMP%\mduel-build\matrice_controle-sat0" "matrice_controle"
if errorlevel 1 set "KO=1"
echo.
echo   [3/3] PAD         (T_manette)
"%CLI%" compile --fqbn esp32:esp32:esp32 --build-path "%TEMP%\mduel-build\T_manette" "T_manette"
if errorlevel 1 set "KO=1"

echo.
if defined KO (
  echo   ^>^>^> AU MOINS UN FIRMWARE NE COMPILE PAS. Rien a flasher.
) else (
  echo   ^>^>^> LES 3 FIRMWARES COMPILENT. L'installation est prete a etre flashee.
)
echo.
pause
exit /b 0

rem  ====================================================================
:aide
cls
echo.
echo   ================================================================
echo      PROTOCOLE H - rappel de montage et gestes utiles
echo   ================================================================
echo.
echo   CABLAGE DU PAD (T_manette, ESP32 classique)
echo      GPIO27 = J1-A (bit0)    GPIO14 = J1-B (bit1)
echo      GPIO25 = J2-A (bit2)    GPIO32 = J2-B (bit3)
echo      GPIO26 = SELECT (bit4)  GPIO13 = data des 3 NeoPixels
echo.
echo   QUI EST QUI
echo      Le SATELLITE n repond au bouton bit n et affiche la reponse n.
echo         sat0 = J1-A    sat1 = J1-B    sat2 = J2-A    sat3 = J2-B
echo      Question a 4 choix : chaque joueur n'atteint que SES 2 reponses.
echo      Question A/B       : J1 bit0=A bit1=B   J2 bit2=A bit3=B.
echo      SELECT pendant une question = "JE REFUSE DE REPONDRE" (-50 pts).
echo.
echo   AVANT L'OUVERTURE DES PORTES
echo      Pour effacer les scores de test : depuis l'ecran de VEILLE du mur,
echo      MAINTENIR SELECT 5 SECONDES. Une jauge rouge se remplit, puis
echo      "LISTE DE SURVEILLANCE VIDEE" s'affiche. Pas besoin de reflasher.
echo      Le classement survit aux coupures de courant (stocke en NVS).
echo.
echo   SI UN SATELLITE NE REPOND PAS
echo      - meme canal radio partout (RADIO_CHANNEL 1)
echo      - il repasse a ses effets d'origine 2,5 s apres la derniere trame :
echo        s'il fait des vagues au lieu d'afficher du texte, c'est qu'il ne
echo        recoit pas le mur.
echo      - les 4 reponses restent lisibles SUR LE MUR : la soiree tient
echo        meme avec zero satellite.
echo.
echo   SI LE MUR REPART EN MENU DE JEUX
echo      "#define PROTOCOLE_H 1" en tete de matrice_duel\matrice_duel.ino.
echo.
pause
exit /b 0
