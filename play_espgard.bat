@echo off
setlocal
cd /d "%~dp0"
set "TIBIAESP_MAP_ROOT=data/espgard"
start "Espgard Server" "%~dp0run_espgard_server.bat"
python "%~dp0tools\patch_client_ip.py" "%~dp0Tibia 7.7\Tibia.exe" 127.0.0.1
cd /d "%~dp0Tibia 7.7"
start "" Tibia.exe
