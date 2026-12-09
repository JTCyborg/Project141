# Bootstrap environment

The bootstrap is the trusted, minimal environment used to start Project141 on a target PC before the target OS exists.

## Current prototype status

The first kernel prototype currently uses the upstream Limine bootloader v12.11.3 to exercise both x86-64 legacy BIOS and UEFI boot paths through one ELF kernel entry point. The hybrid ISO contains the BIOS boot image and the UEFI x64 fallback application. This is a development bridge, not yet the final Project141 bootstrap or installer.

## Responsibilities planned for the independent bootstrap

- Identify firmware mode and inventory CPU, RAM, ACPI, PCI, storage and network devices.
- Offer serial-console diagnostics and a recovery mode.
- Establish authenticated communication with the remote server.
- Verify signed manifests and artifact hashes.
- Preview disk changes and enforce explicit, device-bound authorization before any destructive write.

## Non-goals

- No general-purpose desktop environment.
- No large local AI model.
- No arbitrary remote shell.
- No automatic disk formatting based only on device order.
- No dependency on the installed Project141 kernel.

## Planned implementation order

1. Reproducible cross-toolchain and QEMU test setup.
2. **Current:** minimal x86-64 ELF kernel booting through BIOS and UEFI, with serial diagnostics.
3. Replace the temporary bootloader bridge only when a Project141-owned loader provides a concrete benefit.
4. Implement the shared boot-info handoff and hardware inventory.
5. Network transport and protocol negotiation.
6. Artifact verification and non-destructive staging.
7. Explicitly authorized disk writer and recovery logic.
