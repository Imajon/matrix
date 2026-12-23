@echo off
rem  Raccourci : compile nunchuk_emetteur, puis televerse apres confirmation.
rem  ATTENTION : c'est la DEUXIEME carte (celle du Nunchuk), donc PAS COM7.
rem  Indiquer son port :
rem      compiler-nunchuk_emetteur.bat COM8
call "%~dp0compiler.bat" nunchuk_emetteur %1
