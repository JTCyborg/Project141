# Boot and installation flow

## Current boot prototype

The first implementation uses upstream Limine v12.11.3 as a temporary bootloader bridge. Limine supports x86-64 and both legacy BIOS and UEFI, and loads the same Project141 ELF kernel using the Limine boot protocol. The repository pins the binary release and verifies its SHA-256 digest before use.

- UEFI x86-64: the hybrid ISO includes `EFI/BOOT/BOOTX64.EFI` and an EFI El Torito image.
- Legacy BIOS: the hybrid ISO includes the BIOS El Torito image and `limine-bios.sys`; the build runs `limine bios-install` on the generated ISO.
- Kernel: one freestanding ELF64 entry point, with serial diagnostics on COM1.

This is a development bridge. It does not yet implement the final Project141-owned bootstrap, disk installer or remote agent.

## Common kernel handoff

The prototype uses the Limine boot protocol directly to request:
- bootloader name and version;
- firmware type;
- physical memory map.

The kernel checks the requested base protocol revision, prints the detected firmware and memory map, emits `PROJECT141_BOOT_OK`, and halts safely. The full Project141 boot-info ABI remains a separate versioned contract and will be introduced when the project-owned loader/agent boundary is implemented.

## Installation state machine (planned)

```text
POWER_ON
  -> FIRMWARE_BOOT
  -> BOOTSTRAP_READY
  -> HARDWARE_INVENTORY
  -> REMOTE_SESSION
  -> PLAN_RECEIVED
  -> PLAN_VALIDATED
  -> TARGET_PREVIEW
  -> USER_AUTHORIZATION
  -> TARGET_REVALIDATED
  -> INSTALL_STAGED
  -> INSTALL_WRITTEN
  -> INSTALL_VERIFIED
  -> REBOOT_REQUESTED
  -> OS_FIRST_BOOT
  -> HEALTH_REPORT
```

Any failure before authorization returns to diagnostics without writing the target. A failure during installation records the exact completed operations and enters recovery; it must not blindly restart destructive writes.

## Test matrix

| Area | UEFI | BIOS |
|---|---|---|
| Boot same x86-64 ELF kernel | Required | Required |
| Detect firmware type | Required | Required |
| Read memory map | Required | Required |
| Serial diagnostic output | Required | Required |
| Kernel boot marker | Required | Required |
| Install authorization gate | Planned | Planned |
| Recovery after interrupted write | Planned | Planned |

QEMU/OVMF validates the initial UEFI path. Legacy BIOS should be tested with QEMU's SeaBIOS. Passing emulation does not prove compatibility with physical firmware.
