#!/usr/bin/env bash
# This script is checked out with LF endings via the repository .gitattributes.
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
BUILD_DIR="$ROOT/build/out"
TOOLS_DIR="$ROOT/build/tools"
LIMINE_DIR="$TOOLS_DIR/limine"
LIMINE_VERSION="12.11.3"
LIMINE_SHA256="1bd3116e73f58024abd4b288e6045aa5b2b74a3be5326820c7b06a0a9a6d30e6"
LIMINE_ARCHIVE="$TOOLS_DIR/limine-binary.tar.gz"

for tool in clang ld.lld curl tar sha256sum xorriso make cc python3; do
    command -v "$tool" >/dev/null 2>&1 || { echo "Missing required tool: $tool" >&2; exit 1; }
done

mkdir -p "$BUILD_DIR" "$TOOLS_DIR"
if [[ ! -x "$LIMINE_DIR/limine" ]]; then
    rm -rf "$LIMINE_DIR"
    mkdir -p "$LIMINE_DIR"
    curl --fail --location --retry 3 "https://github.com/Limine-Bootloader/Limine/releases/download/v${LIMINE_VERSION}/limine-binary.tar.gz" --output "$LIMINE_ARCHIVE"
    echo "${LIMINE_SHA256}  ${LIMINE_ARCHIVE}" | sha256sum --check -
    tar -xzf "$LIMINE_ARCHIVE" -C "$LIMINE_DIR" --strip-components=1
fi

if [[ ! -x "$LIMINE_DIR/limine" ]]; then
    echo "Building Limine host utility from the pinned binary package..."
    make -C "$LIMINE_DIR"
fi

if [[ ! -x "$LIMINE_DIR/limine" ]]; then
    echo "Limine host utility was not produced by make." >&2
    find "$LIMINE_DIR" -maxdepth 3 -type f -print >&2
    exit 1
fi

mkdir -p "$BUILD_DIR/obj" "$BUILD_DIR/iso_root/boot" "$BUILD_DIR/iso_root/EFI/BOOT"
python3 "$ROOT/build/create_workspace.py" "$BUILD_DIR/agent-workspace.bin"
cp "$BUILD_DIR/agent-workspace.bin" "$BUILD_DIR/iso_root/boot/agent-workspace.bin"
COMMON_CFLAGS=(--target=x86_64-elf -std=c11 -O2 -Wall -Wextra -Werror \
  -ffreestanding -fno-stack-protector -fno-pic -fno-pie \
  -mno-red-zone -mcmodel=kernel -mgeneral-regs-only \
  -mno-mmx -mno-sse -mno-sse2 \
  -I"$ROOT/os/kernel" -I"$ROOT/os/ai" -I"$ROOT/os/memory" -I"$ROOT/os/platform" -I"$ROOT/os/net" -I"$ROOT/os/agent" -I"$ROOT/os/storage")
KERNEL_TEST_CFLAGS=()
case "${PROJECT141_ENABLE_AHCI_WRITE_TEST:-0}" in
  0) ;;
  1) KERNEL_TEST_CFLAGS+=(-DP141_ENABLE_AHCI_WRITE_TEST=1) ;;
  *) echo "PROJECT141_ENABLE_AHCI_WRITE_TEST must be 0 or 1" >&2; exit 1 ;;
esac
case "${PROJECT141_ENABLE_STORAGE_JOURNAL_TEST:-0}" in
  0) ;;
  1)
    if [[ "${PROJECT141_ENABLE_AHCI_WRITE_TEST:-0}" != "1" ]]; then
      echo "Storage journal QEMU test requires PROJECT141_ENABLE_AHCI_WRITE_TEST=1" >&2
      exit 1
    fi
    KERNEL_TEST_CFLAGS+=(-DP141_ENABLE_STORAGE_JOURNAL_TEST=1)
    ;;
  *) echo "PROJECT141_ENABLE_STORAGE_JOURNAL_TEST must be 0 or 1" >&2; exit 1 ;;
esac
clang "${COMMON_CFLAGS[@]}" "${KERNEL_TEST_CFLAGS[@]}" -c "$ROOT/os/kernel/kernel.c" -o "$BUILD_DIR/obj/kernel.o"
clang "${COMMON_CFLAGS[@]}" -c "$ROOT/os/ai/provider.c" -o "$BUILD_DIR/obj/ai_provider.o"
clang "${COMMON_CFLAGS[@]}" -c "$ROOT/os/agent/agent.c" -o "$BUILD_DIR/obj/agent.o"
clang "${COMMON_CFLAGS[@]}" -c "$ROOT/os/agent/workspace.c" -o "$BUILD_DIR/obj/workspace.o"
clang "${COMMON_CFLAGS[@]}" -c "$ROOT/os/agent/audit.c" -o "$BUILD_DIR/obj/audit.o"
clang "${COMMON_CFLAGS[@]}" -c "$ROOT/os/agent/executor.c" -o "$BUILD_DIR/obj/executor.o"
clang "${COMMON_CFLAGS[@]}" -c "$ROOT/os/memory/pmm.c" -o "$BUILD_DIR/obj/pmm.o"
clang "${COMMON_CFLAGS[@]}" -c "$ROOT/os/memory/vmm.c" -o "$BUILD_DIR/obj/vmm.o"
clang "${COMMON_CFLAGS[@]}" -c "$ROOT/os/memory/heap.c" -o "$BUILD_DIR/obj/heap.o"
clang "${COMMON_CFLAGS[@]}" -c "$ROOT/os/platform/acpi.c" -o "$BUILD_DIR/obj/acpi.o"
clang "${COMMON_CFLAGS[@]}" -c "$ROOT/os/platform/pci.c" -o "$BUILD_DIR/obj/pci.o"
clang "${COMMON_CFLAGS[@]}" -c "$ROOT/os/platform/virtio_net.c" -o "$BUILD_DIR/obj/virtio_net.o"
clang "${COMMON_CFLAGS[@]}" -c "$ROOT/os/platform/virtio_blk.c" -o "$BUILD_DIR/obj/virtio_blk.o"
clang "${COMMON_CFLAGS[@]}" -c "$ROOT/os/platform/ahci.c" -o "$BUILD_DIR/obj/ahci.o"
clang "${COMMON_CFLAGS[@]}" -c "$ROOT/os/platform/disk_inventory.c" -o "$BUILD_DIR/obj/disk_inventory.o"
clang "${COMMON_CFLAGS[@]}" -c "$ROOT/os/storage/raw_journal.c" -o "$BUILD_DIR/obj/raw_journal.o"
clang "${COMMON_CFLAGS[@]}" -c "$ROOT/os/storage/ahci_block.c" -o "$BUILD_DIR/obj/ahci_block.o"
clang "${COMMON_CFLAGS[@]}" -c "$ROOT/os/storage/audit_journal.c" -o "$BUILD_DIR/obj/audit_journal.o"
clang "${COMMON_CFLAGS[@]}" -c "$ROOT/os/storage/agent_state_journal.c" -o "$BUILD_DIR/obj/agent_state_journal.o"
clang "${COMMON_CFLAGS[@]}" -I"$ROOT/os/net" -c "$ROOT/os/net/arp.c" -o "$BUILD_DIR/obj/arp.o"
clang "${COMMON_CFLAGS[@]}" -I"$ROOT/os/net" -c "$ROOT/os/net/ipv4.c" -o "$BUILD_DIR/obj/ipv4.o"
clang "${COMMON_CFLAGS[@]}" -I"$ROOT/os/net" -c "$ROOT/os/net/udp.c" -o "$BUILD_DIR/obj/udp.o"
clang "${COMMON_CFLAGS[@]}" -I"$ROOT/os/net" -c "$ROOT/os/net/dns.c" -o "$BUILD_DIR/obj/dns.o"
clang "${COMMON_CFLAGS[@]}" -I"$ROOT/os/net" -c "$ROOT/os/net/tcp.c" -o "$BUILD_DIR/obj/tcp.o"

ld.lld -nostdlib -static --build-id=none -z max-page-size=0x1000 \
  -T "$ROOT/os/kernel/linker.ld" "$BUILD_DIR/obj/kernel.o" "$BUILD_DIR/obj/ai_provider.o" "$BUILD_DIR/obj/agent.o" "$BUILD_DIR/obj/workspace.o" "$BUILD_DIR/obj/audit.o" "$BUILD_DIR/obj/executor.o" "$BUILD_DIR/obj/pmm.o" "$BUILD_DIR/obj/vmm.o" "$BUILD_DIR/obj/heap.o" "$BUILD_DIR/obj/acpi.o" "$BUILD_DIR/obj/pci.o" "$BUILD_DIR/obj/virtio_net.o" "$BUILD_DIR/obj/virtio_blk.o" "$BUILD_DIR/obj/ahci.o" "$BUILD_DIR/obj/disk_inventory.o" "$BUILD_DIR/obj/raw_journal.o" "$BUILD_DIR/obj/ahci_block.o" "$BUILD_DIR/obj/audit_journal.o" "$BUILD_DIR/obj/agent_state_journal.o" "$BUILD_DIR/obj/arp.o" "$BUILD_DIR/obj/ipv4.o" "$BUILD_DIR/obj/udp.o" "$BUILD_DIR/obj/dns.o" "$BUILD_DIR/obj/tcp.o" -o "$BUILD_DIR/kernel.elf"

cp "$BUILD_DIR/kernel.elf" "$BUILD_DIR/iso_root/boot/kernel.elf"
cp "$ROOT/bootstrap/limine.conf" "$BUILD_DIR/iso_root/limine.conf"
for asset in limine-bios.sys limine-bios-cd.bin limine-uefi-cd.bin BOOTX64.EFI; do
    [[ -f "$LIMINE_DIR/$asset" ]] || { echo "Required Limine asset missing: $asset" >&2; find "$LIMINE_DIR" -maxdepth 3 -type f -print >&2; exit 1; }
done
cp "$LIMINE_DIR/limine-bios.sys" "$BUILD_DIR/iso_root/"
cp "$LIMINE_DIR/limine-bios-cd.bin" "$BUILD_DIR/iso_root/"
cp "$LIMINE_DIR/limine-uefi-cd.bin" "$BUILD_DIR/iso_root/"
cp "$LIMINE_DIR/BOOTX64.EFI" "$BUILD_DIR/iso_root/EFI/BOOT/BOOTX64.EFI"

xorriso -as mkisofs -R -r -J -hfsplus -apm-block-size 2048 \
  -b limine-bios-cd.bin -no-emul-boot -boot-load-size 4 -boot-info-table \
  --efi-boot limine-uefi-cd.bin -efi-boot-part --efi-boot-image \
  --protective-msdos-label "$BUILD_DIR/iso_root" -o "$BUILD_DIR/project141.iso"

"$LIMINE_DIR/limine" bios-install "$BUILD_DIR/project141.iso"
sha256sum "$BUILD_DIR/kernel.elf" "$BUILD_DIR/project141.iso" > "$BUILD_DIR/SHA256SUMS"
echo "Build complete: $BUILD_DIR/kernel.elf and $BUILD_DIR/project141.iso"
