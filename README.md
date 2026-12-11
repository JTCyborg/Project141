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
- Direct HTTP connection from the kernel to Ollama at `192.168.1.133:11434`.
- `GET /api/tags` discovers models; `MODEL N` now starts a non-streaming
  `POST /api/chat` request using the selected model.
- The kernel extracts `message.content`, validates the JSON plan structure,
  and loads supported steps into the native task queue.
- Native workspace, task queue and audit/journal components are present.

**Verified milestone:** QEMU previously confirmed model-catalog retrieval.
The new `/api/chat` request and plan handoff are implemented in source but
still require a build and live QEMU test. The native build/test executor and
autonomous source-edit loop are not implemented yet.

## Next implementation steps

1. Build and test the new Ollama chat request and response parser in QEMU.
2. Implement native, bounded task execution and source proposal handling.
3. Connect validated changes to the workspace and audit journal.
4. Move server address, port and selected model into persistent Project141
   configuration.
5. Add reconnect/retry behavior and test the same path on physical hardware.

## Native cloud AI providers

The native runtime currently connects directly to the configured Ollama
instance over LAN HTTP. Public cloud providers are not yet enabled in the
kernel: the current TCP implementation is limited and TLS/certificate
verification is not implemented.

The planned free-tier integrations are Google Gemini AI Studio, GroqCloud,
and OpenRouter free models. Their model lists and quotas must be discovered
from the live provider catalogues; Project141 must never silently select a
paid model. See [docs/AI-PROVIDERS.md](docs/AI-PROVIDERS.md) for the network,
TLS, credential, and adapter requirements.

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
