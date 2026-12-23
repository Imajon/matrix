@echo off
rem  Raccourci : compile pluie_ultrason (matrice + HC-SR04 sur 38/39), puis televerse apres confirmation.
rem  Port par defaut COM21 ; autre port : compiler-pluie_ultrason.bat COM6
call "%~dp0compiler.bat" pluie_ultrason %1
