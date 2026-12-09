# Project141 protocol

This directory defines the versioned contract between the target bootstrap/agent and the remote AI server.

## Protocol rules

- Transport: HTTPS with TLS 1.2+; prefer TLS 1.3.
- Payloads: UTF-8 JSON for control messages; binary artifacts are transferred separately and referenced by digest.
- Versioning: every request and response includes `protocol_version`.
- Identity: each enrolled device has a stable device ID and uses short-lived session credentials.
- Integrity: every artifact manifest includes algorithm, digest, size, media type and signature metadata.
- Compatibility: clients must reject unsupported major versions and may negotiate compatible minor versions.
- Safety: model-generated text is never interpreted as an executable command. The agent accepts only schema-validated operation types.

## Initial message lifecycle

1. `hello`: client protocol versions, firmware mode, bootstrap version and supported capabilities.
2. `inventory`: hardware inventory and non-secret device characteristics.
3. `session`: server-issued session ID and short-lived credential.
4. `plan`: declarative proposed actions and artifact references.
5. `approval`: user authorization bound to the exact plan digest and target device identity.
6. `artifact`: verified download of immutable content-addressed data.
7. `result`: operation status, logs and test reports.

## Agent operation allow-list (initial)

- `collect_inventory`
- `download_artifact`
- `verify_artifact`
- `preview_partition_plan`
- `write_authorized_image`
- `verify_written_image`
- `request_reboot`
- `upload_diagnostics`

There is intentionally no `run_shell`, `run_script` or arbitrary process execution operation.

Detailed JSON schemas will be added before implementing the network client. Any destructive operation must require an authorization object containing the device ID, target-device fingerprint, plan digest, expiry and one-time nonce.
