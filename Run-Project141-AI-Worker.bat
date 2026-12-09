@echo off
setlocal EnableExtensions
title Project141 - AI worker
cd /d "%~dp0"
echo ==========================================
echo  Project141 - create fresh AI workspace
echo ==========================================
echo.
echo The previous AI workspace folders are preserved.
echo A new workspace will be copied from the current Git checkout.
echo The local AI gateway must already be running at 127.0.0.1:8787.
echo.
where py >nul 2>nul
if errorlevel 1 (
  echo ERROR: Python launcher "py" was not found.
  goto :fail
)
if not exist "agent\worker.py" (
  echo ERROR: agent\worker.py was not found.
  goto :fail
)
py -3 "agent\worker.py" --source "%~dp0." --iterations 3
if errorlevel 1 goto :fail
echo.
echo AI worker finished. Review its new workspace, then run Upload-Project141-AI-Changes.bat.
goto :done
:fail
echo.
echo AI worker did not complete.
:done
echo.
pause
endlocal
