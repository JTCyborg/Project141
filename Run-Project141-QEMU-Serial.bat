@echo off
setlocal
title Project141 - QEMU with serial log

set "ROOT=%~dp0"
set "ISO=%ROOT%build\out\project141.iso"
set "LOG=%ROOT%serial.log"
set "QEMU=C:\Program Files\qemu\qemu-system-x86_64.exe"
set "TESTDIR=%ROOT%build\out\storage-test"
set "VIRTIO_DISK=%TESTDIR%\virtio-test.raw"
set "AHCI_DISK=%TESTDIR%\ahci-test.raw"
set "USER_DISK=C:\Users\JTCyb\OneDrive\Documents\WinQEMU VMs\AI\disk0.qcow2"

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

if not exist "%USER_DISK%" (
    echo ERROR: User qcow2 disk image was not found:
    echo   "%USER_DISK%"
    echo Check that OneDrive has made the file available locally.
    pause
    exit /b 1
)

if not exist "%TESTDIR%" mkdir "%TESTDIR%"
if not exist "%VIRTIO_DISK%" (
    fsutil file createnew "%VIRTIO_DISK%" 16777216 >nul
    if errorlevel 1 (
        echo ERROR: Could not create disposable VirtIO test image.
        pause
        exit /b 1
    )
)
if not exist "%AHCI_DISK%" (
    fsutil file createnew "%AHCI_DISK%" 16777216 >nul
    if errorlevel 1 (
        echo ERROR: Could not create disposable AHCI test image.
        pause
        exit /b 1
    )
)

if exist "%LOG%" del /q "%LOG%"

echo ISO: "%ISO%"
echo Serial log: "%LOG%"
echo User disk (existing qcow2, attached as AHCI port 1):
echo   "%USER_DISK%"
echo.
echo Storage test images (16 MiB each, unpartitioned):
echo   VirtIO: "%VIRTIO_DISK%"
echo   AHCI:   "%AHCI_DISK%"
echo These two are disposable test images. The existing qcow2 above is also attached.
echo Project141 currently performs no automatic partitioning or formatting.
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
  -drive "if=none,id=virtio_test,format=raw,file=%VIRTIO_DISK%" ^
  -device virtio-blk-pci,disable-modern=on,drive=virtio_test ^
  -device ich9-ahci,id=ahci ^
  -drive "if=none,id=ahci_test,format=raw,file=%AHCI_DISK%" ^
  -device ide-hd,drive=ahci_test,bus=ahci.0 ^
  -drive "if=none,id=user_disk,format=qcow2,file=%USER_DISK%,cache=writeback,discard=unmap" ^
  -device ide-hd,drive=user_disk,bus=ahci.1,bootindex=0 ^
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
