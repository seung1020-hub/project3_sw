@echo off
rem P3 monitor: opens all COM ports at 115200 (close Arduino IDE / Vitis terminal first)
cd /d "%~dp0"
python -c "import serial" 2>nul || python -m pip install pyserial
rem photo/status window off by default (the dashboard shows photos). For the window: python p3_monitor.py
python p3_monitor.py --nogui %*
pause
