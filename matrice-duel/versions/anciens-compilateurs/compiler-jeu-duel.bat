@echo off
rem  === ELEMENT 1/3 : la MATRICE DE JEU (duel multi-jeux) ===
rem  Cible : ESP32-S3 + adaptateur Seengreat, HUB75 (double 128x64 par defaut ;
rem  passer PANEL_CHAIN a 3 dans le .ino pour la version triple 192x64).
rem  Port detecte automatiquement ; pour l'imposer : compiler-jeu-duel.bat COM6
call "%~dp0compiler.bat" "matrice_duel" esp32:esp32:esp32s3 %1
