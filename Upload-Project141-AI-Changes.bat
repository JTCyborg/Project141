@echo off
setlocal EnableExtensions
title Project141 - upload serial log to GitHub
cd /d "%~dp0"
set "PROJECT141_BRANCH=feature/bootstrap-architecture"

echo ==========================================
echo  Project141 - upload serial log to GitHub
echo ==========================================
echo.
echo The original serial.log will be preserved.
echo Log parts are limited to 700 KiB each.
echo.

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

rem Do not mix the log upload with unrelated staged changes.
git diff --cached --quiet
if errorlevel 1 (
    echo ERROR: Git already contains staged changes.
    echo Commit or unstage those changes before running this uploader.
    goto :fail
)

if not exist "%~dp0serial.log" (
    echo ERROR: serial.log was not found.
    goto :fail
)

echo [1/3] Splitting serial.log into 700 KiB parts...
powershell -NoProfile -ExecutionPolicy Bypass -Command "$repo=$env:PROJECT141_REPO; if ([string]::IsNullOrEmpty($repo)) { $repo='%~dp0' }; $src=Join-Path $repo 'serial.log'; $out=Join-Path $repo 'serial-log-parts'; New-Item -ItemType Directory -Force -Path $out | Out-Null; Get-ChildItem -LiteralPath $out -Filter 'serial.log.part*' -File -ErrorAction SilentlyContinue | Remove-Item -Force; $fs=[IO.File]::OpenRead($src); $buf=New-Object byte[] (700*1024); $i=0; try { while (($n=$fs.Read($buf,0,$buf.Length)) -gt 0) { $i++; $part=New-Object byte[] $n; [Array]::Copy($buf,$part,$n); $name='serial.log.part{0:D3}' -f $i; [IO.File]::WriteAllBytes((Join-Path $out $name),$part); Write-Output ('  Created {0} ({1} bytes)' -f $name,$n) } } finally { $fs.Dispose() }; Write-Output ('Created {0} part(s).' -f $i)"
if errorlevel 1 (
    echo ERROR: Failed to split serial.log.
    goto :fail
)

if not exist "%~dp0serial-log-parts\serial.log.part*" (
    echo ERROR: No log parts were generated.
    goto :fail
)

echo.
echo [2/3] Staging serial log parts...
git add -A -- serial-log-parts
if errorlevel 1 goto :fail

git diff --cached --quiet -- serial-log-parts
if not errorlevel 1 (
    echo Serial log parts are unchanged; nothing to upload.
    goto :done
)

echo.
echo [3/3] Committing and pushing log parts...
git commit -m "Upload Project141 serial log parts"
if errorlevel 1 goto :fail

git push origin "%PROJECT141_BRANCH%"
if errorlevel 1 goto :fail

echo.
echo Serial log parts successfully pushed.
goto :done

:fail
echo.
echo ERROR: Serial log upload did not complete.
:done
echo.
pause
endlocal
