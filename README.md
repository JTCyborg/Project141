# Project141

Project141 is an autonomous OS creation and deployment environment. A target PC
boots from Project141 media, starts its built-in agent, connects to a separately
hosted local AI model, and works with that model to design, write, build and test
a complete operating system. The finished OS can then be installed on a selected
disk only after explicit approval.

## Intended system

1. Project141 bootstrap/loader starts on a blank computer through BIOS or UEFI.
2. The built-in target agent inventories hardware, connects to the AI server,
   exchanges tasks and artifacts, runs approved build/test operations and reports.
3. The local AI server hosts the model and owns planning, source generation,
   build orchestration, testing, artifact storage and session history.
4. The OS is developed iteratively by the agent/model loop, tested in virtual
   hardware and finally prepared for installation.
5. The safe installer writes only to the exact disk selected and approved by
   the user, with authorization bound to device identity and plan digest.

The target PC does not need to host a large model. The AI server is a separate
machine on the local network. The target initiates the connection.

## Current development status

**First end-to-end protocol slice implemented; native boot integration is next.**

- Runnable Python standard-library AI gateway in ai-server/server.py.
- OpenAI-compatible model adapter configured through environment variables.
- Temporary device sessions with random expiring credentials.
- Agent endpoints for session creation, model-backed planning and result reports.
- Host-side Python reference agent in agent/client.py.
- Protocol v1 documentation and API tests.
- Model-generated plans are validated proposals only. The gateway does not
  execute commands, modify source files or write disks.
- The existing Limine-based x86-64 kernel remains a boot-development harness.
  It is not the final Project141-owned loader and is not the primary development
  target for the next milestone.

This prototype does not yet include a native freestanding agent, target-side
network driver/stack, source workspace, autonomous code editing, build workers,
signed artifact delivery or installer. Host-side API tests do not prove that the
booted target can connect to the server.

## First integration test

Start the AI gateway on the machine hosting the local model:

    export PROJECT141_BIND=0.0.0.0
    export PROJECT141_PORT=8787
    export PROJECT141_MODEL_ENDPOINT=http://127.0.0.1:1234/v1/chat/completions
    export PROJECT141_MODEL_NAME=your-model-name
    python3 ai-server/server.py

Then run the reference agent from the repository root:

    python3 agent/client.py --server http://SERVER:8787 \
      --goal "Plan the next safe, testable OS-development milestone"

See ai-server/README.md, agent/README.md and protocol/AGENT-API-v1.md.

## Build the current boot harness

Windows 10 / WSL2: run Build-Project141.bat. The hybrid BIOS/UEFI ISO and
kernel ELF are written to build/out/. This remains a development boot image;
do not install it onto a physical disk.

Ubuntu / WSL2:

    make
    python3 -m unittest discover -s tests -p 'test_*.py'
    bash tests/run-qemu-smoke.sh

## Correct development roadmap

1. AI connection (current): complete and test the agent-to-local-model API.
2. Native bootstrap agent: implement protocol v1 client in the independent
   boot environment; establish networking from QEMU and then physical hardware.
3. Autonomous development loop: isolated source workspace, patch proposals,
   deterministic build workers, test execution, failure feedback and resumable
   sessions. The agent must modify the OS project, not merely chat.
4. Project-owned boot environment: replace the temporary Limine bridge with a
   maintained Project141 loader/runtime that boots BIOS and UEFI and starts
   the agent independently of the OS being created.
5. Artifact and recovery system: signed manifests, content-addressed artifacts,
   verified download, rollback and recovery boot.
6. OS creation: the agent develops kernel, drivers, storage, filesystem,
   userland and services as a coherent OS, validating each increment in QEMU.
7. Safe installation: inventory disks, preview exact changes, require
   device-bound user authorization, write, verify and report.

## Non-negotiable safety

- Model output is untrusted data, never direct authority to execute commands.
- No arbitrary remote shell endpoint.
- No implicit disk selection, formatting or installation.
- Physical-disk writes require explicit user confirmation bound to the exact
  device identity and installation-plan digest.
- Emulator tests do not establish physical-PC compatibility.
- The development HTTP gateway must not be exposed to untrusted networks;
  production requires TLS, device enrollment and durable audit/policy services.
