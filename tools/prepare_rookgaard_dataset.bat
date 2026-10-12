@echo off
setlocal
echo Preparing Rookgaard-only dataset for ESP32...
python "%~dp0prepare_rookgaard_dataset.py" %*
if %ERRORLEVEL% neq 0 (
    echo [ERROR] Dataset generation failed.
    exit /b %ERRORLEVEL%
)
echo [OK] Done.
