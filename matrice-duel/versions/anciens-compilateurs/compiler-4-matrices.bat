@echo off
rem  === ELEMENT 2/3 : les 4 MATRICES INDEPENDANTES (controle / pulsation) ===
rem  Cible : ESP32-S3 + Seengreat, 1 dalle 64x64 chacune. MEME binaire pour les
rem  4 cartes (dephasage auto par MAC). Sketch : ESP-matrix-controle\matrice_controle.
rem  Brancher les cartes UNE PAR UNE. Port detecte auto ; imposer : compiler-4-matrices.bat COM7
call "%~dp0compiler.bat" "matrice_controle" esp32:esp32:esp32s3 %1
