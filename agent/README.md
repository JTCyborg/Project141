# Project141 target agent

The target agent is the control process inside the independent bootstrap
environment. It lets the remote AI development service inspect the target,
propose OS-development work, exchange artifacts and report results.

## First integration slice

client.py is a host-side Python reference client for protocol v1. It proves the
request/response contract and connection to the separately hosted AI gateway.
It is not yet the freestanding target executable and does not probe hardware
directly. It can accept an inventory JSON file to simulate a target.

Example:

    python3 agent/client.py --server http://192.168.1.10:8787 \
      --goal "Design a testable PCI device inventory milestone"

The client enrolls a temporary session, submits the goal and hardware inventory,
prints the proposed plan and sends a report.

## Native target requirements

- Native x86-64 bootstrap runtime independent of the OS being developed.
- Typed, allow-listed operations only; never expose an unrestricted remote shell.
- Strict schema validation, bounded input sizes and timeouts.
- Device enrollment and short-lived session credentials.
- TLS with certificate validation for production.
- Signed manifests and content-addressed artifact verification.
- Recovery-safe operation journal and redacted audit log.
- Disk writes require one-time authorization bound to exact device identity
  and installation-plan digest.

Fail closed on invalid signatures, expired authorization, mismatched device
identity, unsupported protocol versions or ambiguous storage selection.
Model output is a proposal, never authority to perform an operation.
