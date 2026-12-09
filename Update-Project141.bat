@echo off
setlocal EnableExtensions
title Project141 - Git update

echo ==========================================
echo  Project141 - update from GitHub
echo ==========================================
echo.

set "REPO=%~dp0"
set "BRANCH=feature/bootstrap-architecture"

where git >nul 2>nul
if errorlevel 1 (
    echo ERROR: Git was not found in PATH.
    echo Install Git for Windows and try again.
    goto :fail
)

git -C "%REPO%" rev-parse --is-inside-work-tree >nul 2>nul
if errorlevel 1 (
    echo ERROR: This BAT file is not inside a Git working tree.
    echo Put Update-Project141.bat in the Project141 repository root.
    goto :fail
)

for /f "delims=" %%B in ('git -C "%REPO%" branch --show-current') do set "CURRENT_BRANCH=%%B"
if not "%CURRENT_BRANCH%"=="%BRANCH%" (
    echo ERROR: Unexpected current branch: "%CURRENT_BRANCH%"
    echo Expected branch: "%BRANCH%"
    echo Switch to the expected branch before updating.
    goto :fail
)

git -C "%REPO%" diff --quiet
if errorlevel 1 goto :dirty
git -C "%REPO%" diff --cached --quiet
if errorlevel 1 goto :dirty
for /f "delims=" %%F in ('git -C "%REPO%" ls-files --others --exclude-standard') do goto :dirty

echo [1/2] Fetching and applying GitHub updates...
git -C "%REPO%" pull --ff-only origin "%BRANCH%"
if errorlevel 1 (
    echo.
    echo ERROR: Git update failed.
    echo No automatic reset, clean, or overwrite was performed.
    goto :fail
)

echo.
echo [2/2] Current repository status:
git -C "%REPO%" status --short --branch

echo.
echo Project141 was updated successfully.
goto :done

:dirty
echo ERROR: The working tree contains local modifications or untracked files.
echo Commit or back up your changes, then run this updater again.
echo This script will not discard or overwrite local work.
goto :fail

:fail
echo.
echo Update was not completed.
:done
echo.
pause
endlocal
