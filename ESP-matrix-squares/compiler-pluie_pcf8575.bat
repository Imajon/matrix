@echo off
rem  Raccourci : compile pluie_pcf8575, puis televerse apres confirmation.
rem  Port par defaut COM7 ; pour en imposer un autre :
rem      compiler-pluie_pcf8575.bat COM3
call "%~dp0compiler.bat" pluie_pcf8575 %1
