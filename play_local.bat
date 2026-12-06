@echo off
python "%~dp0tools\patch_client_ip.py" "%~dp0Tibia 7.7\Tibia.exe" 127.0.0.1
cd /d "%~dp0Tibia 7.7"
start "" Tibia.exe
