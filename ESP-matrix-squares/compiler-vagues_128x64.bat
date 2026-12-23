@echo off
rem  Raccourci : compile vagues_128x64, puis televerse apres confirmation.
rem  Port par defaut COM7 ; pour en imposer un autre :
rem      compiler-vagues_128x64.bat COM3
call "%~dp0compiler.bat" vagues_128x64 %1
