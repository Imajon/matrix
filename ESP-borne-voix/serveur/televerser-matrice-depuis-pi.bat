@echo off
rem Televerse le firmware de la matrice (matrice-firmware.bin) depuis le Pi : la matrice doit etre branchee en USB sur le Pi.
rem Copie le firmware + flasher-matrice.sh sur le Pi, qui arrete le service borne-voix (il tient le port USB), flashe avec esptool, relance le service.
rem Usage : televerser-matrice-depuis-pi.bat [port]   (par defaut esptool detecte le port tout seul, ex. /dev/ttyACM0)
set PI=fablab@192.168.1.25

scp "%~dp0matrice-firmware.bin" "%~dp0flasher-matrice.sh" %PI%:/tmp/
if errorlevel 1 (echo ECHEC de la copie & pause & exit /b 1)
ssh -t %PI% "sed -i 's/\r$//' /tmp/flasher-matrice.sh; sh /tmp/flasher-matrice.sh %~1"
echo.
pause
