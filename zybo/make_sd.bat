@echo off
rem Make Zybo SD card boot file BOOT.BIN = FSBL + bitstream + app.  Output: out\sd\BOOT.BIN
rem Uses out\ files if you built (build.bat), otherwise prebuilt\zybo.  Needs Vitis (bootgen) installed.
setlocal
cd /d "%~dp0"
if "%XILINX_ROOT%"=="" set XILINX_ROOT=C:\Xilinx
set BOOTGEN=
for /d %%D in ("%XILINX_ROOT%\Vitis\20*") do if exist "%%D\bin\bootgen.bat" set BOOTGEN=%%D\bin\bootgen.bat
if "%BOOTGEN%"=="" ( echo [SD][ERR] bootgen not found under %XILINX_ROOT%\Vitis & pause & exit /b 1 )
set SRC=out
if not exist out\p3_zybo.elf set SRC=..\prebuilt\zybo
set FSBL=C:\p3_build_vitis\p3_platform\zynq_fsbl\fsbl.elf
if not exist "%FSBL%" set FSBL=..\prebuilt\zybo\fsbl.elf
if not exist out\sd mkdir out\sd
copy /y "%FSBL%" out\sd\fsbl.elf >nul
copy /y "%SRC%\p3_zybo.bit" out\sd\p3_zybo.bit >nul
copy /y "%SRC%\p3_zybo.elf" out\sd\p3_zybo.elf >nul
(
echo the_ROM_image:
echo {
echo   [bootloader] fsbl.elf
echo   p3_zybo.bit
echo   p3_zybo.elf
echo }
) > out\sd\boot.bif
pushd out\sd
call "%BOOTGEN%" -image boot.bif -arch zynq -o BOOT.BIN -w on
popd
if not exist out\sd\BOOT.BIN ( echo [SD][ERR] bootgen failed & pause & exit /b 1 )
echo [SD] OK: out\sd\BOOT.BIN  (app from %SRC%)
echo      copy BOOT.BIN to the root of a FAT32 SD card, set Zybo JP5 to SD, power on
pause
