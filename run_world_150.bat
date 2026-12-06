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

set "TIBIAESP_STATE_ROOT=%~dp0saves\world_150"
if exist "%TIBIAESP_STATE_ROOT%" (
    echo [WIPE] Resetting saves\world_150 for fresh 150-player distributed world...
    rmdir /s /q "%TIBIAESP_STATE_ROOT%"
)
mkdir "%TIBIAESP_STATE_ROOT%\players"

echo ============================================================================
echo  TibiaESP - 150 DISTRIBUTED AI PLAYERS (Rookgaard + Thais + Carlin + Venore)
echo  - Save folder: saves\world_150 (resume anytime via run_world_resume.bat 150)
echo  - All 150 persistent AI citizens log in IMMEDIATELY across the world:
echo      * 43 on Rookgaard (33 Lv.1-8 newcomers across town/caves + 10 Rookstayers)
echo      * 36 in Thais   (Knights, Paladins, Sorcerers, Druids across town ^& spawns)
echo      * 36 in Carlin  (Knights, Paladins, Sorcerers, Druids across town ^& spawns)
echo      * 35 in Venore  (Knights, Paladins, Sorcerers, Druids across town ^& spawns)
echo  - Ready-to-play human accounts (Account / Password):
echo      1234 / 1234  -^> Test   (Lv.1  Rookgaard Temple newbie start)
echo      1235 / 1235  -^> Test2  (Lv.12 Knight   in Thais Temple,  500 gp Bank)
echo      1236 / 1236  -^> Test3  (Lv.12 Paladin  in Carlin Temple, 500 gp Bank)
echo      1237 / 1237  -^> Test4  (Lv.12 Sorcerer in Venore Temple, 500 gp Bank)
echo  - Launch Tibia client: play_local.bat
echo  - Web Control Panel:   http://localhost:8080/  (or http://localhost:80/)
echo  - Press Ctrl+C for graceful World Save before exit
echo ============================================================================
"server\tibiaesp.exe" --fresh-world --preset distributed %*
