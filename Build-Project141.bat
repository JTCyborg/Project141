@echo off
setlocal
title Project141 - Build

echo ==========================================
echo  Project141 x86-64 kernel and BIOS/UEFI ISO
echo ==========================================
echo.

where wsl.exe >nul 2>&1
if errorlevel 1 (
    echo ERROR: WSL is not installed or wsl.exe is not in PATH.
    echo Install WSL2 from an elevated PowerShell:
    echo   wsl --install
    echo Then install Ubuntu and run this file again.
    pause
    exit /b 1
)

echo [1/3] Checking WSL build dependencies...
wsl.exe bash -lc "command -v clang >/dev/null && command -v ld.lld >/dev/null && command -v make >/dev/null && command -v curl >/dev/null && command -v xorriso >/dev/null && command -v cc >/dev/null"
if errorlevel 1 (
    echo Build tools are missing. Installing required Ubuntu packages...
    wsl.exe bash -lc "sudo apt-get update && sudo apt-get install -y build-essential clang lld make curl xorriso"
    if errorlevel 1 (
        echo ERROR: Could not install the build dependencies.
        pause
        exit /b 1
    )
)

echo.
echo [2/3] Building Project141 inside WSL2...
wsl.exe bash -lc "cd \"$(wslpath -u '%~dp0')\" && make"
if errorlevel 1 (
    echo.
    echo ERROR: Project141 build failed. See the messages above.
    pause
    exit /b 1
)

echo.
echo [3/3] Build completed.
echo Kernel: %~dp0build\out\kernel.elf
echo ISO:    %~dp0build\out\project141.iso
echo Hashes: %~dp0build\out\SHA256SUMS
echo.
echo The ISO is for virtual-machine testing only.
echo Do NOT write it to a physical HDD or SSD.
pause
exit /b 0
