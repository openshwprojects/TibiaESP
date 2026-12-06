@echo off
setlocal
cd /d "%~dp0"
if not exist "server\tibiaesp.exe" (
    echo Building TibiaESP server...
    call server\build.bat
    if errorlevel 1 exit /b 1
)

set "SAVE_DIR=%~dp0saves\lived_in_world"
set "TEMPLATE_DIR=%~dp0saves\lived_in_world_template"

if /i "%~1"=="--reset" (
    shift
    if exist "%TEMPLATE_DIR%\accounts.dat" (
        echo [RESET] Restoring saves\lived_in_world from clean lived_in_world_template...
        if exist "%SAVE_DIR%" rmdir /s /q "%SAVE_DIR%"
        xcopy /e /i /q /y "%TEMPLATE_DIR%" "%SAVE_DIR%" >nul
    )
)

if not exist "%SAVE_DIR%\accounts.dat" (
    if exist "%TEMPLATE_DIR%\accounts.dat" (
        echo [INIT] Populating saves\lived_in_world from pre-simulated snapshot...
        xcopy /e /i /q /y "%TEMPLATE_DIR%" "%SAVE_DIR%" >nul
    )
)

if not exist "%SAVE_DIR%\players" mkdir "%SAVE_DIR%\players"
set "TIBIAESP_STATE_ROOT=%SAVE_DIR%"

echo ============================================================================
echo  TibiaESP - PRE-SAVED LIVED-IN FULL WORLD (Rookgaard + Thais/Carlin/Venore)
echo  - Save folder: saves\lived_in_world  (pass --reset to restore snapshot)
echo  - 500 persistent AI citizens across Rookgaard (incl. Rookstayers) and
echo    Mainland (Thais, Carlin, Venore Knights, Paladins, Sorcerers, Druids)
echo  - Ready-to-play accounts (Account / Password):
echo      1234 / 1234  -^> Test   (Rookgaard Temple)
echo      1235 / 1235  -^> Test2  (Knight   in Thais)
echo      1236 / 1236  -^> Test3  (Paladin  in Carlin)
echo      1237 / 1237  -^> Test4  (Sorcerer in Venore)
echo  - Launch Tibia client: play_local.bat
echo  - Web Control Panel:   http://localhost:8080/  (or http://localhost:80/)
echo  - Press Ctrl+C for graceful World Save before exit
echo ============================================================================
if exist "%SAVE_DIR%\accounts.dat" (
    "server\tibiaesp.exe" --ai-world %*
) else (
    echo [INFO] Pre-saved snapshot not found; bootstrapping 500 distributed world...
    "server\tibiaesp.exe" --fresh-world --preset distributed %*
)
