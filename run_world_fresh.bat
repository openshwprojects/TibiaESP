@echo off
setlocal
cd /d "%~dp0"
if not exist "server\tibiaesp.exe" (
    echo Building TibiaESP server...
    pushd server
    call build.bat
    set "BUILD_ERR=%ERRORLEVEL%"
    popd
    if not "%BUILD_ERR%"=="0" exit /b 1
)

set "TIBIAESP_STATE_ROOT=%~dp0saves\world_fresh"
if exist "%TIBIAESP_STATE_ROOT%" (
    echo [WIPE] Deleting previous saves\world_fresh state for 100%% clean start...
    rmdir /s /q "%TIBIAESP_STATE_ROOT%"
)
mkdir "%TIBIAESP_STATE_ROOT%\players"

echo ============================================================================
echo  TibiaESP - 100%% FRESH WORLD START (Level 1 Rookgaard Temple)
echo  - Save folder: saves\world_fresh (wiped clean on start; resume via run_world_resume.bat fresh)
echo  - All characters start at Level 1 in Rookgaard Temple (32097, 32219, 7)
echo  - 150 persistent AI citizens join at 1-min intervals, hunt, chat, trade,
echo    and graduate via The Oracle at Lv.8 to Thais / Carlin / Venore
echo    (with 10 dedicated Rookstayers remaining on Rookgaard)
echo  - Built-in accounts: 1234/1234 (Test), 1235/1235 (Test2),
echo                       1236/1236 (Test3), 1237/1237 (Test4)
echo  - Launch Tibia client: play_local.bat
echo  - Web Control Panel:   http://localhost:8080/  (or http://localhost:80/)
echo  - Press Ctrl+C for graceful World Save before exit
echo ============================================================================
"server\tibiaesp.exe" --fresh-world %*
