@echo off
rem  Raccourci : compile pcf_test (diagnostic du PCF8575 sans les panneaux),
rem  puis televerse apres confirmation.
rem  Port par defaut COM7 ; pour en imposer un autre :
rem      compiler-pcf_test.bat COM3
call "%~dp0compiler.bat" pcf_test %1
