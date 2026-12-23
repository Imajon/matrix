@echo off
rem  Raccourci : compile test_controleur (test boutons/pot/capteurs de la manette,
rem  SANS radio ni matrice - ESP32 classique), puis televerse apres confirmation.
rem  Port de l'ESP detecte automatiquement ; pour en imposer un :
rem      compiler-test_controleur.bat COM8
call "%~dp0compiler.bat" test_controleur %1
