@echo off
REM Compile le lecteur video pour ESP32-S3 (panneau HUB75 64x64)
set "CLI=C:\Program Files\Arduino IDE\resources\app\lib\backend\resources\arduino-cli.exe"
set "SKETCH=%~dp0video_player_64x64"
"%CLI%" compile --fqbn esp32:esp32:esp32s3 "%SKETCH%"
pause
