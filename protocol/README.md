# Project141 protocol

This directory defines the versioned contract between the target bootstrap/agent
and the remote AI server.

## Protocol rules

- Production transport: HTTPS with certificate validation.
- Payloads: UTF-8 JSON for control messages; binary artifacts are transferred
  separately and referenced by digest.
- Versioning: requests and responses identify the protocol version.
- Identity: stable device ID plus short-lived session credentials.
- Integrity: artifact manifests include digest, size, media type and signature.
- Compatibility: clients reject unsupported major versions.
- Safety: model-generated text is never interpreted as an executable command.
  The agent accepts only schema-validated operation types.

## Implemented API

See AGENT-API-v1.md for the initial executable API:
- GET /v1/health
- POST /v1/sessions
- POST /v1/agent/plan
- POST /v1/agent/report

The current implementation supports temporary sessions, model-backed planning,
bounded plan validation and report acknowledgement. Session persistence,
artifact transfer and native target transport are not implemented yet.

## Planned message lifecycle

1. Inventory: firmware mode, hardware and supported capabilities.
2. Session: server-issued session ID and short-lived credential.
3. Plan: declarative proposed actions and artifact references.
4. Approval: user authorization bound to exact plan digest and device identity.
5. Artifact: verified download of immutable content-addressed data.
6. Result: operation status, bounded logs and test reports.

There is intentionally no arbitrary shell operation. Any destructive operation
requires an authorization object containing device ID, target-device fingerprint,
plan digest, expiry and one-time nonce.
