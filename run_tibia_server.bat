@echo off
setlocal
cd /d "%~dp0"
if exist "%~dp0server\tibiaesp-next.exe" (
    move /Y "%~dp0server\tibiaesp-next.exe" "%~dp0server\tibiaesp.exe" >nul
    if errorlevel 1 (
        echo Close the running TibiaESP server, then run this launcher again to apply the update.
        exit /b 1
    )
)
set "TIBIAESP_MAP_ROOT=data/realots-map"
set "TIBIAESP_TEST_HOUSES="
echo Starting TibiaESP Server with original Tibia dataset (%TIBIAESP_MAP_ROOT%)...
"%~dp0server\tibiaesp.exe"
