@echo off
rem  Raccourci : compile sd_test (test du lecteur SD), puis televerse apres confirmation.
rem  Port par defaut COM21 ; autre port : compiler-sd_test.bat COM6
call "%~dp0compiler.bat" sd_test %1
