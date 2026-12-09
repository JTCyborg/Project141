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

**Milestone 4 prototype — framebuffer console and initial x86-64 exception handling.**

- A freestanding ELF64 kernel is compiled with Clang/LLD.
- The same kernel image is configured to boot through legacy BIOS and UEFI x64 using the pinned Limine v12.11.3 bridge.
- The kernel reports bootloader identity, firmware mode and the physical memory map through COM1.
- The kernel requests a Limine 32-bpp RGB framebuffer and displays a built-in text boot screen when a compatible framebuffer is available.
- COM1 remains active as a parallel diagnostic channel; the kernel emits `FRAMEBUFFER_CONSOLE_OK` when the screen is initialized.\n- The kernel installs an x86-64 IDT for CPU exception vectors 0–31. Fatal exceptions are reported to COM1 with vector, error code, instruction pointer, code segment and flags, then the CPU is halted.
- Hardware IRQs remain disabled at this stage. The interactive console still polls the legacy PS/2 keyboard controller and uses the PIT channel 0 counter for its blinking underscore cursor. IRQ-driven keyboard and timer support are the next step.\n- Keyboard input is currently a QEMU-oriented prototype. It still requires a manual visual/input check and is not yet a general hardware keyboard driver. The kernel continues polling after the boot marker instead of halting.
- GitHub Actions builds the hybrid ISO and runs BIOS/UEFI QEMU smoke tests.

The build is not an installer and must not be written to a target HDD/SSD as an installation image. No remote AI service, disk writer, hardware driver set or production bootstrap has been implemented yet. Emulator success is not a claim of physical-PC compatibility.

## Build and test

### Windows 10 / WSL2

1. Install WSL2 with Ubuntu if it is not already installed:
   ```powershell
   wsl --install
   ```
2. Clone Project141 into your Windows working folder and checkout `feature/bootstrap-architecture`.
3. Double-click `Build-Project141.bat` in the repository root. The script checks WSL build tools, installs missing Ubuntu packages, and runs the existing Linux build.
4. The resulting files appear in `build\\out\\`:
   - `kernel.elf` — x86-64 kernel;
   - `project141.iso` — hybrid Legacy BIOS + UEFI boot ISO;
   - `SHA256SUMS` — SHA-256 checksums.

The first dependency installation may ask for your Ubuntu password via `sudo`.

### Ubuntu / WSL2 command line

Install `build-essential clang lld make curl xorriso`, then run from the repository root:

```sh
make
```

For emulator smoke tests, also install `qemu-system-x86 ovmf` and run:

```sh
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
