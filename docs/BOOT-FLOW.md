# Project141 boot and agent flow

## Intended runtime flow

    POWER_ON
      -> BIOS_OR_UEFI
      -> PROJECT141_BOOT
      -> HARDWARE_AND_DISK_INVENTORY
      -> VIRTIO_NETWORK_READY
      -> DHCP_AND_ROUTING
      -> DIRECT_OLLAMA_HTTP_CONNECTION
      -> MODEL_CATALOG
      -> SELECT_MODEL
      -> NATIVE_AGENT_TASK
      -> MODEL_INFERENCE
      -> RESPONSE_VALIDATION
      -> WORKSPACE_CHANGE_PROPOSAL
      -> NATIVE_POLICY_CHECK
      -> ALLOW_LISTED_BUILD_AND_TEST
      -> AUDIT_AND_CHECKPOINT
      -> NEXT_TASK_OR_RECOVERY

The native agent remains in Project141. The external model server supplies
inference only. It does not run the agent or own the workspace.

## Current verified point

The current QEMU test confirms that the booted kernel initializes the VirtIO
network device, obtains network configuration, establishes a TCP connection to
the Ollama server and retrieves the model catalog through `GET /api/tags`.
The kernel displays/logs the model names and accepts `MODEL N` as a
RAM-only selection command.

The next unverified step is sending a prompt to the selected model through
Ollama `POST /api/chat` and parsing the non-streaming response.

## Recovery and safety

- If the network or model server is unavailable, preserve the workspace,
  journals and current task state; allow retry or local recovery.
- Do not interpret model output as executable authority.
- Validate all proposed source changes before applying them.
- Build/test operations must be native, bounded and allow-listed.
- Do not format or overwrite disks during inventory, boot or network tests.
- Disk writes and installation require explicit approval for the exact device
  and operation.
- A failed OS boot must return to the independent Project141 environment.

## Test matrix

| Capability | Host tests | QEMU | Physical target |
|---|---|---|---|
| Kernel BIOS/UEFI boot | N/A | Verified | Not yet |
| VirtIO network + DHCP | N/A | Verified | Not yet |
| Direct Ollama model catalog | N/A | Verified | Not yet |
| Ollama chat inference | Parser/request tests pending | Not yet | Not yet |
| Native agent response loop | Required | Not yet | Not yet |
| Workspace patch validation | Required | Not yet | Not yet |
| Native build/test executor | Required | Not yet | Not yet |
| Recovery after network loss | Required | Not yet | Not yet |
| Disk authorization and install | Required | Not yet | Not yet |

A successful QEMU test does not prove physical-hardware compatibility.
