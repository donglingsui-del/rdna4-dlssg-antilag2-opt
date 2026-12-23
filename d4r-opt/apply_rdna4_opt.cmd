@echo off
setlocal
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0apply_rdna4_opt.ps1" %*
if errorlevel 1 (
    echo.
    echo [ERROR] Script exited with code %errorlevel%.
    pause
    exit /b %errorlevel%
)
echo.
pause
