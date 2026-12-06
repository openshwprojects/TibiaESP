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

set "SAVE_NAME="
if /i "%~1"=="150" (
    set "SAVE_NAME=world_150"
    shift
) else if /i "%~1"=="fresh" (
    set "SAVE_NAME=world_fresh"
    shift
) else if /i "%~1"=="sim" (
    set "SAVE_NAME=world_sim"
    shift
)

if "%SAVE_NAME%"=="" (
    if exist "%~dp0saves\world_150\accounts.dat" (
        set "SAVE_NAME=world_150"
    ) else if exist "%~dp0saves\world_fresh\accounts.dat" (
        set "SAVE_NAME=world_fresh"
    ) else (
        set "SAVE_NAME=world_sim"
    )
)

set "TIBIAESP_STATE_ROOT=%~dp0saves\%SAVE_NAME%"
if not exist "%TIBIAESP_STATE_ROOT%\players" mkdir "%TIBIAESP_STATE_ROOT%\players"

set "BOOT_FLAG=--ai-world"
if not exist "%TIBIAESP_STATE_ROOT%\accounts.dat" (
    echo [INFO] No existing save found in saves\%SAVE_NAME% - initializing fresh world...
    set "BOOT_FLAG=--fresh-world"
)

echo ============================================================================
echo  TibiaESP - RESUME SAVED WORLD SIMULATION (Rookgaard + Mainland)
echo  - Save folder: saves\%SAVE_NAME%  (pass '150' or 'fresh' to choose folder)
echo  - Resumes saved characters, vocations, inventories, houses ^& 150 AI citizens
echo  - Launch Tibia client: play_local.bat
echo  - Web Control Panel:   http://localhost:8080/  (or http://localhost:80/)
echo  - Press Ctrl+C for graceful World Save before exit
echo ============================================================================
"server\tibiaesp.exe" %BOOT_FLAG% %*
