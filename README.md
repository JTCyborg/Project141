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

**Milestone 9 in progress — boot diagnostics, CPU exceptions, legacy PIC interrupts, PMM, initial VMM, kernel heap and ACPI/MADT discovery.**

- A freestanding ELF64 kernel is compiled with Clang/LLD using general-purpose registers only.
- The same kernel image boots through legacy BIOS and UEFI x64 using the pinned Limine v12.11.3 bridge.
- Bootloader identity, firmware mode and the physical memory map are reported through COM1.
- A Limine 32-bpp RGB framebuffer provides the graphical text console; COM1 remains available for diagnostics.
- The x86-64 IDT handles CPU exception vectors 0–31 and remapped legacy PIC vectors 32–33.
- The 8259 PIC is remapped to vectors 0x20–0x2F. Only IRQ0 (PIT timer) and IRQ1 (PS/2 keyboard) are unmasked; all other legacy PIC IRQ lines remain masked.
- PIT channel 0 runs at approximately 100 Hz. Its IRQ increments a kernel tick counter; the framebuffer prompt cursor blinks from that counter.
- The keyboard IRQ reads scan codes into a bounded 128-byte ring buffer. The main loop translates queued scan codes and handles the existing HELP, INFO and CLEAR commands.
- The kernel reports `PIT_IRQ0_DELIVERED` after the first timer interrupt. The GUI keyboard path still requires a manual QEMU check using a PS/2-compatible keyboard.
- GitHub Actions builds the hybrid ISO and runs BIOS/UEFI QEMU smoke tests, including a check that IRQ0 is actually delivered.
- A 2-bit-per-frame PMM bitmap tracks reserved, free and allocated 4 KiB frames up to a 64 GiB physical-address ceiling. Only page-aligned Limine `USABLE` ranges are made available; the first MiB and all non-usable ranges remain reserved.
- BIOS and UEFI QEMU smoke tests verify PMM initialization and a two-page allocate/free accounting self-test (`PMM_READY`, `PMM_SELFTEST_OK`).
- The initial VMM uses Limine's HHDM to access page tables, discovers an unused high-half PML4 slot, and supports 4 KiB map, unmap and virtual-to-physical translation operations.
- BIOS and UEFI smoke tests map a PMM frame into the new virtual region, write/read a test pattern, verify translation, unmap it and release the frame (`VMM_READY`, `VMM_SELFTEST_OK`).
- A kernel heap (`kmalloc`/`kfree`) now grows by mapping PMM frames through VMM, uses 16-byte aligned first-fit allocation, splits oversized blocks and coalesces adjacent free blocks. The current heap limit is 64 MiB.
- BIOS and UEFI smoke tests cover allocation alignment, read/write integrity, a 70 KiB allocation that forces heap growth, coalescing, zero/oversized allocation rejection and double-free rejection (`HEAP_READY`, `HEAP_SELFTEST_OK`).
- ACPI discovery now validates the RSDP, selects the XSDT/RSDT, verifies table checksums and parses the MADT. It reports processor entries, IOAPIC entries, interrupt-source overrides, the local APIC address and legacy-PIC compatibility flag. It does not enable or program the local APIC/IOAPIC yet.
- BIOS and UEFI QEMU smoke tests now require `ACPI_READY` and `ACPI_MADT_READY`.
- Next: PCI/PCIe configuration-space enumeration, then APIC/IOAPIC interrupt-controller support. Memory management remains single-core and does not yet support user mappings, SMP locking, heap shrinking or page-table reclamation.

This remains an early kernel prototype. It is not a general hardware keyboard driver: there is no USB HID stack, APIC/IOAPIC support, scheduler, user mode or storage driver. The build is not an installer and must not be written to a target HDD/SSD. No remote AI service or disk writer has been implemented. Emulator success is not a claim of physical-PC compatibility.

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
