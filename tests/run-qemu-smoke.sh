#!/usr/bin/env bash
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
ISO="$ROOT/build/out/project141.iso"
LOG_DIR="$ROOT/build/out/test-logs"
OVMF_CODE="${OVMF_CODE:-}"
OVMF_VARS="${OVMF_VARS:-}"

command -v qemu-system-x86_64 >/dev/null 2>&1 || { echo "qemu-system-x86_64 is required" >&2; exit 1; }
command -v timeout >/dev/null 2>&1 || { echo "timeout is required" >&2; exit 1; }
[[ -f "$ISO" ]] || { echo "ISO not found; run make first: $ISO" >&2; exit 1; }

if [[ -z "$OVMF_CODE" ]]; then
    for candidate in /usr/share/OVMF/OVMF_CODE.fd /usr/share/OVMF/OVMF_CODE_4M.fd /usr/share/edk2/ovmf/OVMF_CODE.fd; do
        if [[ -f "$candidate" ]]; then OVMF_CODE="$candidate"; break; fi
    done
fi
if [[ -z "$OVMF_CODE" || ! -f "$OVMF_CODE" ]]; then
    OVMF_CODE="$(find /usr/share -type f -name 'OVMF_CODE*.fd' -print -quit 2>/dev/null || true)"
fi
[[ -n "$OVMF_CODE" && -f "$OVMF_CODE" ]] || {
    echo "OVMF_CODE firmware image not found. Set OVMF_CODE to its path." >&2
    exit 1
}

if [[ -z "$OVMF_VARS" ]]; then
    vars_candidate="${OVMF_CODE/OVMF_CODE/OVMF_VARS}"
    [[ -f "$vars_candidate" ]] && OVMF_VARS="$vars_candidate"
fi
if [[ -z "$OVMF_VARS" || ! -f "$OVMF_VARS" ]]; then
    OVMF_VARS="$(find /usr/share -type f -name 'OVMF_VARS*.fd' -print -quit 2>/dev/null || true)"
fi
[[ -n "$OVMF_VARS" && -f "$OVMF_VARS" ]] || {
    echo "OVMF_VARS firmware image not found. Set OVMF_VARS to its path." >&2
    exit 1
}

mkdir -p "$LOG_DIR"
# Two independent disposable, unpartitioned images exercise both storage
# transports. QEMU cannot acquire a writable lock on one image twice. The AHCI
# image is seeded with two test-only signatures at LBA 7; only when both match
# does the kernel write and verify the known disposable sector at LBA 8. The
# VirtIO block path remains read-only. Never substitute a user disk here.
VIRTIO_TEST_DISK="$LOG_DIR/virtio-storage-test.raw"
AHCI_TEST_DISK="$LOG_DIR/ahci-storage-test.raw"
truncate -s 16M "$VIRTIO_TEST_DISK"
truncate -s 16M "$AHCI_TEST_DISK"
printf 'P141_AHCI_LBA7_READ_TEST' | dd of="$AHCI_TEST_DISK" bs=1 seek=$((7 * 512)) conv=notrunc status=none
printf 'P141_AHCI_WRITE_TEST_GUARD' | dd of="$AHCI_TEST_DISK" bs=1 seek=$((7 * 512 + 128)) conv=notrunc status=none
run_case() {
    local name="$1"
    local journal_expect="$2"
    shift 2
    local log="$LOG_DIR/$name.log"
    rm -f "$log"
    set +e
    timeout --kill-after=2s 8s qemu-system-x86_64 -machine q35 -m 256M -cdrom "$ISO" -boot d \
        -display none -vga std -serial "file:$log" -monitor none -no-reboot -no-shutdown \
        -drive "if=none,id=virtio_test,format=raw,file=$VIRTIO_TEST_DISK" \
        -device virtio-blk-pci,disable-modern=on,drive=virtio_test \
        -device ich9-ahci,id=ahci \
        -drive "if=none,id=ahci_test,format=raw,file=$AHCI_TEST_DISK" \
        -device ide-hd,drive=ahci_test,bus=ahci.0 "$@"
    local status=$?
    set -e
    if [[ $status -ne 0 && $status -ne 124 && $status -ne 137 ]]; then
        echo "$name: QEMU exited unexpectedly with status $status" >&2
        cat "$log" >&2 || true
        return 1
    fi
    if ! grep -q "FRAMEBUFFER_CONSOLE_OK" "$log"; then
        echo "$name: framebuffer console marker not found in serial output" >&2
        cat "$log" >&2 || true
        return 1
    fi
    if ! grep -q "PROJECT141_BOOT_OK" "$log"; then
        echo "$name: boot marker not found in serial output" >&2
        cat "$log" >&2 || true
        return 1
    fi

    if ! grep -q "AHCI_READY" "$log"; then
        echo "$name: AHCI controller did not initialize" >&2
        cat "$log" >&2 || true
        return 1
    fi
    if ! grep -Eq 'AHCI_PORT .*identified=0x0*1 sectors=0x0*[1-9A-Fa-f][0-9A-Fa-f]*' "$log"; then
        echo "$name: AHCI SATA IDENTIFY did not return a nonzero capacity" >&2
        cat "$log" >&2 || true
        return 1
    fi
    if ! grep -q "AHCI_LBA7_READ_OK bytes=0x200 marker=1" "$log"; then
        echo "$name: AHCI SATA sector read did not return the expected LBA 7 data" >&2
        cat "$log" >&2 || true
        return 1
    fi
    if ! grep -q "DISK_INVENTORY bus=ahci .*layout=unknown" "$log"; then
        echo "$name: AHCI read-only disk inventory did not classify the blank fixture as unknown" >&2
        cat "$log" >&2 || true
        return 1
    fi
    if ! grep -q "DISK_INVENTORY bus=virtio-blk .*layout=unknown" "$log"; then
        echo "$name: VirtIO read-only disk inventory did not classify the blank fixture as unknown" >&2
        cat "$log" >&2 || true
        return 1
    fi
    if [[ "${PROJECT141_ENABLE_STORAGE_JOURNAL_TEST:-0}" == "1" ]]; then
        if [[ "$journal_expect" == "format" ]]; then
            if ! grep -q "P141_JOURNAL_FORMAT_OK" "$log" ||
               ! grep -Eq "P141_JOURNAL_INITIAL_COMMIT_OK records=0x0*1" "$log"; then
                echo "$name: journal initial format/commit failed" >&2
                cat "$log" >&2 || true
                return 1
            fi
        else
            if ! grep -Eq "P141_JOURNAL_RECOVERY_OK records=0x0*1" "$log" ||
               ! grep -Eq "P141_JOURNAL_RECOVERY_COMMIT_OK records=0x0*2" "$log"; then
                echo "$name: journal recovery/commit failed" >&2
                cat "$log" >&2 || true
                return 1
            fi
        fi
    fi
    if [[ "${PROJECT141_ENABLE_AHCI_WRITE_TEST:-0}" == "1" ]]; then
        if ! grep -q "AHCI_LBA8_WRITE_READ_OK bytes=0x200" "$log"; then
            echo "$name: AHCI SATA write/read verification failed on disposable test image" >&2
            cat "$log" >&2 || true
            return 1
        fi
    else
        if ! grep -q "AHCI_WRITE_TEST_SKIPPED reason=build-disabled" "$log"; then
            echo "$name: default build did not keep AHCI writes disabled" >&2
            cat "$log" >&2 || true
            return 1
        fi
    fi
    if ! grep -q "VIRTIO_BLOCK_READY" "$log"; then
        echo "$name: VirtIO block driver did not initialize" >&2
        cat "$log" >&2 || true
        return 1
    fi
    if ! grep -q "VIRTIO_BLOCK_LBA0_READ_OK" "$log"; then
        echo "$name: VirtIO block LBA 0 read test failed" >&2
        cat "$log" >&2 || true
        return 1
    fi
    if ! grep -q "PMM_READY" "$log"; then
        echo "$name: physical memory manager initialization marker not found" >&2
        cat "$log" >&2 || true
        return 1
    fi
    if ! grep -q "VMM_READY" "$log"; then
        echo "$name: virtual memory manager initialization marker not found" >&2
        cat "$log" >&2 || true
        return 1
    fi
    if ! grep -q "ACPI_READY" "$log"; then
        echo "$name: ACPI table discovery marker not found" >&2
        cat "$log" >&2 || true
        return 1
    fi
    if ! grep -q "ACPI_MADT_READY" "$log"; then
        echo "$name: ACPI MADT discovery marker not found" >&2
        cat "$log" >&2 || true
        return 1
    fi
    if ! grep -q "HEAP_READY" "$log"; then
        echo "$name: kernel heap initialization marker not found" >&2
        cat "$log" >&2 || true
        return 1
    fi
    if ! grep -q "HEAP_SELFTEST_OK" "$log"; then
        echo "$name: kernel heap self-test failed" >&2
        cat "$log" >&2 || true
        return 1
    fi
    if ! grep -q "VMM_SELFTEST_OK" "$log"; then
        echo "$name: virtual mapping self-test failed" >&2
        cat "$log" >&2 || true
        return 1
    fi
    if ! grep -q "PMM_SELFTEST_OK" "$log"; then
        echo "$name: physical page allocator self-test failed" >&2
        cat "$log" >&2 || true
        return 1
    fi
    if ! grep -q "PIC_IRQ0_IRQ1_READY" "$log"; then
        echo "$name: PIC/PIT initialization marker not found in serial output" >&2
        cat "$log" >&2 || true
        return 1
    fi
    if ! grep -q "PIT_IRQ0_DELIVERED" "$log"; then
        echo "$name: timer IRQ0 was not delivered" >&2
        cat "$log" >&2 || true
        return 1
    fi
    grep -E 'VIRTIO_BLOCK_READY|VIRTIO_BLOCK_LBA0_READ_OK|AHCI_READY|AHCI_PORT|AHCI_LBA7_READ_OK|AHCI_LBA8_WRITE_READ_OK' "$log" || true
    echo "$name: PASS"
}

run_case "seabios-first" "format"
run_case "seabios-recovery" "recovery"
cp "$OVMF_VARS" "$LOG_DIR/OVMF_VARS.fd"
AHCI_TEST_DISK_UEFI="$LOG_DIR/ahci-storage-test-uefi.raw"
truncate -s 16M "$AHCI_TEST_DISK_UEFI"
printf 'P141_AHCI_LBA7_READ_TEST' | dd of="$AHCI_TEST_DISK_UEFI" bs=1 seek=$((7 * 512)) conv=notrunc status=none
printf 'P141_AHCI_WRITE_TEST_GUARD' | dd of="$AHCI_TEST_DISK_UEFI" bs=1 seek=$((7 * 512 + 128)) conv=notrunc status=none
AHCI_TEST_DISK="$AHCI_TEST_DISK_UEFI"
run_case "ovmf-uefi-first" "format" \
    -drive "if=pflash,format=raw,readonly=on,file=$OVMF_CODE" \
    -drive "if=pflash,format=raw,file=$LOG_DIR/OVMF_VARS.fd"
run_case "ovmf-uefi-recovery" "recovery" \
    -drive "if=pflash,format=raw,readonly=on,file=$OVMF_CODE" \
    -drive "if=pflash,format=raw,file=$LOG_DIR/OVMF_VARS.fd"

run_provider_console_test() {
    local log="$LOG_DIR/provider-console.log"
    local monitor="$LOG_DIR/provider-console.sock"
    rm -f "$log" "$monitor"
    qemu-system-x86_64 -machine q35 -m 256M -cdrom "$ISO" -boot d \
        -display none -vga std -serial "file:$log" \
        -monitor "unix:$monitor,server,nowait" -no-reboot -no-shutdown &
    local qemu_pid=$!
    local booted=0
    for _ in $(seq 1 120); do
        if grep -q "PROJECT141_BOOT_OK" "$log" 2>/dev/null; then
            booted=1
            break
        fi
        if ! kill -0 "$qemu_pid" 2>/dev/null; then break; fi
        sleep 0.1
    done
    if [[ "$booted" != "1" ]]; then
        kill "$qemu_pid" 2>/dev/null || true
        wait "$qemu_pid" 2>/dev/null || true
        echo "provider-console: kernel did not reach interactive boot" >&2
        cat "$log" >&2 || true
        return 1
    fi
    if ! python3 - "$monitor" <<'PY'
import socket
import sys
import time

path = sys.argv[1]
connection = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
connection.settimeout(3)
for attempt in range(50):
    try:
        connection.connect(path)
        break
    except OSError:
        if attempt == 49:
            raise
        time.sleep(0.1)
time.sleep(0.1)
for _ in range(5):
    connection.sendall(b"sendkey down\n")
    time.sleep(0.08)
connection.sendall(b"sendkey ret\n")
time.sleep(0.2)
connection.close()
PY
    then
        kill "$qemu_pid" 2>/dev/null || true
        wait "$qemu_pid" 2>/dev/null || true
        echo "provider-console: failed to send keyboard input" >&2
        cat "$log" >&2 || true
        return 1
    fi
    sleep 0.4
    kill "$qemu_pid" 2>/dev/null || true
    wait "$qemu_pid" 2>/dev/null || true
    if ! grep -q "AI_PROVIDER_PROFILE_INVALID provider=ANTHROPIC" "$log"; then
        echo "provider-console: Anthropic selection did not reach profile validation" >&2
        cat "$log" >&2 || true
        return 1
    fi
    if grep -q "AI_PROVIDER_SELECTED id=ANTHROPIC" "$log"; then
        echo "provider-console: cloud provider was incorrectly activated without an API key" >&2
        cat "$log" >&2 || true
        return 1
    fi
    echo "provider-console: PASS (keyboard selected Anthropic; missing API key correctly blocked connection)"
}

run_provider_console_test

echo "BIOS and UEFI smoke tests passed."
