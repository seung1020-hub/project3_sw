@echo off
rem Write BOOT.BIN to the Zybo QSPI flash so it boots by itself (power bank, no PC).
rem Before: Zybo PROG/UART USB on this PC, JP5 = JTAG, power off -> on.
rem After : JP5 = QSPI, power off -> on.   Needs Vitis (program_flash).
rem Uses out\sd\BOOT.BIN (make_sd.bat) if it exists, otherwise ..\prebuilt\zybo\sd\BOOT.BIN
setlocal
cd /d "%~dp0"
if "%XILINX_ROOT%"=="" set XILINX_ROOT=C:\Xilinx
set PF=
for /d %%D in ("%XILINX_ROOT%\Vitis\20*") do if exist "%%D\bin\program_flash.bat" set PF=%%D\bin\program_flash.bat
if "%PF%"=="" ( echo [QSPI][ERR] program_flash not found under %XILINX_ROOT%\Vitis & pause & exit /b 1 )
set BIN=out\sd\BOOT.BIN
if not exist "%BIN%" set BIN=..\prebuilt\zybo\sd\BOOT.BIN
set FSBL=out\sd\fsbl.elf
if not exist "%FSBL%" set FSBL=..\prebuilt\zybo\fsbl.elf
echo [QSPI] image: %BIN%
echo [QSPI] check: Zybo USB on this PC, JP5 = JTAG, power was turned off and on after moving JP5
if not exist logs mkdir logs
call "%PF%" -f "%BIN%" -offset 0 -flash_type qspi-x4-single -fsbl "%FSBL%" -verify > logs\flash_qspi.log 2>&1
findstr /c:"Verify Operation successful" logs\flash_qspi.log >nul
if errorlevel 1 (
  echo [QSPI][ERR] failed - see zybo\logs\flash_qspi.log
  findstr /i "error boot mode" logs\flash_qspi.log
  echo   "current boot mode is QSPI" = move JP5 to JTAG and turn power off/on first
  pause & exit /b 1
)
echo [QSPI] OK (verified). Now: JP5 = QSPI, power off -> on. Check the boot banner date in the log monitor.
pause
