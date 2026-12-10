@echo off
rem ============================================================
rem  Zybo auto build: Vivado (hardware) -> Vitis (software)
rem  Output: out\p3_zybo.bit / p3_zybo.xsa / p3_zybo.elf / ps7_init.tcl
rem  Logs  : logs\vivado.log, logs\vitis.log  (give these to AI if it fails)
rem  If Xilinx is not in C:\Xilinx :  set XILINX_ROOT=D:\Xilinx  then run
rem  build.bat sw  -> software only (skip Vivado)
rem ============================================================
setlocal enabledelayedexpansion
cd /d "%~dp0"
if "%XILINX_ROOT%"=="" set XILINX_ROOT=C:\Xilinx
set VIVADO=
set XSCT=
for /d %%D in ("%XILINX_ROOT%\Vivado\20*") do if exist "%%D\bin\vivado.bat" set VIVADO=%%D\bin\vivado.bat
for /d %%D in ("%XILINX_ROOT%\Vitis\20*") do if exist "%%D\bin\xsct.bat" set XSCT=%%D\bin\xsct.bat
if "%VIVADO%"=="" ( echo [BUILD][ERR] Vivado not found under %XILINX_ROOT%\Vivado  ^(set XILINX_ROOT^) & pause & exit /b 1 )
if "%XSCT%"=="" ( echo [BUILD][ERR] Vitis xsct not found under %XILINX_ROOT%\Vitis & pause & exit /b 1 )
echo [BUILD] Vivado = %VIVADO%
echo [BUILD] xsct   = %XSCT%
if not exist logs mkdir logs
if not exist out mkdir out

if /i "%1"=="sw" goto SW
echo [BUILD] 1/2 hardware (Vivado, 10~20 min)...
call "%VIVADO%" -mode batch -source hw\build_hw.tcl -log logs\vivado.log -journal logs\vivado.jou -notrace
if errorlevel 1 ( echo [BUILD][ERR] Vivado failed. See logs\vivado.log  ^(search P3_HW_ERROR / ERROR:^) & pause & exit /b 1 )
if not exist out\p3_zybo.xsa ( echo [BUILD][ERR] no XSA produced. See logs\vivado.log & pause & exit /b 1 )

:SW
echo [BUILD] 2/2 software (Vitis)...
copy /y ..\common\p3_proto.h sw\src\ >nul
copy /y ..\common\p3_proto.c sw\src\ >nul
call "%XSCT%" sw\build_sw.tcl > logs\vitis.log 2>&1
type logs\vitis.log | findstr /i "P3_SW error"
if not exist out\p3_zybo.elf ( echo [BUILD][ERR] Vitis build failed. See logs\vitis.log & pause & exit /b 1 )
echo.
echo [BUILD] DONE. Next: run.bat  ^(board on, JP5=JTAG, USB on PROG/UART^)
pause
