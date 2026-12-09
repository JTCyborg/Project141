# Tests and validation

Every milestone must include repeatable tests and a clear statement of what has and has not been validated.

## Current automated tests

`tests/run-qemu-smoke.sh` boots the generated hybrid ISO twice:
- QEMU with SeaBIOS (legacy BIOS path).
- QEMU with OVMF (UEFI x86-64 path).

Both runs must emit `FRAMEBUFFER_CONSOLE_OK` and `PROJECT141_BOOT_OK` through the emulated COM1 serial port. The kernel remains in its polling loop; the test harness treats the QEMU timeout as expected and checks the captured log.\n\n## Interactive keyboard check\n\nRun the ISO in a QEMU window with a graphical display and a PS/2-compatible keyboard. The framebuffer should show a `PROJECT141>` prompt. Type `help` and press Enter; the console should print the available commands. Also verify `info`, Backspace editing and `clear`. This is a manual smoke check; it does not validate IRQ handling or physical-machine keyboard compatibility.

## Required test environments

- QEMU + OVMF for x86-64 UEFI.
- QEMU + SeaBIOS for legacy BIOS.
- Serial output captured as test artifacts.
- Host-side unit tests for protocol parsing, manifest validation, authorization and boot-info validation (planned).

## Required safety tests

- Invalid or expired artifact signature is rejected.
- Protocol major-version mismatch is rejected.
- Missing authorization never writes a target.
- Authorization for a different device is rejected.
- Authorization for a different plan digest is rejected.
- Device identity change between preview and write is rejected.
- Interrupted writes enter recovery and are not blindly replayed.

## Test reporting

Reports must identify commit, toolchain, emulator/firmware version, test command, exit status and log/artifact references. Emulator success must not be described as physical hardware validation.
