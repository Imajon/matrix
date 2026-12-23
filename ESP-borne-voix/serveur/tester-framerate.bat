@echo off
rem Mesure le framerate maximal du Pi vers la matrice (environ 1 min 30). Arrete la borne pendant le test puis la relance.
set PI=fablab@192.168.1.25
set DEST=/home/fablab/borne-voix

scp "%~dp0tester-framerate.py" %PI%:%DEST%/
if errorlevel 1 (echo ECHEC de la copie & pause & exit /b 1)
echo Mot de passe du Pi demande pour arreter puis relancer la borne.
ssh -t %PI% "sudo sh -c 'trap : INT; systemctl stop borne-voix; cd %DEST%; sudo -u fablab .venv/bin/python tester-framerate.py; systemctl start borne-voix; echo; echo Borne relancee : $(systemctl is-active borne-voix)'"
pause
