# Project141 architecture

## 1. Project goal

Project141 is an experimental autonomous operating-system development and installation platform for x86-64 PCs. A target PC may have a completely blank HDD/SSD. It starts from a small independent bootstrap environment, discovers its hardware, connects to a remote AI server, receives a reviewed build plan and bootable artifacts, installs them only after explicit authorization, and reports boot/test results.

The AI server is remote. The target machine is not expected to host a large model and must remain useful when the network is unavailable.

## 2. Fixed project decisions

- CPU/platform: x86-64.
- Firmware: both UEFI and legacy BIOS.
- AI compute and orchestration: remote server.
- Target storage: initially blank HDD/SSD; installation is destructive and must be explicitly authorized.
- Bootstrap must be independent of the OS being built.

## 3. High-level components

```text
+-------------------------- REMOTE SERVER ---------------------------+
| AI gateway | planner | source generator | build workers | registry |
| policy     | test coordinator | artifact signer | session store   |
+-------------------------------+-----------------------------------+
                                | authenticated HTTPS API
                                |
+-------------------------------v-----------------------------------+
| TARGET PC                                                         |
| Firmware -> bootstrap -> hardware inventory -> local agent         |
|                                      |                             |
|                           signed plan/artifacts                    |
|                                      v                             |
|                       installer / disk writer                      |
|                                      |                             |
|                         bootloader + Project141 OS                  |
|                                      |                             |
|                         health report / test results                |
+--------------------------------------------------------------------+
```

### Bootstrap environment

A minimal, independently bootable environment. Its responsibilities are limited to:
- identify firmware mode (UEFI or BIOS);
- enumerate CPU, memory, PCI devices, storage and network interfaces;
- provide a network transport and a local diagnostic console;
- authenticate to the remote service;
- download and verify signed manifests and artifacts;
- stage installation and collect logs.

It must not depend on the target OS or overwrite a disk merely because it is detected.

### Local agent

A small privileged process running in the bootstrap environment. It executes a constrained set of typed operations: inventory, download, verify, partition-preview, write-authorized-image, reboot-request and report. It is not a general remote shell.

### Remote AI server

The server owns model execution, planning, source generation, compilation, test orchestration, artifact publication and session history. Model output is treated as untrusted input: it must pass schema validation, policy checks, build checks and artifact verification before the target agent can act on it.

### Operating system

The OS is developed incrementally. Initial milestones should produce a reproducible x86-64 kernel that can boot in both firmware modes, report basic hardware information and communicate with the remote service through a deliberately small driver/network stack or a documented bootstrap handoff.

## 4. Current kernel implementation status

The current `os/kernel` prototype boots the same freestanding x86-64 ELF through the pinned Limine v12.11.3 bridge on legacy BIOS and UEFI. It reports bootloader and firmware identity and the Limine memory map over COM1, and uses the supplied 32-bpp RGB framebuffer when available. The IDT has handlers for CPU exception vectors 0–31 and legacy PIC IRQ vectors 32–33. The 8259 PIC is remapped; only PIT IRQ0 and PS/2 keyboard IRQ1 are unmasked. PIT channel 0 drives a 100 Hz tick counter, while IRQ1 places scan codes into a bounded ring buffer consumed by the kernel loop. A minimal framebuffer command prompt supports HELP, INFO and CLEAR.

The initial PMM lives in `os/memory/pmm.c`. It uses a 2-bit state per 4 KiB frame (reserved/free/allocated), currently tracks physical addresses below 64 GiB, and exposes page allocation/free plus managed/free-page counters. Initialization admits only complete page frames from Limine `USABLE` entries and leaves the first MiB and every other memory-map type reserved. The allocator self-test allocates two distinct aligned frames, frees them and verifies that the free-page count is restored.

The initial VMM lives in `os/memory/vmm.c`. It requests Limine's HHDM, reads the active CR3 root, selects an unused high-half PML4 slot, and creates lower-level page tables from PMM frames. It supports 4 KiB page map, unmap and virtual-to-physical translation in its own reserved virtual region. The BIOS/UEFI smoke test maps a physical frame, writes and reads a pattern through the virtual address, checks the translation, unmaps the page and frees the data frame. CI requires `VMM_READY` and `VMM_SELFTEST_OK`.

ACPI discovery lives in `os/platform/acpi.c`. Limine supplies the RSDP; the parser validates its checksums, chooses XSDT when available (otherwise RSDT), validates root and child-table checksums, and parses the MADT. It records enabled-platform topology data currently exposed by MADT entries: local APIC physical address, processor records, IOAPIC records, interrupt-source overrides and the legacy-PIC compatibility flag. It does not yet map or program APIC MMIO registers, change interrupt routing, or reclaim ACPI memory. BIOS/UEFI smoke tests require `ACPI_READY` and `ACPI_MADT_READY`.

The initial kernel heap lives in `os/memory/heap.c`. It maps physical frames on demand into a dedicated range within the VMM region, starts with 16 pages, grows in page multiples up to 64 MiB, aligns allocations to 16 bytes, uses first-fit search, splits large free blocks and coalesces adjacent free blocks. `kfree` rejects null, out-of-range, invalid-header and double-free pointers. BIOS/UEFI tests exercise aligned allocations, data integrity, coalescing, dynamic growth with a 70 KiB request, and invalid/oversized requests; CI requires `HEAP_READY` and `HEAP_SELFTEST_OK`.

These are still early bring-up facilities. PMM/VMM/heap are single-core and have no locking, no user mappings, no NX/W^X policy, no huge pages, no intermediate page-table reclamation, and no release of ACPI/bootloader-reclaimable memory. The heap does not shrink or return pages to PMM. The kernel does not yet schedule tasks and has no user mode, PCI enumeration, storage, filesystem, network stack, USB HID, APIC/IOAPIC or production installer. The keyboard prompt is only a diagnostic interface, not the project's main development target.

## 5. Next kernel milestones

1. **VMM and heap hardening (next):** page permissions and NX/W^X where supported, page-fault diagnostics, page-table reclamation, heap shrink and stronger allocator tests.
2. **Platform discovery:** parse ACPI tables, enumerate PCI/PCIe devices, then introduce an appropriate interrupt controller (APIC/IOAPIC) and timer abstraction.
3. **Execution model:** kernel threads, context switching, scheduler, user mode and system calls.
4. **I/O foundation:** storage drivers, block layer, VFS and filesystem.
5. **Network and bootstrap agent:** Ethernet and network stack, authenticated remote protocol and constrained local agent.
6. **Installer and OS services:** signed artifacts, safe partition preview, device-bound authorization, installation, recovery and health reporting.

The immediate implementation target is PMM; the console will receive only maintenance-level changes while it remains useful for diagnostics.

## 6. Boot strategy

Use two firmware-specific first-stage paths converging on one common loader contract:

- UEFI: removable/fixed-media EFI application at the standard x86-64 fallback path, initially `EFI/BOOT/BOOTX64.EFI`.
- Legacy BIOS: boot-sector stage 1 followed by a bounded stage-2 loader. The first implementation should support a documented disk layout and avoid assuming modern BIOS extensions without checking them.

Both paths load the same kernel image format and pass the same versioned boot information structure: memory map, framebuffer (optional), firmware mode, ACPI RSDP, boot device, command line and module descriptors.

## 7. Storage and installation safety

The bootstrap must distinguish the boot medium, installation target and any attached data disks. Before writing:
1. collect stable device identity and capacity;
2. show the selected target and proposed partition table;
3. require a one-time authorization token bound to the session, device identity and plan digest;
4. re-check identity immediately before the first write;
5. write only the authorized target and verify written data;
6. preserve logs and report the result.

No unattended destructive install is allowed by default. A remote plan cannot itself grant consent. Never infer the target from “first disk”, device order or a drive letter.

## 8. Security boundaries

- TLS for transport; device enrollment uses a per-device identity and short-lived session credentials.
- Signed manifests and artifacts; verify hashes and signatures before execution or installation.
- No arbitrary shell command or unrestricted code execution endpoint.
- Typed, allow-listed agent operations with explicit arguments and bounded resource use.
- Separate model-generated proposals from policy-approved executable plans.
- Audit log records plan digest, artifact hashes, target identity, authorization and operation results.
- Secrets are never placed in source control or diagnostic logs.
- Recovery mode must remain available if a downloaded OS fails to boot.

## 9. Repository layout

- `bootstrap/`: firmware entry points and minimal boot environment.
- `agent/`: target-side service and constrained operation handlers.
- `protocol/`: versioned API schemas and wire contract.
- `ai-server/`: remote gateway, planner, build and artifact service.
- `os/bootloader/`, `os/kernel/`, `os/drivers/`, `os/memory/`, `os/filesystem/`, `os/userspace/`: operating system.
- `build/`: reproducible build definitions and toolchain notes.
- `tests/`: host tests, emulation, boot tests and hardware validation.
- `docs/`: architecture, decisions and operational guides.

## 10. Development principles

1. Make each milestone independently buildable and testable.
2. Keep the bootstrap smaller and more trusted than the OS it installs.
3. Prefer deterministic builds and content-addressed artifacts.
4. Test UEFI and BIOS paths separately, then test their shared handoff.
5. Never claim real-hardware compatibility from emulator-only tests.
6. Keep target-side operations observable, resumable where safe, and idempotent where possible.
