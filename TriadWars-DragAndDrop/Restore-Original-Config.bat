@echo off
rem Restores the original UserOptions.dat backup created on first launch.
setlocal
set "ROOT=%~dp0"
where python >nul 2>nul
if errorlevel 1 (
    echo Python was not found on PATH.
    pause
    exit /b 1
)
python "%ROOT%LocalServer\useroptions.py" restore
echo.
echo Original UserOptions.dat restored (if a backup existed).
pause
endlocal
