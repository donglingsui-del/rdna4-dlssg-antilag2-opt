@echo off
setlocal
title d4r Vulkan launcher - E
set "D4R_ROOT=%~dp0"
set "GAME_EXE=%~1"
if not defined GAME_EXE if exist "%D4R_ROOT%vk_game_exe.txt" (
    for /f "usebackq delims=" %%L in ("%D4R_ROOT%vk_game_exe.txt") do if not defined GAME_EXE set "GAME_EXE=%%L"
)
if not defined GAME_EXE (
    echo.
    echo No game .exe selected.
    echo Drag a Vulkan game .exe onto this file, pass its path as the first argument,
    echo or put its full path into "%D4R_ROOT%vk_game_exe.txt".
    echo.
    pause
    exit /b 2
)
set "VK_SCRIPT=%D4R_ROOT%OptiScaler\custom\d4r\dlssg\vk\run_vulkan_game_isolated.ps1"
if not exist "%VK_SCRIPT%" set "VK_SCRIPT=%D4R_ROOT%run_vulkan_game_isolated.ps1"
if not exist "%VK_SCRIPT%" (
    echo ERROR: run_vulkan_game_isolated.ps1 not found.
    pause
    exit /b 1
)
powershell.exe -NoProfile -ExecutionPolicy Bypass -File "%VK_SCRIPT%" -Config E -GameExe "%GAME_EXE%"
if errorlevel 1 (
    echo.
    echo Failed to start the game. Press any key to close.
    pause >nul
)
endlocal
