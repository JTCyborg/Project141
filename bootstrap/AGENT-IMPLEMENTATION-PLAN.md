# Project141 Native Agent and Persistent Storage Roadmap

## Verified current state

Project141 is a freestanding x86-64 kernel booted through Limine on legacy BIOS and UEFI. The native agent runs in the kernel; Limine is only the bootloader.

Implemented and exercised in QEMU:
- Kernel handoff, serial/framebuffer console, PMM, VMM, heap, ACPI/MADT, IDT/IRQ/PIT and PCI discovery.
- AHCI SATA IDENTIFY and sector read/write/flush primitives. Writes are disabled in ordinary builds; CI enables guarded writes only against disposable test images.
- VirtIO Block discovery and sector reads; the driver remains read-only.
- Read-only disk inventory currently examines LBA 0 and LBA 1 and classifies MBR/GPT signatures. GPT CRC and complete partition-array validation are not implemented.
- VirtIO networking, DHCP, ARP, IPv4, ICMP, DNS and a deliberately minimal TCP path to the host gateway.
- Gateway health, session creation, plan/task exchange and bounded source proposals into a RAM workspace.
- Fixed-capacity volatile audit records.
- Raw journal core with read-only mount, explicit format, append, flush, CRC validation and recovery tests on disposable/in-memory media.

## Critical storage safety rules

- Unknown layout, no MBR entries, no GPT signature, or zero-filled sectors do not prove that a disk is empty or that any LBA range is free.
- Never automatically partition, format, install a bootloader, or initialize a journal on an unidentified or user-owned disk.
- Never write LBA 0, LBA 1, partition tables, filesystem metadata, or unknown occupied ranges.
- Any physical journal initialization requires a reviewed device identity, exact inclusive LBA range, capacity, and explicit user approval for that specific range.
- Normal boot remains read-only. CI write tests must use generated disposable images with test markers.

## Next implementation sequence

1. **Inspect disk inventory interfaces** — review disk_inventory, AHCI IDENTIFY information, and VirtIO Block capacity/read APIs. Record exactly what is observed and what remains unknown.
2. **Inspect journal interfaces** — review raw journal, AHCI block adapter, and audit journal APIs; document extent validation, commit ordering, flush behavior, and failure semantics.
3. **Design persistent agent state** — define versioned bounded records for audit events, workspace checkpoints, task-plan progress, and session-resume metadata. Respect the 480-byte journal payload limit and never serialize native C structs directly.
4. **Propose a state codec** — implement bounded encode/decode routines with explicit little-endian fields, schema versions, length checks, sequence checks, and CRC validation. This is a source proposal until built and tested.
5. **Inspect agent lifecycle** — trace task selection, workspace updates, audit append, and plan advancement in the supplied agent sources. Identify exact safe checkpoint boundaries.
6. **Design checkpoint transactions** — specify when a checkpoint becomes committed, how incomplete tails are ignored, and how recovery avoids replaying already committed task results.
7. **Propose agent/journal integration** — mount only a caller-supplied approved extent; restore validated state; commit checkpoints after task transitions. If no approved extent exists, report persistence unavailable and continue without writes.
8. **Validate in disposable environments** — run C unit tests, kernel build, and BIOS/UEFI QEMU tests using only generated disposable disk images. Include corruption, interrupted commit, full journal, and reboot recovery cases.
9. **Add controlled host job execution** — until a kernel-native sandbox exists, build/test jobs must run through a trusted host worker using fixed named jobs, isolated workspaces, timeouts, output caps, and no model-supplied shell commands.

## Current limitations

- The native kernel does not execute arbitrary build/test jobs. The host worker is a separate development helper, not a kernel executor.
- The current TCP implementation is minimal and not a production TCP stack.
- TLS is not implemented; do not treat the current gateway transport as secure on untrusted networks.
- The RAM workspace and audit are volatile until an explicitly approved persistent extent is mounted.
- The journal is a bounded raw-record store, not a general-purpose filesystem. It does not discover free space, reclaim records, or resize itself.
- VirtIO Block is read-only; journal writes currently use the AHCI adapter.

## Acceptance criteria

- Disk identity and inventory are reported without inferring free space from missing partition tables or zero data.
- Journal unit tests cover formatting, append, remount, CRC failures, torn/uncommitted tails, full capacity, and failed flush/publication.
- Persistent state decoding rejects unknown versions, invalid lengths, invalid sequences, and CRC mismatches without mutating live state.
- BIOS and UEFI smoke tests pass on disposable images.
- No physical disk is formatted or written without explicit approval for the exact device and LBA extent.
