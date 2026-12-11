@echo off
setlocal EnableExtensions
title Project141 - AI autonomous worker
cd /d "%~dp0"

echo ==========================================
echo  Project141 - AI gateway and worker
echo ==========================================
echo.

where py >nul 2>nul
if errorlevel 1 (
    echo ERROR: Python launcher "py" was not found.
    echo Install Python 3 and enable the Python launcher.
    goto :fail
)
where git >nul 2>nul
if errorlevel 1 (
    echo ERROR: Git was not found in PATH.
    goto :fail
)

echo [1/4] Updating Project141 from GitHub...
call "%~dp0Update-Project141.bat" /nopause
if errorlevel 1 goto :fail
cd /d "%~dp0"

echo.
echo [2/4] Restarting the Project141 gateway on port 8787...
rem Port 8787 is reserved here for the Project141 gateway.
for /f "tokens=5" %%P in ('netstat -ano ^| findstr LISTENING ^| findstr ":8787 "') do (
    echo Stopping previous listener PID %%P...
    taskkill /PID %%P /T /F >nul 2>nul
)

start "Project141 AI Gateway" /D "%~dp0" cmd /k "set PROJECT141_MODEL_ENDPOINT=http://192.168.1.133:11434/v1/chat/completions && set PROJECT141_MODEL_NAME=qwen3.5:4b && py -3 ai-server\server.py"

echo Waiting for gateway...
set "GATEWAY_READY="
for /L %%I in (1,1,30) do (
    curl.exe -fsS http://127.0.0.1:8787/v1/health >nul 2>nul
    if not errorlevel 1 set "GATEWAY_READY=1"
    if defined GATEWAY_READY goto :gateway_ready
    timeout /t 1 /nobreak >nul
)
:gateway_ready
if not defined GATEWAY_READY (
    echo ERROR: Gateway did not respond on http://127.0.0.1:8787.
    echo Check the separate "Project141 AI Gateway" window.
    goto :fail
)

echo.
echo [3/4] Starting the autonomous worker...
set "WORKSPACE=%~dp0..\141-agent-work-%RANDOM%-%RANDOM%"
echo Workspace: "%WORKSPACE%"
py -3 "%~dp0agent\worker.py" --server http://127.0.0.1:8787 --source "%~dp0." --workspace "%WORKSPACE%" --iterations 1
if errorlevel 1 (
    echo.
    echo Worker reported an error. Its workspace, if created, is preserved.
    goto :fail
)

echo.
echo [4/4] Worker finished.
echo Review the workspace shown above before copying changes into the repository.
echo The original source checkout was not modified by the worker.
goto :done

:fail
echo.
echo Project141 AI run did not complete successfully.
:done
echo.
pause
endlocal
