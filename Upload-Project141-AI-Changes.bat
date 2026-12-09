@echo off
setlocal EnableExtensions
title Project141 - AI changes and serial log to GitHub
cd /d "%~dp0"
set "PROJECT141_REPO=%~dp0"
set "PROJECT141_BRANCH=feature/bootstrap-architecture"

echo ==========================================
echo  Project141 - reverse sync to GitHub
echo ==========================================
echo.
echo This first splits serial.log into parts of at most 700 KiB
echo and pushes those parts to GitHub, then imports the AI workspace.
echo The original serial.log and AI workspace are preserved.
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

for /f "delims=" %%B in ('git branch --show-current') do set "CURRENT_BRANCH=%%B"
if not "%CURRENT_BRANCH%"=="%PROJECT141_BRANCH%" (
    echo ERROR: Wrong Git branch "%CURRENT_BRANCH%".
    echo Expected "%PROJECT141_BRANCH%". Nothing was uploaded.
    goto :fail
)

rem Do not mix serial-log upload with unrelated files already staged by the user.
git diff --cached --quiet
if errorlevel 1 (
    echo ERROR: Git already contains staged changes.
    echo Commit or unstage those changes before running this uploader.
    goto :fail
)

echo [1/2] Splitting serial.log into 700 KiB parts...
powershell -NoProfile -ExecutionPolicy Bypass -Command "$repo=$env:PROJECT141_REPO; $src=Join-Path $repo 'serial.log'; $out=Join-Path $repo 'serial-log-parts'; if (!(Test-Path -LiteralPath $src -PathType Leaf)) { Write-Output 'serial.log not found; skipping log upload.'; exit 0 }; New-Item -ItemType Directory -Force -Path $out | Out-Null; Get-ChildItem -LiteralPath $out -Filter 'serial.log.part*' -File -ErrorAction SilentlyContinue | Remove-Item -Force; $fs=[IO.File]::OpenRead($src); $buf=New-Object byte[] (700*1024); $i=0; try { while (($n=$fs.Read($buf,0,$buf.Length)) -gt 0) { $i++; $part=New-Object byte[] $n; [Array]::Copy($buf,$part,$n); $name='serial.log.part{0:D3}' -f $i; [IO.File]::WriteAllBytes((Join-Path $out $name),$part); Write-Output ('  Created {0} ({1} bytes)' -f $name,$n) } } finally { $fs.Dispose() }; Write-Output ('Created {0} part(s).' -f $i)"
if errorlevel 1 (
    echo ERROR: Failed to split serial.log.
    goto :fail
)

if exist "%~dp0serial-log-parts\serial.log.part*" (
    echo.
    echo [2/2] Uploading serial log parts to GitHub...
    git add -A -- serial-log-parts
    if errorlevel 1 goto :fail
    git diff --cached --quiet -- serial-log-parts
    if errorlevel 1 (
        git commit -m "Upload Project141 serial log parts"
        if errorlevel 1 goto :fail
        git push origin "%PROJECT141_BRANCH%"
        if errorlevel 1 goto :fail
        echo Serial log parts successfully pushed.
    ) else (
        echo Serial log parts are unchanged; no upload is needed.
    )
) else (
    echo No serial log parts were generated; skipping Git upload.
)

echo.
echo Starting AI workspace reverse synchronization...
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
