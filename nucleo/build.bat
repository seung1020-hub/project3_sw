@echo off
rem Nucleo build: finds the GCC + make that come with STM32CubeIDE and runs make.
rem Output: build\p3_nucleo.bin  -> copy it to the NODE_F103RB drive (Nucleo USB, JP5 = U5V)
rem Usage:  build.bat          (build)
rem         build.bat flash    (build, then copy to the NODE_F103RB drive)
rem         build.bat clean
setlocal enabledelayedexpansion
cd /d "%~dp0"
set GCC=
set MK=
for /d %%I in ("C:\ST\STM32CubeIDE_*") do (
  for /d %%P in ("%%I\STM32CubeIDE\plugins\com.st.stm32cube.ide.mcu.externaltools.gnu-tools-for-stm32*") do if exist "%%P\tools\bin\arm-none-eabi-gcc.exe" set GCC=%%P\tools\bin
  for /d %%P in ("%%I\STM32CubeIDE\plugins\com.st.stm32cube.ide.mcu.externaltools.make*") do if exist "%%P\tools\bin\make.exe" set MK=%%P\tools\bin
)
if "%GCC%"=="" ( echo [NUC][ERR] STM32CubeIDE GCC not found under C:\ST. Install STM32CubeIDE ^(free^) & pause & exit /b 1 )
if "%MK%"=="" ( echo [NUC][ERR] make not found in STM32CubeIDE plugins & pause & exit /b 1 )
set PATH=%GCC%;%MK%;%PATH%
if /i "%1"=="clean" ( make clean & exit /b 0 )
make -j4
if errorlevel 1 ( echo [NUC][ERR] build failed - see messages above & pause & exit /b 1 )
arm-none-eabi-size build\p3_nucleo.elf
echo [NUC] OK: build\p3_nucleo.bin
if /i not "%1"=="flash" goto END
set DRV=
for %%D in (D E F G H I J K L M N O P Q R S T U V W X Y Z) do if exist "%%D:\MBED.HTM" set DRV=%%D:
if "%DRV%"=="" ( echo [NUC][ERR] NODE_F103RB drive not found. Nucleo USB connected? JP5 = U5V? & pause & exit /b 1 )
copy /y build\p3_nucleo.bin %DRV%\ >nul && echo [NUC] copied to %DRV% - Nucleo restarts with the new program
:END
pause
