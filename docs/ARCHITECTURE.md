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

## 4. Boot strategy

Use two firmware-specific first-stage paths converging on one common loader contract:

- UEFI: removable/fixed-media EFI application at the standard x86-64 fallback path, initially `EFI/BOOT/BOOTX64.EFI`.
- Legacy BIOS: boot-sector stage 1 followed by a bounded stage-2 loader. The first implementation should support a documented disk layout and avoid assuming modern BIOS extensions without checking them.

Both paths load the same kernel image format and pass the same versioned boot information structure: memory map, framebuffer (optional), firmware mode, ACPI RSDP, boot device, command line and module descriptors.

## 5. Storage and installation safety

The bootstrap must distinguish the boot medium, installation target and any attached data disks. Before writing:
1. collect stable device identity and capacity;
2. show the selected target and proposed partition table;
3. require a one-time authorization token bound to the session, device identity and plan digest;
4. re-check identity immediately before the first write;
5. write only the authorized target and verify written data;
6. preserve logs and report the result.

No unattended destructive install is allowed by default. A remote plan cannot itself grant consent. Never infer the target from “first disk”, device order or a drive letter.

## 6. Security boundaries

- TLS for transport; device enrollment uses a per-device identity and short-lived session credentials.
- Signed manifests and artifacts; verify hashes and signatures before execution or installation.
- No arbitrary shell command or unrestricted code execution endpoint.
- Typed, allow-listed agent operations with explicit arguments and bounded resource use.
- Separate model-generated proposals from policy-approved executable plans.
- Audit log records plan digest, artifact hashes, target identity, authorization and operation results.
- Secrets are never placed in source control or diagnostic logs.
- Recovery mode must remain available if a downloaded OS fails to boot.

## 7. Repository layout

- `bootstrap/`: firmware entry points and minimal boot environment.
- `agent/`: target-side service and constrained operation handlers.
- `protocol/`: versioned API schemas and wire contract.
- `ai-server/`: remote gateway, planner, build and artifact service.
- `os/bootloader/`, `os/kernel/`, `os/drivers/`, `os/memory/`, `os/filesystem/`, `os/userspace/`: operating system.
- `build/`: reproducible build definitions and toolchain notes.
- `tests/`: host tests, emulation, boot tests and hardware validation.
- `docs/`: architecture, decisions and operational guides.

## 8. Development principles

1. Make each milestone independently buildable and testable.
2. Keep the bootstrap smaller and more trusted than the OS it installs.
3. Prefer deterministic builds and content-addressed artifacts.
4. Test UEFI and BIOS paths separately, then test their shared handoff.
5. Never claim real-hardware compatibility from emulator-only tests.
6. Keep target-side operations observable, resumable where safe, and idempotent where possible.
