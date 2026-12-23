@echo off
rem  Raccourci : compile signal_128x64, puis televerse apres confirmation.
rem  Port par defaut COM7 ; pour en imposer un autre :
rem      compiler-signal_128x64.bat COM3
call "%~dp0compiler.bat" signal_128x64 %1
