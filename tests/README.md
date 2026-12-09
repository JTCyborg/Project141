## Current automated tests

`tests/run-qemu-smoke.sh` boots the generated hybrid ISO twice:
- QEMU with SeaBIOS (legacy BIOS path).
- QEMU with OVMF (UEFI x86-64 path).

Both runs must emit `FRAMEBUFFER_CONSOLE_OK`, `PROJECT141_BOOT_OK`, `PMM_READY`, `PMM_SELFTEST_OK`, `VMM_READY`, `VMM_SELFTEST_OK`, `HEAP_READY`, `HEAP_SELFTEST_OK`, `PIC_IRQ0_IRQ1_READY` and `PIT_IRQ0_DELIVERED` through emulated COM1. The final marker confirms that PIT IRQ0 reached the CPU after interrupts were enabled. QEMU is stopped by the test timeout because the kernel intentionally continues running.

## Manual console check

In a QEMU GTK window with a PS/2-compatible keyboard, verify `HELP`, `INFO`, `CLEAR` and Backspace. `PS2_IRQ1_DELIVERED` should appear in the serial log after a key press. This is an emulator-only manual check; it does not validate USB HID or physical-machine compatibility.

## Current validation limits

The PMM smoke check validates initialization and two-page allocate/free accounting. The VMM smoke check maps a PMM frame into an unused high-half virtual region, verifies virtual read/write and translation, then unmaps and frees the frame. The heap smoke check validates 16-byte alignment, payload integrity, split/coalesce behavior, dynamic growth, and rejection of zero-size, oversized and double-free operations. All run under BIOS and UEFI emulation. They do not yet validate allocator exhaustion, arbitrary memory-map fuzz cases, user mappings, permission faults, NX/W^X, huge pages, page-table reclamation, heap shrinking, physical hardware, APIC/IOAPIC, SMP, storage, networking or installation.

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


## ACPI platform discovery

Both BIOS and UEFI smoke tests require `ACPI_READY` and `ACPI_MADT_READY`. The kernel validates the Limine-provided RSDP, root table and MADT checksums, then reports MADT processor, IOAPIC and interrupt-override entries. This is table discovery only; it does not initialize APIC/IOAPIC hardware.
