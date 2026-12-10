@echo off
rem Program bitstream + app to Zybo over JTAG and run. Log: logs\run.log
setlocal
cd /d "%~dp0"
if "%XILINX_ROOT%"=="" set XILINX_ROOT=C:\Xilinx
set XSCT=
for /d %%D in ("%XILINX_ROOT%\Vitis\20*") do if exist "%%D\bin\xsct.bat" set XSCT=%%D\bin\xsct.bat
if "%XSCT%"=="" ( echo [RUN][ERR] Vitis xsct not found under %XILINX_ROOT%\Vitis & pause & exit /b 1 )
if not exist logs mkdir logs
call "%XSCT%" sw\run.tcl > logs\run.log 2>&1
type logs\run.log | findstr /i "P3_RUN error"
echo.
echo Now open the serial terminal: Zybo COM port, 115200 (PuTTY / Tera Term / Vitis terminal)
pause
