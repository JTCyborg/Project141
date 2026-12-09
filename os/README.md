# Project141 operating system

The operating system is a new x86-64 system developed incrementally by the remote build pipeline.

## Initial kernel milestone

- Boot from both UEFI and legacy BIOS through the common boot-info contract.
- Enter x86-64 long mode and establish a known-good stack.
- Initialize serial output for deterministic diagnostics.
- Validate and report the memory map.
- Discover ACPI tables when available.
- Halt safely on fatal errors.

Later milestones add physical/virtual memory management, interrupt controllers, timers, PCI enumeration, storage, filesystem, networking, process model and user space. No compatibility or feature claim should be made until implemented and tested.
