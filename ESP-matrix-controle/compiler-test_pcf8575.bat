@echo off
rem  Raccourci : compile test_pcf8575 (test autonome du module PCF8575 en I2C,
rem  SANS radio ni effet - ESP32 classique), puis televerse apres confirmation.
rem  Port de l'ESP detecte automatiquement ; pour en imposer un :
rem      compiler-test_pcf8575.bat COM8
call "%~dp0compiler.bat" test_pcf8575 %1
