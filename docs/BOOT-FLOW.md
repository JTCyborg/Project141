# Boot and installation flow

## Firmware paths

### UEFI x86-64

1. Firmware loads `EFI/BOOT/BOOTX64.EFI` from the selected boot medium.
2. The EFI bootstrap validates its own configuration and discovers the system memory map, ACPI RSDP, GOP framebuffer (if available), block devices and network interfaces.
3. Before leaving boot services, the loader prepares the common Project141 boot-information structure and kernel/modules.
4. The loader exits boot services and transfers control to the common kernel entry point.

The first implementation should use a documented EFI loader interface and preserve the final memory map. Runtime services are optional and must not be required by the kernel.

### Legacy BIOS x86

1. BIOS loads the boot sector from the selected boot medium.
2. Stage 1 performs only bounded disk reads and loads stage 2 from documented sectors or a filesystem understood by the loader.
3. Stage 2 verifies the kernel image, gathers available memory/firmware data and transfers control to protected/long mode.
4. Stage 2 supplies the same logical boot-information fields as the UEFI path, marking unavailable fields explicitly.

BIOS support must include explicit checks for INT 13h extensions and available memory. Do not silently assume that every BIOS exposes identical facilities.

## Common handoff contract

The two loader paths must converge on one versioned handoff contract. Required fields:
- magic and structure version;
- firmware type (UEFI or BIOS);
- physical memory map and descriptor size;
- ACPI RSDP address when found;
- framebuffer descriptor when available;
- boot drive/device identity;
- kernel command line;
- module list with physical ranges and hashes.

All addresses and lengths are validated by the kernel before use. The structure must be documented in `protocol/boot-info.md` before the first kernel/loader integration.

## Network and remote session

The bootstrap brings up a supported network interface, obtains connectivity using a small documented configuration path, validates server TLS identity and enrolls the device. It then exchanges protocol-version and capability information. Network failure must leave the machine in a diagnostic/recovery state, not in a partially written installation.

## Installation state machine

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
| Boot from virtual disk | Required | Required |
| Detect CPU and RAM | Required | Required |
| ACPI discovery | Required | Best effort |
| Serial diagnostic output | Required | Required |
| Common boot-info validation | Required | Required |
| Kernel hello/serial output | Required | Required |
| Install authorization gate | Required | Required |
| Recovery after interrupted write | Required | Required |

QEMU/OVMF can validate the initial UEFI path. Legacy BIOS should be tested with QEMU's SeaBIOS. Passing emulation does not prove compatibility with physical firmware.
