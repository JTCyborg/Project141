# Build system

Status: planning only; no toolchain or source build has been committed yet.

## Initial build spike

Before implementing the kernel, add a reproducible x86-64 cross-toolchain and emulator workflow. The first spike must produce two minimal bootable images:

- UEFI x86-64 image tested with QEMU + OVMF.
- Legacy BIOS image tested with QEMU + SeaBIOS.

Both images should print a unique build ID and a short diagnostic message to a serial console, then halt safely.

## Build requirements

- Pin compiler, assembler, linker and image tooling versions.
- Keep host build tools separate from target binaries.
- Make clean builds reproducible and record tool versions.
- Generate checksums and a manifest for every bootable artifact.
- Keep signing keys outside the build workspace and outside model context.
- Provide one documented command per firmware target and a combined test command.

## Candidate implementation sequence

1. Select the bootloader implementation strategy and document the decision.
2. Add a minimal UEFI loader and OVMF test.
3. Add BIOS stage 1/2 and SeaBIOS test.
4. Define and test the shared boot-info ABI.
5. Add the common kernel entry point.
