@echo off
rem Camera tuning tool. Usage: cam_tuner.bat COM5  (Nucleo ST-LINK port)
cd /d %~dp0
python -m pip install --quiet pyserial
python cam_tuner.py %*
pause
