@echo off
setlocal
cd /d "%~dp0"
rem  Jeu de TIMING : badge = depart, re-badge = arret. ESP32-S3 Seengreat v2 + PN532 (11/13).
rem  Usage : compiler-matrice_timing.bat [COMx]
call "%~dp0compiler.bat" "matrice_timing" esp32:esp32:esp32s3 "%~1" "" "timing"
