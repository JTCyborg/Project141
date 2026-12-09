# Project141

Autonomous x86-64 operating-system development and installation platform.

Project141 starts from an independent bootstrap environment on a target PC, inventories its hardware, connects to a **remote AI server**, receives validated build artifacts and can install a new OS after explicit authorization.

## Project decisions

| Item | Decision |
|---|---|
| CPU architecture | x86-64 |
| Firmware | UEFI and legacy BIOS |
| AI compute | Remote server |
| Target | PC with blank or user-designated HDD/SSD |
| Installation policy | Non-destructive until explicit, device-bound approval |

## Architecture

The project is split into a minimal target bootstrap, a constrained local agent, a versioned network protocol, remote AI/build services and the operating system itself. UEFI and BIOS loaders converge on one common kernel handoff contract.

See:
- [Architecture](docs/ARCHITECTURE.md)
- [Boot and installation flow](docs/BOOT-FLOW.md)
- [Protocol](protocol/README.md)
- [Boot information contract](protocol/boot-info.md)
- [Bootstrap](bootstrap/README.md)
- [Target agent](agent/README.md)
- [Remote AI server](ai-server/README.md)
- [Operating system](os/README.md)
- [Tests](tests/README.md)
- [Security safeguards](SECURITY.md)

## Current status

**Milestone 0 — architecture and safety contract.** The repository currently contains design documentation only. No bootloader, kernel, installer or remote service is implemented yet. Emulator or hardware compatibility must not be claimed until tested.

## Development principles

- Build and test each milestone independently.
- Keep the bootstrap independent from the OS under development.
- Treat AI-generated plans and source as untrusted until validated.
- Use signed, content-addressed artifacts.
- Never select or erase a disk implicitly.
- Require explicit approval bound to the exact target device and installation plan.
