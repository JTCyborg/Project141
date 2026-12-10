# Project141

Project141 is a bootable, independent development environment. Its native
agent is intended to develop, build and test an operating system from inside
Project141 itself. A separate machine may host an AI model; it provides
inference only. It does not own the agent, workspace, task execution or disk
operations.

## Current implementation

- x86-64 Limine-based BIOS/UEFI boot harness.
- Native kernel, framebuffer console, serial diagnostics and keyboard input.
- VirtIO network device with DHCP and the kernel's Ethernet/IP/TCP path.
- Direct HTTP connection from the kernel to Ollama at the configured server
  endpoint. The current prototype requests `GET /api/tags` and parses the
  available model names.
- `MODEL N` selects a discovered model in RAM.
- Native workspace, task queue and audit/journal components are present.
- Build and QEMU launch scripts are provided for repeatable testing.

**Verified milestone:** QEMU successfully reached the Ollama HTTP API and
loaded the model catalog. This does not yet verify a model inference request.

## Next implementation steps

1. Send `POST /api/chat` to the selected Ollama model using
   `"stream": false`; parse `message.content`.
2. Connect model responses to the native agent's task planner and workspace.
3. Implement native, allow-listed build/test job execution and resumable state.
4. Move server address, port and selected model into persistent Project141
   configuration.
5. Add reconnect/retry behavior and test the same path on physical hardware.

## AI server and development tools

`ai-server/` and `agent/` contain the earlier Python API/reference
implementation and host-side tests. They are development/reference tools;
they are **not** required in the Project141 runtime network path. The booted
kernel connects directly to the model server. No Windows/WSL agent or
application-level gateway is part of the target architecture.

## Build and test

On Windows with WSL2 installed, run:

1. `Update-Project141.bat`
2. `Build-Project141.bat`
3. `Run-Project141-QEMU-Serial.bat`

The QEMU script captures COM1 output in `serial.log`. Use the existing
reverse-sync script to upload the log and synchronize the AI workspace.

The hybrid BIOS/UEFI ISO and kernel ELF are written to `build/out/`.
This is a virtual-machine development image. Do not install it onto a physical
disk.

## Safety rules

- Model output is untrusted input, never direct authority to execute commands.
- The native agent owns task orchestration, workspace changes, builds, tests
  and checkpoints.
- The model server provides inference only.
- No arbitrary remote shell.
- Never format, overwrite or install to a disk without explicit approval for
  the exact device and operation.
- Preserve existing disks and user data during all tests.
- QEMU success does not prove physical-hardware compatibility.
