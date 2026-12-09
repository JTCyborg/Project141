# Target agent

The target agent runs inside the bootstrap environment and communicates with the remote AI service.

It is a constrained executor, not an unrestricted remote administration shell.

## Required properties

- Typed allow-listed operations only.
- Strict input schema validation and bounded sizes/timeouts.
- Device enrollment and short-lived session credentials.
- Artifact signature and digest verification.
- Destructive writes gated by a one-time authorization bound to target identity and plan digest.
- Structured audit log with redaction of credentials.
- Recovery-safe operation journal.

The agent must fail closed on invalid signatures, expired authorization, mismatched device identity, unsupported protocol versions or ambiguous storage selection.
