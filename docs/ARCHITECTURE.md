# Project141 architecture

## 1. Goal

Project141 boots independently and runs its own native agent. The agent uses
an external AI model for inference, but retains control of task orchestration,
source workspace, patch validation, build/test execution, audit and recovery.
The model server is not the operating system's agent and does not execute
Project141 work on the target's behalf.

## 2. Runtime architecture

    TARGET PC / QEMU
      BIOS / UEFI
          |
          v
      Project141 boot environment
          |
          +-- kernel, memory and device drivers
          +-- hardware and disk inventory
          +-- framebuffer / keyboard / serial console
          +-- native network stack
          +-- native agent
          |     +-- task queue and state journal
          |     +-- source workspace
          |     +-- patch validation and audit
          |     +-- allow-listed build/test executor
          |     +-- retry and recovery
          |
          | direct HTTP inference request
          v
      MODEL SERVER (currently Ollama)
          |
          +-- model inference only
          |
          v
      response -> native agent -> workspace / build / tests

The target uses normal QEMU networking when running in the emulator. No
application-level Windows gateway, host-side agent or Python proxy is needed
for the runtime connection.

## 3. Responsibilities

### Project141 runtime

Project141 owns the agent lifecycle and all changes to its workspace. It
validates model responses as untrusted data, checks proposed changes against
policy, records decisions in its audit journal and executes only supported,
allow-listed operations. It preserves state across network failures and must
not perform destructive disk operations without explicit authorization.

### Model server

The model server accepts inference requests and returns generated content.
It does not own Project141's workspace, build workers, task queue, audit
journal, disk inventory or installation decisions.

The kernel discovers available models through `GET /api/tags`. The `MODEL N`
command now starts a non-streaming `POST /api/chat` request for the selected
model. The response parser extracts `message.content`, validates a bounded
JSON plan and loads supported steps into the native task queue. This source
path has been added but still requires a build and live QEMU verification.

### Development/reference tools

The Python implementation in `ai-server/` and `agent/` is retained for
reference and host-side tests. It is not part of the target runtime path and
must not become a substitute for the native agent.

## 4. Implemented status

- Limine-based x86-64 BIOS/UEFI development boot.
- Framebuffer console, keyboard input and COM1 diagnostics.
- PCI discovery and VirtIO network initialization.
- DHCP, ARP, IPv4 and TCP path used by the Ollama connection.
- Direct HTTP request to Ollama `/api/tags`.
- JSON parsing and display/logging of discovered model names.
- RAM-only `MODEL N` selection that starts the selected model's chat request.
- Non-streaming Ollama `/api/chat` request construction.
- Extraction of `message.content`, bounded JSON plan parsing and handoff to
  the native task queue (source implementation; QEMU verification pending).
- Native workspace, task queue and audit/journal building blocks.

The earlier QEMU serial log confirms model-catalog retrieval. The new chat
inference and plan handoff still require a fresh build and live QEMU test.
Native task execution, source patch application, persistent endpoint/model
configuration and the autonomous build/test loop are not yet implemented.

## 5. Next milestones

1. Build and verify the `/api/chat` request and response path in QEMU.
2. Implement a native bounded executor for supported task kinds.
3. Implement validated source proposals and workspace patch application.
4. Add allow-listed build/test jobs and audit/checkpoint integration.
5. Persist server address, port and selected model in Project141 configuration.
6. Add reconnect, checkpoint and recovery behavior.
7. Replace temporary Limine integration with the maintained Project141
   bootstrap/loader; validate physical hardware only after QEMU is stable.

## 6. Security and data safety

- Model responses are untrusted; validate schemas and proposed changes.
- No arbitrary remote shell or remote control of the target.
- The target agent, not the model server, authorizes local operations.
- Disk selection is never inferred from enumeration order.
- Never format or overwrite a disk during discovery or routine testing.
- Destructive writes require explicit user approval bound to the exact device
  identity and operation.
- Preserve journals, workspace and recovery state across network loss.
- Emulator tests do not establish physical-PC compatibility.

## 7. Repository map

- `bootstrap/`: boot image and loader configuration.
- `os/kernel/`: freestanding kernel and native network integration.
- `os/agent/`: native agent, workspace and audit components.
- `os/net/`: network protocol components.
- `os/platform/`: hardware and device drivers.
- `os/storage/`: journals and storage interfaces.
- `ai-server/`, `agent/`: earlier Python reference implementation and tests.
- `protocol/`: protocol notes and schemas.
- `tests/`: host and emulator tests.
- `docs/`: architecture and boot documentation.
