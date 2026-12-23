@echo off
rem Cree l'environnement virtuel Python (une fois), installe les dependances, lance le serveur.
rem Cle Mistral : variable MISTRAL_API_KEY, sinon premiere ligne de cle.txt (a creer a cote de ce fichier).
rem Token : variable TOKEN, sinon token.txt (genere au premier lancement ; a recopier dans les sketchs).
cd /d "%~dp0"
chcp 65001 >nul
set PYTHONUTF8=1

if exist .venv\Scripts\python.exe goto install
set PY=
py -3 --version >nul 2>&1 && set PY=py -3
if not defined PY python --version >nul 2>&1 && set PY=python
if not defined PY goto nopython
echo Creation de l'environnement Python avec "%PY%"...
%PY% -m venv .venv || goto nopython

:install
.venv\Scripts\python -m pip install -q --disable-pip-version-check -r requirements.txt || (echo Echec de l'installation des dependances & pause & exit /b 1)

if defined MISTRAL_API_KEY goto token
set CLE=cle.txt
if not exist cle.txt set CLE=clef.txt
if not exist %CLE% (echo Cree cle.txt avec la cle Mistral sur la premiere ligne & pause & exit /b 1)
set /p MISTRAL_API_KEY=<%CLE%

:token
if not defined TOKEN (
  if not exist token.txt powershell -NoProfile -Command "[guid]::NewGuid().ToString('N')" > token.txt
  set /p TOKEN=<token.txt
)

rem Matrice branchee en USB : serie.txt contient le port (ex. COM25) ou "auto". Sans ce fichier : matrice en WiFi.
if not defined MATRICE_SERIE if exist serie.txt set /p MATRICE_SERIE=<serie.txt

echo.
echo Serveur sur le port 8080. TOKEN a mettre dans les sketchs : %TOKEN%
echo.
.venv\Scripts\python server.py
pause
exit /b

:nopython
echo.
echo Python 3 est introuvable sur cet ordinateur. Installe-le puis relance ce fichier :
echo     winget install Python.Python.3.12
echo (ou python.org : cocher "Add python.exe to PATH" pendant l'installation)
pause
exit /b 1
