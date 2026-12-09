# Project141 boot and autonomous OS creation flow

## Intended end-to-end lifecycle

    POWER_ON
      -> BIOS_OR_UEFI
      -> PROJECT141_BOOTSTRAP
      -> HARDWARE_INVENTORY
      -> NETWORK_READY
      -> AGENT_STARTED
      -> SERVER_SESSION
      -> MODEL_PLANNING
      -> SOURCE_PATCH_PROPOSAL
      -> PATCH_VALIDATION
      -> ISOLATED_BUILD
      -> QEMU_TEST
      -> FAILURE_FEEDBACK_OR_PASS
      -> SIGNED_ARTIFACT
      -> TARGET_ARTIFACT_VERIFICATION
      -> INSTALL_PREVIEW
      -> USER_APPROVAL_FOR_EXACT_DEVICE
      -> INSTALL_AND_VERIFY
      -> FIRST_BOOT_HEALTH_REPORT

The target agent is part of the bootstrap and is not launched by the OS being
created. The AI model and build orchestration run on a separate local-network
server. The target initiates the connection.

## Current development bridge

The current image uses upstream Limine v12.11.3 to exercise x86-64 legacy BIOS
and UEFI boot paths through one ELF kernel. This is temporary boot infrastructure.
It does not yet start the native agent or provide target-side networking.

The first working integration is host-side: Python reference agent,
authenticated protocol v1 sessions, a configurable OpenAI-compatible model
endpoint and validated proposal-only plans. This tests the server contract
before porting it into the freestanding bootstrap.

## Failure and safety behavior

- If the network or model server is unavailable, remain in bootstrap diagnostics
  and allow retry; do not begin destructive installation.
- Invalid protocol versions, credentials, signatures or schemas fail closed.
- Model-generated plans and source changes are proposals until validated.
- Build/test failures are returned to the model with bounded logs and a
  checkpoint; the development loop must not silently mark them as success.
- A failed OS first boot returns to the independent bootstrap/recovery path.
- Disk writes require a user approval token bound to the exact device identity
  and plan digest. No disk is selected implicitly.

## Test matrix

| Capability | Host tests | QEMU | Physical target |
|---|---|---|---|
| Agent API session and auth | Required | Later | Later |
| Local model request/response | Required | Later | Later |
| BIOS/UEFI bootstrap | N/A | Required | Required |
| Native agent network | N/A | Required | Required |
| Patch/build/test loop | Required | Required | Later |
| Signed artifact verification | Required | Required | Required |
| Disk authorization and recovery | Required | Required | Required |

Passing host tests does not prove that the booted target can connect to the server.
Passing QEMU does not prove physical hardware compatibility.
