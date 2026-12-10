@echo off
rem P3 monitor: opens all COM ports at 115200 (close Arduino IDE / Vitis terminal first)
cd /d "%~dp0"
python -c "import serial" 2>nul || python -m pip install pyserial
python p3_monitor.py %*
pause
