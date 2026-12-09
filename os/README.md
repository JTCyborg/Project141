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
- Limine framebuffer request and a built-in 5x7 text console for 32-bpp RGB framebuffers;
- on-screen boot summary with firmware mode, bootloader, memory-map entry count and status;
- COM1 serial output remains available as a parallel diagnostic channel;
- safe halt after emitting `PROJECT141_BOOT_OK`.

The same kernel image is used by both firmware paths. Limine v12.11.3 is currently a temporary third-party boot bridge; it is not part of the Project141 kernel.

## Kernel milestone 2: CPU exceptions and legacy interrupts

Implemented in this branch:
- 256-entry IDT with fatal diagnostic handlers for CPU exception vectors 0–31;
- exception report to COM1 with vector, error code, RIP, CS and RFLAGS, followed by a safe halt;
- remapped 8259 PIC with only IRQ0 and IRQ1 unmasked;
- PIT channel 0 configured for approximately 100 Hz and verified IRQ0 delivery;
- PS/2 keyboard IRQ1 scan-code capture into a bounded ring buffer, processed outside the interrupt handler;
- interrupts enabled only after IDT, PIC and PIT initialization.

The current interrupt stage is deliberately limited to legacy PIC IRQ0/IRQ1. APIC/IOAPIC, USB HID, SMP and a general driver framework are not implemented. The minimal console is a diagnostic interface, not a product milestone.

## Next kernel milestones

1. **PMM:** validate the bootloader memory map, reserve kernel/bootloader-owned regions, implement page-frame allocation/free and memory accounting.
2. **VMM:** page-table management, virtual mapping/unmapping, permissions and page-fault handling.
3. Kernel heap (`kmalloc`/`kfree`) built on PMM/VMM.
4. ACPI parsing, APIC/IOAPIC and PCI/PCIe enumeration.
5. Kernel threads, context switching, scheduler, user mode and system calls.
6. Block-device layer, storage drivers, VFS and filesystem.
7. Ethernet/network stack and constrained bootstrap-agent communication.
8. Installer, signed artifacts, recovery and device-bound authorization.

No compatibility or feature claim should be made until implemented and tested.
