#!/usr/bin/env python3
"""Create a small, deterministic source snapshot for the native boot agent."""
from pathlib import Path
import sys

ROOT = Path(__file__).resolve().parents[1]
OUTPUT = Path(sys.argv[1]) if len(sys.argv) > 1 else ROOT / "build/out/agent-workspace.bin"
MAX_FILES = 16
MAX_FILE = 8192
MAX_TOTAL = 48 * 1024
SOURCES = (
    "os/agent/agent.h",
    "os/agent/agent.c",
    "os/agent/workspace.h",
    "os/agent/workspace.c",
    "os/agent/audit.h",
    "os/agent/audit.c",
    "os/platform/pci.h",
    "os/platform/ahci.h",
    "os/platform/virtio_blk.h",
    "os/platform/disk_inventory.h",
    "os/platform/disk_inventory.c",
    "os/storage/raw_journal.h",
    "os/storage/raw_journal.c",
    "os/storage/ahci_block.h",
    "os/storage/audit_journal.h",
)

def main() -> int:
    entries = []
    total = 0
    for relative in SOURCES:
        path = ROOT / relative
        if not path.is_file():
            raise SystemExit(f"required workspace source is missing: {relative}")
        content = path.read_bytes()
        if len(content) > MAX_FILE:
            raise SystemExit(f"workspace source exceeds {MAX_FILE} bytes: {relative}")
        if b"\x00" in content:
            raise SystemExit(f"workspace source is not plain text: {relative}")
        if len(entries) >= MAX_FILES or total + len(content) > MAX_TOTAL:
            raise SystemExit("workspace source snapshot exceeds configured limits")
        entries.append((relative, content))
        total += len(content)

    OUTPUT.parent.mkdir(parents=True, exist_ok=True)
    with OUTPUT.open("wb") as stream:
        stream.write(b"P141WS1\n")
        for relative, content in entries:
            stream.write(f"FILE {relative} {len(content)}\n".encode("ascii"))
            stream.write(content)
            stream.write(b"\n")
        stream.write(b"END\n")
    print(f"Native workspace image: {len(entries)} files, {total} source bytes")
    for relative, content in entries:
        print(f"  {relative}: {len(content)} bytes")
    print(f"  output: {OUTPUT}")
    return 0

if __name__ == "__main__":
    raise SystemExit(main())
