# Project141 operating system

The operating system is a new x86-64 system developed incrementally by the remote build pipeline.

## Kernel milestone 1: boot and diagnostics

Implemented in this branch:
- freestanding x86-64 ELF kernel entry point;
- Limine base protocol revision check;
- bootloader identity report;
- firmware-mode report (legacy BIOS or UEFI x64);
- memory-map enumeration;
- COM1 serial output;
- safe halt after emitting `PROJECT141_BOOT_OK`.

The same kernel image is used by both firmware paths. Limine v12.11.3 is currently a temporary third-party boot bridge; it is not part of the Project141 kernel.

## Next kernel milestones

1. Freeze the Project141 boot-info ABI and validate all descriptors.
2. Establish a kernel-owned stack and exception/interrupt handling.
3. Add physical memory management and page-frame allocation.
4. Add ACPI parsing, APIC timer and PCI enumeration.
5. Add storage and filesystem support.
6. Add the network stack and the constrained bootstrap agent interface.

No compatibility or feature claim should be made until implemented and tested.
