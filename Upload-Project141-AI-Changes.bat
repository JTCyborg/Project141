@echo off
setlocal EnableExtensions
title Project141 - AI changes to GitHub
cd /d "%~dp0"

echo ==========================================
echo  Project141 - reverse sync to GitHub
echo ==========================================
echo.
echo This imports changed files from the newest isolated AI workspace,
echo then asks before copying, committing, and pushing them.
echo The workspace is preserved; no files are deleted.
echo.

where py >nul 2>nul
if errorlevel 1 (
    echo ERROR: Python launcher "py" was not found.
    goto :fail
)
where git >nul 2>nul
if errorlevel 1 (
    echo ERROR: Git was not found in PATH.
    goto :fail
)

py -3 "%~dp0agent\sync_workspace_to_git.py" --repo "%~dp0."
if errorlevel 1 goto :fail

echo.
echo Reverse synchronization finished.
goto :done

:fail
echo.
echo Reverse synchronization did not complete.
:done
echo.
pause
endlocal
