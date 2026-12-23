@echo off
REM Compile (MSVC) et lance le mix video Bricode : mix.exe [dossier] [sortie.mp4] [secondes] [bpm]
call "C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat" >nul
cd /d "%~dp0"
cl /nologo /O2 /W3 mix.c /Fe:mix.exe || exit /b 1
.\mix.exe ..\Video64x64 bricode-mix.mp4 20 120
