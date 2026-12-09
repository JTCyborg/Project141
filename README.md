# Project141

Autonomous x86-64 operating-system development and installation platform.

Project141 starts from an independent bootstrap environment on a target PC, inventories its hardware, connects to a **remote AI server**, receives validated build artifacts and can install a new OS after explicit authorization.

## Project decisions

| Item | Decision |
|---|---|
| CPU architecture | x86-64 |
| Firmware | UEFI and legacy BIOS |
| AI compute | Remote server |
| Target | PC with blank or user-designated HDD/SSD |
| Installation policy | Non-destructive until explicit, device-bound approval |

## Current status

**Milestone 1 — first x86-64 kernel boot prototype.**

- A freestanding ELF64 kernel is compiled with Clang/LLD.
- The same kernel image is configured to boot through legacy BIOS and UEFI x64 using the pinned Limine v12.11.3 bridge.
- The kernel reports bootloader identity, firmware mode and the physical memory map through COM1.
- The kernel emits `PROJECT141_BOOT_OK` and halts safely.
- GitHub Actions builds the hybrid ISO and runs BIOS/UEFI QEMU smoke tests.

The build is not an installer and must not be written to a target HDD/SSD as an installation image. No remote AI service, disk writer, hardware driver set or production bootstrap has been implemented yet. Emulator success is not a claim of physical-PC compatibility.

## Build and test

On Ubuntu or WSL2, install `build-essential clang lld make curl xorriso qemu-system-x86 ovmf`, then run:

```sh
make
bash tests/run-qemu-smoke.sh
```

See [Build system](build/README.md).

## Architecture and documentation

- [Architecture](docs/ARCHITECTURE.md)
- [Boot and installation flow](docs/BOOT-FLOW.md)
- [Protocol](protocol/README.md)
- [Boot information contract](protocol/boot-info.md)
- [Bootstrap](bootstrap/README.md)
- [Target agent](agent/README.md)
- [Remote AI server](ai-server/README.md)
- [Operating system](os/README.md)
- [Tests](tests/README.md)
- [Security safeguards](SECURITY.md)

## Development principles

- Build and test each milestone independently.
- Keep the bootstrap independent from the OS under development.
- Treat AI-generated plans and source as untrusted until validated.
- Use signed, content-addressed artifacts.
- Never select or erase a disk implicitly.
- Require explicit approval bound to the exact target device and installation plan.
