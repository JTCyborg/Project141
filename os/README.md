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

## Kernel milestone 3: physical memory manager (PMM)

Implemented in this branch and validated by BIOS/UEFI QEMU smoke tests:
- 2-bit-per-frame bitmap representing reserved, free and allocated 4 KiB physical frames;
- 64 GiB physical-address ceiling (frames above the ceiling are intentionally ignored);
- only fully aligned pages in Limine `USABLE` memory-map entries are eligible;
- first MiB is excluded; all non-usable map types, including bootloader-reclaimable and ACPI-reclaimable memory, remain reserved;
- allocation returns distinct page-aligned physical addresses; free rejects unaligned, out-of-range, non-allocated and double-free requests;
- managed/free-page accounting and a boot-time two-page allocate/free self-test.

Current limitations: this is an early single-core allocator with no lock, no SMP safety, no page-table mapping API and no reclamation of reserved/reclaimable memory. The self-test validates allocator bookkeeping, not arbitrary physical-memory access.

## Kernel milestone 4: initial virtual memory manager (VMM)

Implemented in this branch and validated by BIOS/UEFI QEMU smoke tests:
- Limine HHDM request to access physical page-table and frame memory;
- active CR3/PML4 inspection without replacing the bootloader's current address space;
- selection of an unused high-half PML4 slot for a kernel-owned virtual region;
- four-level 4 KiB page-table creation using PMM-allocated frames;
- map, unmap and virtual-to-physical translation helpers;
- TLB invalidation with `invlpg` after mapping changes;
- self-test that maps a frame, writes/reads a 64-bit pattern, checks the physical translation, unmaps and frees the data frame.

Current limitations: only the allocator's own high-half region is accepted; only present and writable mappings are exposed; no user pages, NX/W^X policy, huge pages, page-table-frame reclamation, SMP synchronization or general page-fault recovery. Empty intermediate page tables are retained after unmapping.

## Next kernel milestones

1. **Kernel heap:** implement aligned allocation/free on PMM/VMM with split/coalesce behavior and robust tests.
2. Harden VMM permissions, page-table reclamation and page-fault diagnostics.
3. ACPI parsing, APIC/IOAPIC and PCI/PCIe enumeration.
4. Kernel threads, context switching, scheduler, user mode and system calls.
5. Block-device layer, storage drivers, VFS and filesystem.
6. Ethernet/network stack and constrained bootstrap-agent communication.
7. Installer, signed artifacts, recovery and device-bound authorization.

No compatibility or feature claim should be made until implemented and tested.
