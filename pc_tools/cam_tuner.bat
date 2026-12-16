@echo off
rem Camera tuning tool. Double-click: finds the Nucleo ST-LINK port. Or: cam_tuner.bat COM11
cd /d %~dp0
python -m pip install --quiet pyserial
python cam_tuner.py %*
pause
