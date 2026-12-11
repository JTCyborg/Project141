#!/usr/bin/env bash
set -euo pipefail

ISO="${1:-build/out/project141.iso}"
LOG_DIR="${2:-build/out/test-logs}"
mkdir -p "$LOG_DIR"
LOG="$LOG_DIR/qemu-network.log"

command -v qemu-system-x86_64 >/dev/null 2>&1 || {
    echo "ERROR: qemu-system-x86_64 is required" >&2
    exit 1
}
test -f "$ISO" || {
    echo "ERROR: ISO not found: $ISO" >&2
    exit 1
}

rm -f "$LOG"
echo "[1/3] Starting Project141 with QEMU user-mode networking..."
set +e
timeout --kill-after=2s 25s qemu-system-x86_64 \
    -machine q35 -m 256M -cdrom "$ISO" -boot d \
    -display none -serial "file:$LOG" -monitor none \
    -netdev user,id=net0 \
    -device virtio-net-pci,netdev=net0,disable-modern=on
QEMU_STATUS=$?
set -e

echo "[2/3] Checking network initialization and DHCP..."
if ! grep -q "DHCP_ACK_RX" "$LOG"; then
    echo "ERROR: Project141 did not complete DHCP."
    echo "----- serial log -----"
    cat "$LOG"
    exit 1
fi

echo "[3/3] Network smoke test passed."
grep -E "VIRTIO_NET|DHCP_(DISCOVER|OFFER|REQUEST|ACK)_|ARP_REPLY_RX" "$LOG" || true
echo "QEMU exit status: $QEMU_STATUS (timeout is expected for this smoke test)."
echo "Full log: $LOG"
