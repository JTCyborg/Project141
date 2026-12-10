# Project141 Native Agent and Storage Roadmap

## Current architecture (implemented)

Project141 is a freestanding x86-64 kernel booted through Limine on BIOS and UEFI. The native agent runs inside the kernel; it is not a pre-kernel ROM agent and does not depend on BIOS runtime services.

Implemented and exercised in QEMU:
- Limine handoff, serial/framebuffer console, memory map, PMM, VMM and heap.
- PCI discovery, AHCI SATA IDENTIFY and sector reads, VirtIO Block sector reads.
- VirtIO network, DHCP, ARP, IPv4, ICMP, DNS and minimal TCP transport to the host gateway.
- Gateway health, session creation, plan/task exchange and bounded source proposals into a RAM workspace.
- Fixed-capacity RAM audit records and validation tests.

Important limitations:
- The native kernel does not yet execute arbitrary build/test jobs.
- The current TCP implementation is intentionally minimal and is not a production TCP stack.
- The RAM workspace and audit are volatile until persistent storage is mounted.
- TLS is not implemented. Do not describe the current gateway transport as production-secure over untrusted networks.

## Current storage implementation

### Disk discovery
- `os/platform/ahci.c`: AHCI IDENTIFY, capacity/model/serial and sector read/write/flush primitives.
- `os/platform/virtio_blk.c`: VirtIO Block read-only driver.
- `os/platform/disk_inventory.c`: read-only MBR/GPT metadata classifier.
- Inventory reads only LBA 0 and LBA 1. GPT CRC verification and full partition-array validation remain future work.
- An absent partition table is not evidence that the rest of the disk is empty or safe to overwrite.

### Append-only raw journal core
- `os/storage/raw_journal.c` and `.h`: bounded, sector-aligned append-only journal with two alternating superblocks.
- Superblocks contain version, exact extent, generation, next sequence/sector and CRC32.
- Record writes are flushed before publishing the next superblock. A power loss before superblock publication leaves an uncommitted tail record ignored on mount.
- Mount is read-only and validates the committed record sequence and payload/header CRCs.
- `p141_journal_read` reads validated records.
- `p141_journal_format` is an explicit destructive initialization call; it must only be invoked after the exact disk identity and extent have been reviewed and the extent is confirmed disposable.
- `os/storage/ahci_block.c` binds an identified AHCI SATA port to the journal block-device interface. Binding itself performs no writes.
- VirtIO Block remains read-only and is not yet a journal target.

### Journal layout
The caller supplies an explicit LBA extent. The journal does not claim or discover free space itself.

| Relative sector | Purpose |
|---|---|
| 0 | Superblock A |
| 1 | Superblock B |
| 2 onward | Append-only records, one sector per record |

The current record payload limit is 480 bytes. The current implementation does not reclaim space, resize the extent, or provide a general-purpose filesystem.

## Next engineering stages

1. **Finish storage validation**
   - Run C unit tests and QEMU BIOS/UEFI smoke with the read-only disk inventory.
   - Exercise journal format, append, remount, record read and CRC corruption detection using an in-memory block device.
   - Add fault-injection tests around record flush and alternating-superblock publication.
   - Do not enable physical-disk formatting or writes during normal boot.

2. **Persistent agent state**
   - Define versioned records for audit events, workspace checkpoints, task-plan state and session resume metadata.
   - Add a bounded serializer/deserializer with explicit schema versions and CRC validation.
   - Persist only after the user/admin explicitly selects an approved extent.

3. **Safe extent selection**
   - Add complete MBR/GPT validation, including CRCs and backup GPT.
   - Inspect candidate extents read-only; do not infer free space from zero-filled sectors alone.
   - Require exact device identity, capacity, LBA start/end and explicit authorization before initializing any physical extent.
   - Never rewrite LBA 0, LBA 1, partition tables, filesystem metadata or unknown occupied ranges.

4. **Agent integration**
   - Restore persistent audit/workspace state after journal mount.
   - Checkpoint task progress only after a committed journal record.
   - Report storage unavailable/read-only rather than silently falling back to destructive initialization.

5. **Native job execution**
   - Replace `proposal_only` as the terminal execution mode with a typed, authenticated job protocol.
   - Keep build/test execution isolated on the gateway/worker until a kernel-native executor and sandbox exist.
   - Transfer bounded artifacts and structured diagnostics; never accept arbitrary shell text from model output.

6. **Recovery and acceptance**
   - Test interrupted writes, invalid superblocks, corrupted records, full journal, device removal and reboot recovery.
   - Run BIOS and UEFI QEMU acceptance tests on disposable images.
   - Test physical devices only after the user approves a specific disk and exact LBA extent.

## Non-goals for the current stage
- Automatically partitioning or formatting disks.
- Automatically choosing an apparently empty region on a user's real disk.
- Replacing an existing filesystem or bootloader.
- Claiming full filesystem, production TCP/TLS or autonomous native build support before implemented and tested.
