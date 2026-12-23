@echo off
rem  Raccourci : compile manette_capteurs (emetteur boutons + capteurs), puis
rem  televerse apres confirmation. Le port de l'ESP est detecte automatiquement ;
rem  pour en imposer un (ex. si deux cartes sont branchees) :
rem      compiler-manette_capteurs.bat COM8
call "%~dp0compiler.bat" manette_capteurs %1
