# Project141 Bootstrap Agent Implementation Plan

## Overview
This document outlines the engineering plan for implementing the native x86-64 bootstrap agent. The agent will operate as a freestanding C program, booting from ROM or early memory, and establishing a secure session with the hosted AI model to co-develop an operating system.

---

## 1. Boot Handoff and Runtime Boundary

### Description
The agent must initialize before the host OS kernel takes control of the CPU. It relies on the BIOS/UEFI POST sequence or early memory initialization.

### Dependencies
- None (runs before OS kernel)
- BIOS/UEFI services for memory map and console I/O

### Files/Modules to Add
- `src/boot.c`: Entry point, interrupt vector setup, early console output
- `include/boot.h`: Boot-time constants and structures
- `lib/libboot.a`: Static library for boot utilities

### Testable Exit Criterion
- Agent prints "Agent initialized" to serial console within 100ms of power-on.
- Memory map is correctly populated via BIOS services.

### Out of Scope
- Full OS kernel loading (handled by the agent's target).
- Complex hardware initialization beyond basic memory/console.

---

## 2. Freestanding C Constraints and Memory/Console Services

### Description
The agent must provide minimal but robust C runtime services for memory allocation, stack management, and console I/O without relying on an OS kernel.

### Dependencies
- Boot-time memory map (from BIOS)
- Serial port hardware access

### Files/Modules to Add
- `src/memory.c`: Manual heap allocator, stack guard
- `src/console.c`: UART driver for text output/input
- `include/memory.h`, `include/console.h`

### Testable Exit Criterion
- Agent can allocate and free memory blocks without corruption.
- Console output is visible on the target hardware.

### Out of Scope
- Complex data structures requiring OS-level support.
- File system operations.

---

## 3. Target NIC Discovery and First Supported Virtual NIC

### Description
The agent must identify available network interfaces, including virtual NICs (e.g., virtio) used in QEMU environments, to establish network connectivity.

### Dependencies
- Memory map containing PCI/PCIe device information
- BIOS/UEFI network initialization services

### Files/Modules to Add
- `src/nic.c`: NIC discovery and driver abstraction
- `include/nic.h`: Interface definitions for supported NICs
- `lib/libnic.a`

### Testable Exit Criterion
- Agent identifies at least one virtual NIC (e.g., virtio-net) in QEMU.
- MAC address is successfully read from the device.

### Out of Scope
- Physical NIC driver implementation (focus on virtual).
- Advanced network protocols beyond DHCP/TCP/IP prerequisites.

---

## 4. DHCP, DNS, and TCP/IP Prerequisites

### Description
The agent must implement minimal networking stack components to obtain an IP address via DHCP and resolve hostnames for the AI server.

### Dependencies
- NIC driver (Phase 3)
- Basic socket library implementation

### Files/Modules to Add
- `src/dhcp.c`: DHCP client implementation
- `src/tcpip.c`: Minimal TCP/IP stack (sockets, routing)
- `include/dhcp.h`, `include/tcpip.h`

### Testable Exit Criterion
- Agent obtains an IP address via DHCP.
- DNS resolution for the AI server hostname succeeds.

### Out of Scope
- Full TCP/IP protocol implementation (focus on minimal required functions).
- Advanced routing or firewall features.

---

## 5. HTTP Transport and Production TLS Boundary

### Description
The agent must establish a secure HTTP connection to the AI server using production-grade TLS, ensuring data integrity and confidentiality.

### Dependencies
- Network stack (Phase 4)
- Cryptographic libraries (OpenSSL or similar)

### Files/Modules to Add
- `src/http.c`: HTTP client implementation
- `src/tls.c`: TLS handshake and session management
- `include/http.h`, `include/tls.h`

### Testable Exit Criterion
- Agent successfully establishes a TLS connection to the AI server.
- HTTP request/response cycle completes without errors.

### Out of Scope
- Custom TLS certificate generation (use trusted CA).
- Advanced HTTP features (e.g., streaming, compression).

---

## 6. API v1 Session/Authentication and Reconnect

### Description
The agent must implement the Project141 API v1 protocol for session management, authentication, and automatic reconnection in case of network failure.

### Dependencies
- HTTP client (Phase 5)
- Authentication token handling

### Files/Modules to Add
- `src/api.c`: API v1 implementation
- `include/api.h`: Session state machine definitions
- `lib/libapi.a`

### Testable Exit Criterion
- Agent successfully authenticates and maintains a session.
- Agent automatically reconnects after simulated network failure.

### Out of Scope
- Custom authentication mechanisms (use standard API v1).
- Advanced session features (e.g., multi-factor auth).

---

## 7. Typed Jobs and Bounded Source/Artifact Transfer

### Description
The agent must support the definition, submission, and execution of typed jobs for source code transfer and artifact generation, with strict size limits.

### Dependencies
- API session (Phase 6)
- File system abstraction (minimal)

### Files/Modules to Add
- `src/jobs.c`: Job scheduler and executor
- `include/jobs.h`: Job type definitions
- `lib/libjobs.a`

### Testable Exit Criterion
- Agent successfully submits a job for source code transfer.
- Agent receives and validates the generated artifact within size limits.

### Out of Scope
- Complex job dependencies or parallel execution.
- Large file transfers beyond defined bounds.

---

## 8. Isolated Server-Side Build/Test and Failure Feedback

### Description
The agent must interact with an isolated server-side environment for building and testing the OS, receiving detailed failure feedback.

### Dependencies
- Job management (Phase 7)
- API session (Phase 6)

### Files/Modules to Add
- `src/build.c`: Build orchestration logic
- `src/test.c`: Test execution and result parsing
- `include/build.h`, `include/test.h`

### Testable Exit Criterion
- Agent successfully builds a minimal OS image.
- Agent receives and parses failure feedback from the server.

### Out of Scope
- Direct access to the server's build environment (agent is client-only).
- Custom build tools beyond standard compilers.

---

## 9. Persistent Checkpoints/Recovery

### Description
The agent must support checkpointing its state and resuming from a previous session in case of interruption.

### Dependencies
- File system abstraction (minimal)
- API session (Phase 6)

### Files/Modules to Add
- `src/checkpoint.c`: Checkpoint creation and restoration
- `include/checkpoint.h`
- `lib/libcheckpoint.a`

### Testable Exit Criterion
- Agent successfully creates a checkpoint.
- Agent resumes from the checkpoint after simulated interruption.

### Out of Scope
- Complex state management beyond agent session.
- Full OS state recovery.

---

## 10. Security and Physical-Disk Safety

### Description
The agent must ensure security best practices, including secure boot verification and protection against physical disk tampering.

### Dependencies
- Boot-time services (Phase 1)
- Memory services (Phase 2)

### Files/Modules to Add
- `src/security.c`: Secure boot verification, memory protection
- `include/security.h`
- `lib/libsecurity.a`

### Testable Exit Criterion
- Agent verifies secure boot status.
- Agent detects and reports physical disk tampering attempts.

### Out of Scope
- Full OS security hardening (agent is client-only).
- Complex cryptographic operations beyond TLS.

---

## 11. QEMU Acceptance Tests

### Description
The agent must be tested in a QEMU environment to validate all functionality in an isolated, reproducible manner.

### Dependencies
- All previous phases (1-10)
- QEMU virtualization platform

### Files/Modules to Add
- `tests/qemu_test.sh`: QEMU acceptance test suite
- `include/test_framework.h`

### Testable Exit Criterion
- All QEMU tests pass without errors.
- Agent successfully completes a full build cycle in QEMU.

### Out of Scope
- Testing on physical hardware (focus on QEMU).
- Advanced testing frameworks beyond the defined suite.

---

## Implementation Order
1. Boot and memory services (Phase 1, 2)
2. NIC discovery (Phase 3)
3. Network prerequisites (Phase 4)
4. HTTP/TLS transport (Phase 5)
5. API session management (Phase 6)
6. Job management (Phase 7)
7. Build/test isolation (Phase 8)
8. Checkpoints/recovery (Phase 9)
9. Security hardening (Phase 10)
10. QEMU testing (Phase 11)

---

## Notes
- This plan assumes a standard x86-64 target environment.
- All implementations must be self-contained and not rely on external OS services.
- Security and safety are paramount; all phases must adhere to Project141 security guidelines.