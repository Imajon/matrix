@echo off
rem Envoie server.py, runner.py, overlay.py et encodeur.py sur le Pi, relance le service, puis affiche le journal (Ctrl+C pour quitter).
rem jeu.py n'est PAS copie : le jeu en cours sur le Pi reste intact.
set PI=fablab@192.168.1.25
set DEST=/home/fablab/borne-voix/

scp "%~dp0server.py" "%~dp0runner.py" "%~dp0overlay.py" "%~dp0encodeur.py" "%~dp0notice.txt" %PI%:%DEST%
if errorlevel 1 (echo ECHEC de la copie & pause & exit /b 1)
ssh %PI% "sudo systemctl restart borne-voix"
if errorlevel 1 (echo ECHEC du redemarrage & pause & exit /b 1)
echo.
echo Mis a jour. Journal du serveur :
ssh %PI% "tail -n 30 -f %DEST%serveur.log"
pause
