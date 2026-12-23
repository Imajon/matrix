@echo off
setlocal
cd /d "%~dp0"
rem  Compile (et televerse si une carte est la) la dalle AUTONOME RFID+CIRCUIT.
rem  ESP32-S3 + Seengreat, PN532 I2C (SDA=11/SCL=13), curseur HuskyLens via ESP-NOW.
rem  Usage : compiler-matrice_rfid_circuit.bat [COMx]
call "%~dp0compiler.bat" "matrice_rfid_circuit" esp32:esp32:esp32s3 "%~1" "" "rfidcirc"
