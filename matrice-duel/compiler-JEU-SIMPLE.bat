@echo off
setlocal enabledelayedexpansion
cd /d "%~dp0"
title MATRICE DUEL - JEU SIMPLE (menu de jeux)
rem  ====================================================================
rem  ===  M A T R I C E   D U E L   -   J E U   S I M P L E  =============
rem  ====================================================================
rem  Le comportement historique : ecran d'attente, le bouton SELECT fait
rem  defiler les jeux, un bouton joueur lance la partie. Les 4 matrices
rem  satellites pulsent, chacune sur SON bouton.
rem
rem  Les 6 cartes de cette configuration :
rem     1 x JEU        matrice_duel      ESP32-S3  (compile PROTOCOLE_H=0)
rem     1 x PAD        T_manette         ESP32 classique
rem     4 x MATRICE    matrice_controle  ESP32-S3  (1 dalle 64x64 chacune)
rem
rem  Pour la version guidee (quiz + enigmes) : compiler-JEU-ENIGME.bat
rem
rem  Brancher les cartes UNE PAR UNE. Port detecte automatiquement ;
rem  pour l'imposer : compiler-JEU-SIMPLE.bat COM6
rem  ====================================================================
set "PORT=%~1"

:menu
cls
echo.
echo   ================================================================
echo      M A T R I C E   D U E L   -   J E U   S I M P L E
echo      menu de jeux au bouton SELECT  -  1 jeu + 1 pad + 4 matrices
echo   ================================================================
echo.
echo      --- LE JEU (deux variantes, au choix) ------------------------
echo       [1]  MENU DE JEUX      SELECT fait defiler, un joueur lance
echo       [2]  MANCHES ENCHAINEES  3 jeux a la suite, score et classement
echo.
echo      --- LE PAD ---------------------------------------------------
echo       [3]  LE PAD            T_manette           ESP32      (COM5)
echo.
echo      --- LES 4 MATRICES (une carte = un bouton) -------------------
echo       [4]  MATRICE 0         bouton J1-A   (vert)
echo       [5]  MATRICE 1         bouton J1-B   (vert)
echo       [6]  MATRICE 2         bouton J2-A   (cyan)
echo       [7]  MATRICE 3         bouton J2-B   (cyan)
echo.
echo      --- SANS CARTE -----------------------------------------------
echo       [8]  TOUT VERIFIER     compile les 4 firmwares, ne flashe rien
echo       [9]  AIDE              cablage, qui-est-qui, depannage
echo       [0]  Quitter
echo.
if defined PORT echo      Port impose : %PORT%
echo.

choice /c 1234567890 /n /m "      Votre choix : "
set "C=%errorlevel%"
if "%C%"=="1" ( call :flash "matrice_duel"     esp32:esp32:esp32s3 "-DPROTOCOLE_H=0"               "jeux"    "LE JEU - MENU"      & goto menu )
if "%C%"=="2" ( call :flash "matrice_duel"     esp32:esp32:esp32s3 "-DPROTOCOLE_H=1 -DPH_TOURNOI=1" "manches" "LE JEU - MANCHES"   & goto menu )
if "%C%"=="3" ( call :flash "T_manette"        esp32:esp32:esp32   ""                 ""     "LE PAD"     & goto menu )
if "%C%"=="4" ( call :flash "matrice_controle" esp32:esp32:esp32s3 "-DMATRIX_INDEX=0" "sat0" "MATRICE 0"  & goto menu )
if "%C%"=="5" ( call :flash "matrice_controle" esp32:esp32:esp32s3 "-DMATRIX_INDEX=1" "sat1" "MATRICE 1"  & goto menu )
if "%C%"=="6" ( call :flash "matrice_controle" esp32:esp32:esp32s3 "-DMATRIX_INDEX=2" "sat2" "MATRICE 2"  & goto menu )
if "%C%"=="7" ( call :flash "matrice_controle" esp32:esp32:esp32s3 "-DMATRIX_INDEX=3" "sat3" "MATRICE 3"  & goto menu )
if "%C%"=="8" ( call :verify & goto menu )
if "%C%"=="9" ( call :aide   & goto menu )
goto :eof

rem  ====================================================================
rem  :flash  <sketch> <fqbn> <defines> <tag> <libelle>
rem  ====================================================================
:flash
cls
echo.
echo   ----------------------------------------------------------------
echo     Branche MAINTENANT : %~5
if not "%~3"=="" echo     ^(et LUI SEUL : la detection prend la premiere carte trouvee^)
echo   ----------------------------------------------------------------
echo.
pause
call "%~dp0compiler.bat" "%~1" %~2 "%PORT%" "%~3" "%~4"
exit /b 0

rem  ====================================================================
:verify
cls
call :findcli
if not exist "%CLI%" ( echo   arduino-cli introuvable. & pause & exit /b 1 )
echo.
echo   === VERIFICATION DES 4 FIRMWARES - JEU SIMPLE ===
echo.
set "KO="
echo   [1/4] LE JEU    variante MENU DE JEUX (PROTOCOLE_H=0)
"%CLI%" compile --fqbn esp32:esp32:esp32s3 --build-property "build.defines=-DPROTOCOLE_H=0" --build-path "%TEMP%\mduel-build\matrice_duel-jeux" "matrice_duel"
if errorlevel 1 set "KO=1"
echo.
echo   [2/4] LE JEU    variante MANCHES ENCHAINEES (PH_TOURNOI=1)
"%CLI%" compile --fqbn esp32:esp32:esp32s3 --build-property "build.defines=-DPROTOCOLE_H=1 -DPH_TOURNOI=1" --build-path "%TEMP%\mduel-build\matrice_duel-manches" "matrice_duel"
if errorlevel 1 set "KO=1"
echo.
echo   [3/4] LE PAD    (T_manette)
"%CLI%" compile --fqbn esp32:esp32:esp32 --build-path "%TEMP%\mduel-build\T_manette" "T_manette"
if errorlevel 1 set "KO=1"
echo.
echo   [4/4] MATRICE   (matrice_controle, MATRIX_INDEX=0)
"%CLI%" compile --fqbn esp32:esp32:esp32s3 --build-property "build.defines=-DMATRIX_INDEX=0" --build-path "%TEMP%\mduel-build\matrice_controle-sat0" "matrice_controle"
if errorlevel 1 set "KO=1"
echo.
if defined KO ( echo   ^>^>^> AU MOINS UN FIRMWARE NE COMPILE PAS. Rien a flasher.
) else (        echo   ^>^>^> LES 4 FIRMWARES COMPILENT. Configuration prete a flasher. )
echo.
pause
exit /b 0

rem  ====================================================================
:aide
cls
echo.
echo   ================================================================
echo      JEU SIMPLE - rappel de montage
echo   ================================================================
echo.
echo   DEUX VARIANTES DU MEME SKETCH
echo      [1] MENU DE JEUX : ecran d'attente, SELECT fait defiler les jeux,
echo          un bouton JOUEUR lance la partie. Pas de score conserve.
echo      [2] MANCHES ENCHAINEES : les joueurs choisissent un nom de code,
echo          enchainent 3 jeux tires au sort, et terminent sur un score
echo          final et le CLASSEMENT (garde en NVS, survit aux coupures).
echo          Vider le classement : SELECT maintenu 5 s depuis la veille.
echo      Jeux du cycle : DUEL, PONG, TRON, CIRCUIT, LETTRES, OISEAU,
echo      PLATEFORME, INVADERS.
echo.
echo   CABLAGE DU PAD (T_manette, ESP32 classique)
echo      GPIO27 = J1-A (bit0)    GPIO14 = J1-B (bit1)
echo      GPIO25 = J2-A (bit2)    GPIO32 = J2-B (bit3)
echo      GPIO26 = SELECT (bit4)  GPIO13 = data des 3 NeoPixels
echo.
echo   LES 4 MATRICES NE SONT PAS INTERCHANGEABLES
echo      Chacune est flashee avec son MATRIX_INDEX et ne reagit qu'a SON
echo      bouton : 0=J1-A  1=J1-B  2=J2-A  3=J2-B.
echo      Si deux cartes pulsent ensemble, elles ont le meme index :
echo      reflasher celle qui doit changer.
echo.
echo   TAILLE DU MUR
echo      PANEL_CHAIN dans matrice_duel.ino : 2 = 128x64, 3 = 192x64.
echo      A verifier AVANT de flasher, ca change la geometrie des jeux.
echo.
echo   SI RIEN NE REPOND AU PAD
echo      Meme RADIO_CHANNEL (1) dans les 3 sketches, et pad alimente.
echo.
pause
exit /b 0

rem  ====================================================================
:findcli
set "CLI=%ProgramFiles%\Arduino IDE\resources\app\lib\backend\resources\arduino-cli.exe"
if not exist "%CLI%" set "CLI=%LOCALAPPDATA%\Programs\Arduino IDE\resources\app\lib\backend\resources\arduino-cli.exe"
if not exist "%CLI%" for %%I in (arduino-cli.exe) do set "CLI=%%~$PATH:I"
exit /b 0
