@echo off
setlocal
set "ROOT=%~dp0"
title Triad Wars - optional FPS cap
if not exist "%ROOT%Play-TriadWars.bat" (
    echo Put this file next to Play-TriadWars.bat in the game folder.
    pause
    exit /b 1
)
if not exist "%ROOT%dinput8.dll" (
    echo Install the Build 45 debug menu dinput8.dll in this folder first.
    pause
    exit /b 1
)
echo Optional FPS cap - requires Build 45 or newer of the debug menu DLL.
echo This is a frame limiter, not a guaranteed stutter fix.
echo For comparison close the game before starting another test.
echo.
echo 1. Normal launch, no cap
echo 2. 30 FPS   3. 45 FPS   4. 60 FPS   5. 90 FPS   6. 120 FPS
echo 7. Cancel
choice /C 1234567 /N /M "Choose: "
set "pick=%errorlevel%"
if "%pick%"=="7" exit /b 0
set "TW_FPS_CAP="
if "%pick%"=="6" set "TW_FPS_CAP=120"
if "%pick%"=="5" set "TW_FPS_CAP=90"
if "%pick%"=="4" set "TW_FPS_CAP=60"
if "%pick%"=="3" set "TW_FPS_CAP=45"
if "%pick%"=="2" set "TW_FPS_CAP=30"
call "%ROOT%Play-TriadWars.bat"
exit /b %errorlevel%
