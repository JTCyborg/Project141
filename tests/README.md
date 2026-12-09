# Tests and validation

Every milestone must include repeatable tests and a clear statement of what has and has not been validated.

## Initial test environments

- QEMU + OVMF for x86-64 UEFI.
- QEMU + SeaBIOS for legacy BIOS.
- Serial output captured as test artifacts.
- Host-side unit tests for protocol parsing, manifest validation, authorization and boot-info validation.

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
