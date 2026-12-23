@echo off
setlocal enabledelayedexpansion
cd /d "%~dp0"
title MATRICE DUEL - JEU ENIGME (Protocole H)
rem  ====================================================================
rem  ===  M A T R I C E   D U E L   -   J E U   E N I G M E  =============
rem  ====================================================================
rem  L'experience guidee "Preuve d'humanite" : la machine mene les deux
rem  joueurs de bout en bout (CAPTCHA absurde, tests moteurs, declaration
rem  sur l'honneur, enigme finale, certificat, LISTE DE SURVEILLANCE).
rem  Script complet : SCENARIO-A-PROTOCOLE-H.md   Code : protocole_h.h
rem
rem  Les 6 cartes de cette configuration :
rem     1 x JEU        matrice_duel      ESP32-S3  (compile PROTOCOLE_H=1)
rem     1 x PAD        T_manette         ESP32 classique
rem     4 x ENIGME     matrice_controle  ESP32-S3  (les 4 cartes-reponses)
rem
rem  >>> LES 4 ENIGMES NE SONT PAS INTERCHANGEABLES <<<
rem  Chacune porte un MATRIX_INDEX (0..3) qui la relie a SON bouton et a
rem  SA reponse. Se tromper = les reponses s'affichent au mauvais endroit.
rem
rem  Pour la version historique (menu de jeux) : compiler-JEU-SIMPLE.bat
rem
rem  Brancher les cartes UNE PAR UNE. Port detecte automatiquement ;
rem  pour l'imposer : compiler-JEU-ENIGME.bat COM6
rem  ====================================================================
set "PORT=%~1"

:menu
cls
echo.
echo   ================================================================
echo      M A T R I C E   D U E L   -   J E U   E N I G M E
echo      Protocole H  -  1 jeu + 1 pad + 4 enigmes
echo   ================================================================
echo.
echo      --- LE JEU ---------------------------------------------------
echo       [1]  LE JEU            matrice_duel        ESP32-S3   (COM6)
echo            compile avec PROTOCOLE_H=1 : experience guidee
echo.
echo      --- LE PAD ---------------------------------------------------
echo       [2]  LE PAD            T_manette           ESP32      (COM5)
echo.
echo      --- LES 4 ENIGMES (une carte = une reponse) ------------------
echo       [3]  ENIGME 0          reponse 1 - bouton J1-A   (vert)
echo       [4]  ENIGME 1          reponse 2 - bouton J1-B   (vert)
echo       [5]  ENIGME 2          reponse 3 - bouton J2-A   (cyan)
echo       [6]  ENIGME 3          reponse 4 - bouton J2-B   (cyan)
echo.
echo      --- SANS CARTE -----------------------------------------------
echo       [7]  TOUT VERIFIER     compile les 3 firmwares, ne flashe rien
echo       [8]  AIDE              cablage, gestes de soiree, depannage
echo       [0]  Quitter
echo.
if defined PORT echo      Port impose : %PORT%
echo.

choice /c 123456780 /n /m "      Votre choix : "
set "C=%errorlevel%"
if "%C%"=="1" ( call :flash "matrice_duel"     esp32:esp32:esp32s3 "-DPROTOCOLE_H=1"  "enigme" "LE JEU"    & goto menu )
if "%C%"=="2" ( call :flash "T_manette"        esp32:esp32:esp32   ""                 ""       "LE PAD"    & goto menu )
if "%C%"=="3" ( call :flash "matrice_controle" esp32:esp32:esp32s3 "-DMATRIX_INDEX=0" "sat0"   "ENIGME 0"  & goto menu )
if "%C%"=="4" ( call :flash "matrice_controle" esp32:esp32:esp32s3 "-DMATRIX_INDEX=1" "sat1"   "ENIGME 1"  & goto menu )
if "%C%"=="5" ( call :flash "matrice_controle" esp32:esp32:esp32s3 "-DMATRIX_INDEX=2" "sat2"   "ENIGME 2"  & goto menu )
if "%C%"=="6" ( call :flash "matrice_controle" esp32:esp32:esp32s3 "-DMATRIX_INDEX=3" "sat3"   "ENIGME 3"  & goto menu )
if "%C%"=="7" ( call :verify & goto menu )
if "%C%"=="8" ( call :aide   & goto menu )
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
echo   === VERIFICATION DES 3 FIRMWARES - JEU ENIGME ===
echo.
set "KO="
echo   [1/3] LE JEU    (matrice_duel + protocole_h.h, PROTOCOLE_H=1)
"%CLI%" compile --fqbn esp32:esp32:esp32s3 --build-property "build.defines=-DPROTOCOLE_H=1" --build-path "%TEMP%\mduel-build\matrice_duel-enigme" "matrice_duel"
if errorlevel 1 set "KO=1"
echo.
echo   [2/3] LE PAD    (T_manette)
"%CLI%" compile --fqbn esp32:esp32:esp32 --build-path "%TEMP%\mduel-build\T_manette" "T_manette"
if errorlevel 1 set "KO=1"
echo.
echo   [3/3] ENIGME    (matrice_controle, MATRIX_INDEX=0)
"%CLI%" compile --fqbn esp32:esp32:esp32s3 --build-property "build.defines=-DMATRIX_INDEX=0" --build-path "%TEMP%\mduel-build\matrice_controle-sat0" "matrice_controle"
if errorlevel 1 set "KO=1"
echo.
if defined KO ( echo   ^>^>^> AU MOINS UN FIRMWARE NE COMPILE PAS. Rien a flasher.
) else (        echo   ^>^>^> LES 3 FIRMWARES COMPILENT. Configuration prete a flasher. )
echo.
pause
exit /b 0

rem  ====================================================================
:aide
cls
echo.
echo   ================================================================
echo      JEU ENIGME - Protocole H : montage et gestes de soiree
echo   ================================================================
echo.
echo   LE DEROULE (environ 4 min par binome)
echo      VEILLE - ENROLEMENT - CAPTCHA - TEST MOTEUR - DECLARATION
echo      - TEST MOTEUR - ENIGME - VERDICT - CLASSEMENT
echo      Plus de menu : la machine choisit tout.
echo.
echo   CABLAGE DU PAD (T_manette, ESP32 classique)
echo      GPIO27 = J1-A (bit0)    GPIO14 = J1-B (bit1)
echo      GPIO25 = J2-A (bit2)    GPIO32 = J2-B (bit3)
echo      GPIO26 = SELECT (bit4)  GPIO13 = data des 3 NeoPixels
echo.
echo   QUI EST QUI
echo      L'ENIGME n repond au bouton bit n et affiche la reponse n :
echo         enigme0 = J1-A   enigme1 = J1-B   enigme2 = J2-A   enigme3 = J2-B
echo      Question a 4 choix : chaque joueur n'atteint que SES 2 reponses.
echo      Question A/B       : J1 bit0=A bit1=B   -   J2 bit2=A bit3=B.
echo      SELECT pendant une question = "JE REFUSE DE REPONDRE" (-50 pts).
echo.
echo   AVANT L'OUVERTURE DES PORTES
echo      Pour effacer les scores de test : depuis l'ecran de VEILLE du jeu,
echo      MAINTENIR SELECT 5 SECONDES. Une jauge rouge se remplit, puis
echo      "LISTE DE SURVEILLANCE VIDEE" s'affiche. Pas besoin de reflasher.
echo      Le classement survit aux coupures de courant (stocke en NVS).
echo.
echo   SI UNE ENIGME N'AFFICHE PAS DE TEXTE
echo      Elle repasse a ses effets d'origine 2,5 s apres la derniere trame :
echo      si elle fait des vagues au lieu d'afficher du texte, c'est qu'elle
echo      ne recoit pas le jeu (verifier RADIO_CHANNEL 1 partout).
echo      Les 4 reponses restent lisibles SUR LE MUR : la soiree tient meme
echo      avec zero enigme branchee.
echo.
echo   SI LE JEU REPART EN MENU DE JEUX
echo      Il a ete flashe par compiler-JEU-SIMPLE.bat. Reflasher en [1] ici.
echo.
pause
exit /b 0

rem  ====================================================================
:findcli
set "CLI=%ProgramFiles%\Arduino IDE\resources\app\lib\backend\resources\arduino-cli.exe"
if not exist "%CLI%" set "CLI=%LOCALAPPDATA%\Programs\Arduino IDE\resources\app\lib\backend\resources\arduino-cli.exe"
if not exist "%CLI%" for %%I in (arduino-cli.exe) do set "CLI=%%~$PATH:I"
exit /b 0
