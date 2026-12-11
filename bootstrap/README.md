# Project141 bootstrap environment

The bootstrap is the independent execution environment that starts on a blank
computer and launches the built-in Project141 agent. It remains usable even
when the OS being developed is absent or fails to boot.

## Responsibilities

- Boot on x86-64 through legacy BIOS and UEFI.
- Identify firmware, CPU, memory, PCI, storage and network hardware.
- Provide memory, timer, console, device and network services to the agent.
- Start the target agent without relying on the OS being developed.
- Connect to the separately hosted local AI server.
- Receive typed jobs, exchange source patches/logs/artifacts and report results.
- Verify artifact signatures and hashes before staging.
- Provide diagnostics and recovery.
- Enforce explicit, device-bound approval before any destructive disk write.

## Current implementation status

The current boot image uses upstream Limine v12.11.3 as a temporary bridge to
boot one freestanding ELF kernel through BIOS and UEFI. The kernel currently
has a framebuffer console and early CPU/memory/platform bring-up code.

The first host-side agent/server protocol slice now exists:
- ai-server/server.py is a runnable Python standard-library gateway;
- agent/client.py is a host-side reference agent;
- protocol/AGENT-API-v1.md defines sessions, planning and reports.

This reference client is not yet embedded in the boot image and does not provide
native hardware inventory or network access from the kernel.

## Implementation order

1. Complete and test the model-backed agent/server protocol.
2. Implement native bootstrap networking and port the agent client into the
   independent boot environment.
3. Add source workspace, patch exchange, isolated compilation, QEMU testing,
   diagnostics and resumable autonomous development sessions.
4. Replace the temporary Limine bridge with the maintained Project141-owned
   loader/runtime when the native agent path is ready.
5. Add signed artifact delivery, recovery and safe installation.
