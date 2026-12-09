@echo off
setlocal
title Project141 - QEMU with serial log

set "ROOT=%~dp0"
set "ISO=%ROOT%build\out\project141.iso"
set "LOG=%ROOT%serial.log"
set "QEMU=C:\Program Files\qemu\qemu-system-x86_64.exe"

echo ==========================================
echo  Project141 - QEMU serial log
echo ==========================================
echo.

if not exist "%ISO%" (
    echo ERROR: Project141 ISO was not found:
    echo   "%ISO%"
    echo Run Build-Project141.bat first.
    pause
    exit /b 1
)

if not exist "%QEMU%" (
    where qemu-system-x86_64.exe >nul 2>&1
    if errorlevel 1 (
        echo ERROR: QEMU was not found.
        echo Expected:
        echo   C:\Program Files\qemu\qemu-system-x86_64.exe
        pause
        exit /b 1
    )
    set "QEMU=qemu-system-x86_64.exe"
)

if exist "%LOG%" del /q "%LOG%"

echo ISO: "%ISO%"
echo Serial log: "%LOG%"
echo.
echo Starting QEMU. Close the VM window when the test is complete.
echo The serial output will be saved to serial.log.
echo.

"%QEMU%" ^
  -name Project141-Test ^
  -machine q35 ^
  -accel tcg ^
  -cpu qemu64 ^
  -smp 2 ^
  -m 2048 ^
  -cdrom "%ISO%" ^
  -boot d ^
  -display gtk ^
  -netdev user,id=net0 ^
  -device virtio-net-pci,netdev=net0 ^
  -serial file:"%LOG%"

set "QEMU_EXIT=%ERRORLEVEL%"

echo.
if exist "%LOG%" (
    echo Serial log saved:
    echo   "%LOG%"
) else (
    echo WARNING: QEMU did not create the serial log.
)
echo QEMU exit code: %QEMU_EXIT%
echo.
pause
exit /b %QEMU_EXIT%
