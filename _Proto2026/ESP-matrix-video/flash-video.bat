@echo off
REM Reflashe une video DEJA convertie, sans reconversion.
REM Usage :  flash-video.bat <nom> [COMxx]
REM Exemple : flash-video.bat Space1 COM21
setlocal
set "CLI=C:\Program Files\Arduino IDE\resources\app\lib\backend\resources\arduino-cli.exe"
set "ROOT=%~dp0"
set "NAME=%~1"
set "PORT=%~2"
if "%NAME%"=="" (
  echo Videos disponibles :
  dir /b "%ROOT%bibliotheque\*.h" 2>nul
  echo.
  echo Usage : flash-video.bat ^<nom^> [COMxx]
  goto :eof
)
if "%PORT%"=="" set "PORT=COM21"
set "SRC=%ROOT%bibliotheque\%NAME%.h"
if not exist "%SRC%" (
  echo ERREUR : %SRC% introuvable.
  echo Videos disponibles :
  dir /b "%ROOT%bibliotheque\*.h" 2>nul
  goto :eof
)
copy /Y "%SRC%" "%ROOT%video_player_64x64\video_frames.h" >nul
echo Video active : %NAME%   ->   flash sur %PORT%
"%CLI%" compile --fqbn "esp32:esp32:esp32s3:PartitionScheme=huge_app" -u -p %PORT% "%ROOT%video_player_64x64"
endlocal
pause
