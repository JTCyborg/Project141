@echo off
setlocal EnableExtensions
title Project141 - Mini-SWE-Agent
cd /d "%~dp0"
echo ==========================================
echo  Project141 - Mini-SWE-Agent
echo ==========================================
echo.
echo Runs the vendored upstream agent in a NEW workspace.
echo The original checkout is kept separate.
echo.
if not exist "agent\minisweagent_runner.py" (
  echo ERROR: Mini-SWE-Agent runner is missing.
  goto :fail
)
if not exist "agent\provider.json" if not exist "ai-server\provider.json" (
  if exist "agent\provider.example.json" (
    echo No local provider profile found. Creating agent\provider.json
    echo from the bundled default Ollama profile...
    copy /Y "agent\provider.example.json" "agent\provider.json" >nul
    if errorlevel 1 goto :fail
  ) else if exist "ai-server\provider.example.json" (
    echo No local provider profile found. Creating ai-server\provider.json
    echo from the existing Project141 gateway profile...
    copy /Y "ai-server\provider.example.json" "ai-server\provider.json" >nul
    if errorlevel 1 goto :fail
  ) else (
    echo ERROR: provider example profile is missing from the repository.
    goto :fail
  )
)
where py >nul 2>nul
if errorlevel 1 (
  echo ERROR: Python launcher "py" was not found.
  goto :fail
)
py -3 -c "import sys; raise SystemExit(0 if sys.version_info >= (3,10) else 1)"
if errorlevel 1 (
  echo ERROR: Python 3.10 or newer is required.
  goto :fail
)
where wsl.exe >nul 2>nul
if errorlevel 1 (
  echo ERROR: WSL2 is required to run the agent's Bash commands on Windows.
  goto :fail
)
if not exist ".venv-mini-swe\Scripts\python.exe" (
  echo [1/3] Creating Python virtual environment...
  py -3 -m venv ".venv-mini-swe"
  if errorlevel 1 goto :fail
)
echo [2/3] Installing/checking agent dependencies...
".venv-mini-swe\Scripts\python.exe" -m pip install -r "agent\requirements-miniswe.txt"
if errorlevel 1 goto :fail
set "P141_GOAL="
set /p "P141_GOAL=Describe the coding task for Project141: "
if not defined P141_GOAL (
  echo ERROR: task description is required.
  goto :fail
)
echo.
echo [3/3] Starting Mini-SWE-Agent...
".venv-mini-swe\Scripts\python.exe" "agent\minisweagent_runner.py" --source "%CD%" --goal "%P141_GOAL%"
set "P141_RC=%ERRORLEVEL%"
echo.
if not "%P141_RC%"=="0" (
  echo Agent stopped with exit code %P141_RC%. Workspace and trajectory are preserved.
  goto :fail
)
echo Mini-SWE-Agent completed. Review the workspace before importing changes.
goto :done
:fail
echo.
echo Mini-SWE-Agent did not complete successfully.
:done
echo.
pause
endlocal
