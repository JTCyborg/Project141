#!/usr/bin/env bash
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
ISO="$ROOT/build/out/project141.iso"
LOG_DIR="$ROOT/build/out/test-logs"
OVMF_CODE="${OVMF_CODE:-/usr/share/OVMF/OVMF_CODE.fd}"

command -v qemu-system-x86_64 >/dev/null 2>&1 || { echo "qemu-system-x86_64 is required" >&2; exit 1; }
command -v timeout >/dev/null 2>&1 || { echo "timeout is required" >&2; exit 1; }
[[ -f "$ISO" ]] || { echo "ISO not found; run make first: $ISO" >&2; exit 1; }
[[ -f "$OVMF_CODE" ]] || { echo "OVMF firmware not found: $OVMF_CODE" >&2; exit 1; }

mkdir -p "$LOG_DIR"
run_case() {
    local name="$1"
    shift
    local log="$LOG_DIR/$name.log"
    rm -f "$log"
    set +e
    timeout 12s qemu-system-x86_64 -machine q35 -m 256M -cdrom "$ISO" -boot d \
        -display none -serial "file:$log" -monitor none -no-reboot -no-shutdown "$@"
    local status=$?
    set -e
    if [[ $status -ne 0 && $status -ne 124 ]]; then
        echo "$name: QEMU exited unexpectedly with status $status" >&2
        cat "$log" >&2 || true
        return 1
    fi
    if ! grep -q "PROJECT141_BOOT_OK" "$log"; then
        echo "$name: boot marker not found in serial output" >&2
        cat "$log" >&2 || true
        return 1
    fi
    echo "$name: PASS"
}
run_case "seabios"
run_case "ovmf-uefi" -bios "$OVMF_CODE"
echo "BIOS and UEFI smoke tests passed."
