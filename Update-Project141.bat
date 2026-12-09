@echo off
setlocal EnableExtensions
title Project141 - Git update

set "NO_PAUSE="
if /i "%~1"=="/nopause" set "NO_PAUSE=1"
set "UPDATE_RC=0"

echo ==========================================
echo  Project141 - update from GitHub
echo ==========================================
echo.

set "BRANCH=feature/bootstrap-architecture"
set "REPO=%~dp0"

where git >nul 2>nul
if errorlevel 1 (
    echo ERROR: Git was not found in PATH.
    echo Install Git for Windows and try again.
    goto :fail
)

rem If this BAT was downloaded outside the repository, try the usual local path.
git -C "%REPO%" rev-parse --is-inside-work-tree >nul 2>nul
if errorlevel 1 (
    if exist "C:\Temp\trdos\141\.git" set "REPO=C:\Temp\trdos\141"
)

rem If the repository is elsewhere, ask for its location.
git -C "%REPO%" rev-parse --is-inside-work-tree >nul 2>nul
if errorlevel 1 (
    echo The BAT file is not inside the Project141 repository.
    echo Enter the full path to your local Project141 folder.
    echo Example: C:\Temp\trdos\141
    set "REPO="
    set /p "REPO=Project141 folder: "
    if not defined REPO goto :fail
)

git -C "%REPO%" rev-parse --is-inside-work-tree >nul 2>nul
if errorlevel 1 (
    echo ERROR: The specified folder is not a Git working tree:
    echo "%REPO%"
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
rem Ignore only Visual Studio workspace files in the repository-root .vs folder.
for /f "delims=" %%F in ('git -C "%REPO%" ls-files --others --exclude-standard ^| findstr /r /v /c:"^\.vs/"') do goto :dirty

echo.
echo Repository: "%REPO%"
echo [1/2] Fetching and applying GitHub updates...
git -C "%REPO%" pull --ff-only origin "%BRANCH%"
if errorlevel 1 (
    echo.
    echo ERROR: Git update failed.
    echo No reset, clean, or overwrite was performed.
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
set "UPDATE_RC=1"
echo.
echo Update was not completed.

:done
echo.
if not defined NO_PAUSE pause
endlocal & exit /b %UPDATE_RC%
