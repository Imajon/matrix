@echo off
rem  Raccourci : compile matrice_effets (recepteur HUB75), puis televerse apres
rem  confirmation. Le port de l'ESP est detecte automatiquement ; pour en imposer
rem  un (ex. si deux cartes sont branchees) :
rem      compiler-matrice_effets.bat COM3
call "%~dp0compiler.bat" matrice_effets %1
