@echo off
rem Ground station GUI. Usage: run_gui.bat COM7  (ground Uno port)  or  run_gui.bat --demo
cd /d %~dp0
python -m pip install --quiet pyserial
python p3_gui.py %*
pause
