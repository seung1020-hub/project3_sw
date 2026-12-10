@echo off
rem Upload a prebuilt .hex to an Arduino Uno without compiling.
rem Usage:  upload_uno.bat ground COM7      (board = eps / ground / testbed)
rem Needs Arduino IDE installed once (uses its avrdude). Close Serial Monitor first.
setlocal enabledelayedexpansion
cd /d "%~dp0"
if "%~2"=="" ( echo usage: upload_uno.bat ^<eps^|ground^|testbed^> ^<COMx^> & pause & exit /b 1 )
set HEX=uno_%~1.hex
if not exist "%HEX%" ( echo [UPLOAD][ERR] %HEX% not found & pause & exit /b 1 )
set AVRDUDE=
set CONF=
for /r "%LOCALAPPDATA%\Arduino15\packages\arduino\tools\avrdude" %%F in (avrdude.exe) do if exist "%%F" set AVRDUDE=%%F
for /r "%LOCALAPPDATA%\Arduino15\packages\arduino\tools\avrdude" %%F in (avrdude.conf) do if exist "%%F" set CONF=%%F
if "%AVRDUDE%"=="" ( echo [UPLOAD][ERR] avrdude not found. Install Arduino IDE and the "Arduino AVR Boards" core once. & pause & exit /b 1 )
echo [UPLOAD] %HEX% -^> %~2
"%AVRDUDE%" -C "%CONF%" -p atmega328p -c arduino -P %~2 -b 115200 -D -U flash:w:%HEX%:i
if errorlevel 1 ( echo [UPLOAD][ERR] failed: wrong COM port? Serial Monitor open? D0/D1 wires connected? & pause & exit /b 1 )
echo [UPLOAD] OK
pause
