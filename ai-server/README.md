# Remote AI server

The AI server is deployed separately from the target PC. It provides model access, planning, source generation, build orchestration, tests, artifact storage and session management.

## Logical services

- **API gateway:** TLS endpoint, device enrollment and protocol negotiation.
- **Session service:** short-lived device sessions and audit trail.
- **Planner:** converts goals and hardware inventory into declarative plans.
- **Code/build service:** generates source changes in an isolated workspace and builds reproducible artifacts.
- **Test coordinator:** runs unit tests and UEFI/BIOS emulation tests.
- **Artifact registry:** stores immutable, content-addressed artifacts and signed manifests.
- **Policy gate:** validates proposed operations and requires user authorization for destructive actions.

## Trust model

Model output is untrusted. It cannot directly invoke target-side shell commands or authorize disk writes. Generated source must pass static checks, build and test stages. Artifacts are signed by a server-side key unavailable to model prompts and target devices verify signatures before use.

## Deployment separation

The target PC initiates outbound connections; the server does not need inbound access to the target. No server secret or model credential is stored on the target disk. A disconnected target remains in bootstrap diagnostics/recovery mode.
