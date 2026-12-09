# Bootstrap environment

The bootstrap is the trusted, minimal environment used to start Project141 on a target PC before the target OS exists.

## Responsibilities

- Provide separate UEFI x86-64 and legacy BIOS entry paths.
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
2. UEFI hello-world loader with serial diagnostics.
3. BIOS stage-1/stage-2 loader with serial diagnostics.
4. Shared boot-info handoff.
5. Hardware inventory.
6. Network transport and protocol negotiation.
7. Artifact verification and non-destructive staging.
8. Explicitly authorized disk writer and recovery logic.

Implementation language and exact bootloader technology will be selected after the first build-toolchain spike, with preference for a small auditable trusted base.
