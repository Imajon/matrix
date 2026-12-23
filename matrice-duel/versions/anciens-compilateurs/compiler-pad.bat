@echo off
rem  === ELEMENT 3/3 : le PAD (manette 4 boutons, ESP-NOW) ===
rem  Cible : ESP32 CLASSIQUE (pas S3). Sketch : ESP-matrix-T\T_manette.
rem  Diffuse les 4 boutons en broadcast (canal 1) -> lu par le jeu ET les 4 matrices.
rem  Port detecte auto ; pour l'imposer : compiler-pad.bat COM5
call "%~dp0compiler.bat" "T_manette" esp32:esp32:esp32 %1
