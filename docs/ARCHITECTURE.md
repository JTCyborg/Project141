# Project141 architecture

## 1. Goal

Project141 boots on a blank x86-64 PC, starts an agent that is part of the
bootstrap environment, connects to a local-network AI server hosting a model,
and autonomously develops a complete operating system. The agent/model loop
writes source, builds and tests it, repairs failures, produces verified
artifacts and eventually installs the OS on a user-selected disk.

The target does not host a large model. The AI server is a separate machine.
The target initiates outbound connections.

## 2. System architecture

    BLANK TARGET PC
      BIOS / UEFI
          |
          v
      Project141 bootstrap / loader
          |
          +-- hardware inventory
          +-- framebuffer / diagnostics / recovery
          +-- network transport
          +-- built-in target agent
                    |
                    | authenticated protocol, jobs, patches, logs, artifacts
                    v
      LOCAL AI SERVER
          |
          +-- API gateway and session manager
          +-- local model adapter
          +-- planner and code-generation loop
          +-- source workspace and version control
          +-- isolated build workers
          +-- QEMU test coordinator
          +-- signed artifact registry
          +-- policy and audit service
                    |
                    v
      PROJECT141 OS SOURCE -> BUILD -> TEST -> SIGNED IMAGE
                    |
                    v
      TARGET AGENT stages verified image
                    |
             user approval for exact disk
                    |
                    v
              INSTALLED OS

## 3. Responsibilities

### Project141 bootstrap and loader

The bootstrap is independent of the OS being created. It must boot via legacy
BIOS and UEFI, identify firmware and hardware, provide memory and device
services, initialize a network interface, and start the built-in agent. It
remains available as a recovery environment even when the new OS does not boot.

The current Limine-based image is a temporary development bridge, not the
final Project141-owned loader. Replacing it is a defined milestone, not a
reason to block initial agent/server integration.

### Target agent

The agent is the control plane on the target. It sends hardware inventory,
authenticates and maintains a resumable server session, receives typed jobs and
source/artifact references, validates schemas/hashes/signatures, runs only
allow-listed operations, collects build/test output and reports results.

It is not a general-purpose remote shell. Model output cannot directly authorize
an operation. The first Python client is a host-side protocol reference only;
the native agent must run inside the bootstrap.

### Local AI server

The server hosts the model adapter and all heavy orchestration. It maintains
sessions, prompts the model with the goal and hardware inventory, manages a
source workspace, applies reviewed source changes, builds in isolation, runs
tests, returns diagnostics to the model and publishes signed artifacts.

The model is a planner/code generator, not a trusted executor. Every generated
patch, build and artifact passes validation gates. Model output cannot directly
select or erase a physical disk.

### Operating system under development

The OS is the product being created by the agent/model loop. Kernel subsystems
are developed when required by the next end-to-end OS capability, not as an
open-ended sequence of isolated self-tests.

## 4. First implemented vertical slice

Protocol v1 currently provides temporary device sessions with random expiring
credentials, hardware-inventory submission, authenticated planning requests to
an OpenAI-compatible model endpoint, bounded JSON plan validation and
proposal-only responses, and bounded agent result acknowledgements.

The gateway and Python reference agent can be exercised on ordinary hosts.
The protocol does not yet execute code or persist sessions. Native bootstrap
networking, model-driven source editing, isolated builds, artifact signing and
installation remain future implementation work.

## 5. Development roadmap

1. Agent/server connectivity: finish protocol v1, model adapter and automated
   tests. Make the model connection demonstrably work.
2. Native bootstrap agent: port the protocol client to the boot environment;
   establish target-side network and session reconnect.
3. Autonomous OS development loop: source workspace, patch exchange,
   compiler/build worker, QEMU tests, logs, failure feedback and checkpoints.
4. Project-owned loader/runtime: BIOS and UEFI entry paths, shared boot-info
   ABI, memory/runtime services, network drivers and agent startup.
5. Artifact security and recovery: signed manifests, digest verification,
   resumable transfers, rollback and recovery.
6. OS creation: kernel, drivers, storage, filesystem, process model, userland,
   networking and services as a tested operating system.
7. Installation: disk inventory, preview, device-bound approval, write,
   verify, reboot and health report.

## 6. Security model

- Production transport uses HTTPS with certificate validation.
- Device enrollment and short-lived session credentials identify a target.
- Model output is untrusted and must pass schema, policy, build and test gates.
- Agent operations are typed and allow-listed; no arbitrary shell operation.
- Artifacts are content-addressed and cryptographically signed.
- Secrets are not embedded in source or diagnostics.
- Disk selection is never inferred from enumeration order.
- A destructive operation requires explicit user approval bound to the exact
  device fingerprint, plan digest, expiry and one-time nonce.
- The target rechecks device identity immediately before writing.
- The bootstrap and recovery path remain independent of the OS being installed.

## 7. Existing kernel prototype

The existing freestanding ELF kernel, framebuffer console, interrupt handling,
PMM, VMM, heap and ACPI/MADT parser remain useful bring-up code. They are not
the autonomous agent and do not yet provide network, storage or a native agent
runtime. Their development is subordinate to the end-to-end bootstrap/agent
goal; no further kernel-only milestone should displace agent connectivity.

## 8. Repository map

- bootstrap/: boot image, loader and independent runtime.
- agent/: target-side agent and protocol client.
- ai-server/: model gateway, planner, source/build orchestration and registry.
- protocol/: versioned wire schemas and message contracts.
- os/: operating system being developed.
- build/: reproducible build definitions.
- tests/: API, host, emulator and hardware tests.
- docs/: architecture, boot flow and decisions.
