@echo off
rem Ground station dashboard. Double-click: finds the ground Uno port automatically.
rem Usage: run_dashboard.bat            (auto port)
rem        run_dashboard.bat COM12      (fixed port)
rem        run_dashboard.bat --demo     (no board)
cd /d %~dp0
python -c "import serial, PIL" 2>nul || python -m pip install --quiet pyserial pillow
start "" pythonw p3_dashboard.py %*
