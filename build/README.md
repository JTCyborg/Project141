# Build system

## Current prototype

The first boot prototype targets x86-64 and uses the upstream Limine bootloader (pinned to v12.11.3) as a temporary BIOS/UEFI boot bridge. Limine supports x86-64 and both legacy BIOS and UEFI; Project141 supplies its own freestanding ELF kernel and serial diagnostics. The bootloader is not the Project141 kernel and can be replaced as the project matures.

The Limine protocol header is included at `os/kernel/limine.h`; it is 0BSD-licensed and retains its upstream SPDX notice.

## Linux / WSL2 build

Required packages on Ubuntu:

```sh
sudo apt-get update
sudo apt-get install -y clang lld make curl xorriso
```

From the repository root:

```sh
make
```

The script downloads the pinned Limine binary release, verifies its SHA-256 digest, compiles the freestanding kernel and creates a hybrid BIOS/UEFI ISO. Generated files are placed under `build/out/`.

The ISO is suitable for emulator testing. Do not write it to a physical disk as an installation image; there is no installer in this milestone.

## Emulator smoke tests

Install QEMU and OVMF, then run:

```sh
sudo apt-get install -y qemu-system-x86 ovmf
bash tests/run-qemu-smoke.sh
```

The test boots the same ISO under SeaBIOS and OVMF and checks the serial log for `PROJECT141_BOOT_OK`. A timeout is expected because the prototype deliberately halts after reporting its boot state.

## Reproducibility

- Compiler target: `x86_64-elf`.
- Kernel: freestanding ELF64, no hosted runtime, no red zone, no SIMD.
- Bootloader release: Limine v12.11.3.
- Limine binary archive SHA-256: `1bd3116e73f58024abd4b288e6045aa5b2b74a3be5326820c7b06a0a9a6d30e6`.
- Kernel and ISO hashes are written to `build/out/SHA256SUMS`.

The CI build verifies compilation and ISO creation. Hardware compatibility is not claimed until tested on physical PCs.
