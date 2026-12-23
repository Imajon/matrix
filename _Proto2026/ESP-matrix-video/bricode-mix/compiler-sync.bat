@echo off
REM Compile bricode_sync puis flashe TOUTES les consoles ESP32-C3 branchees (firmware + videos).
set "CLI=C:\Program Files\Arduino IDE\resources\app\lib\backend\resources\arduino-cli.exe"
set "ARDUINO_DIRECTORIES_USER=%~dp0..\..\c3-tft-meatboy\libs"
cd /d "%~dp0"
"%CLI%" compile --libraries "%USERPROFILE%\Documents\Arduino\libraries" --fqbn esp32:esp32:esp32c3:CDCOnBoot=cdc bricode_sync || (pause & exit /b 1)
python flasher-toutes.py
pause
