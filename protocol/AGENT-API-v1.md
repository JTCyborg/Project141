# Project141 Agent API v1

The executable boundary between the development agent and AI gateway.
All request and response bodies are UTF-8 JSON objects.

## Transport

- The client initiates all connections.
- Production MUST use HTTPS with certificate validation.
- Plain HTTP is only for isolated development networks and QEMU tests.
- Request bodies are limited to 1 MiB; reports are limited to 64 KiB.
- Protocol version is the string "1".

## GET /v1/health

Returns service identity and configured model name. Liveness only.

## POST /v1/sessions

Request: `device_id` and `inventory`.
Response: `session_id`, short-lived `session_token`, `expires_at`,
`protocol_version`. Sessions are held in memory.

## POST /v1/agent/plan

Request: authenticated session and `goal`.
Response: validated proposal with up to 12 steps. This endpoint does not
execute steps or edit files.

## POST /v1/agent/iteration

Request: authenticated session, goal and `workspace_manifest` (up to 80
UTF-8 text files, 512 KiB total, 32 KiB per file).

Response: `iteration` with a summary, up to five complete file replacements
(up to 160 KiB total, 64 KiB per file), and optional jobs. Permitted paths are
limited to root README and files under `docs/`, `protocol/`, `bootstrap/`,
`os/` and `tests/`. Agent and gateway implementation paths are protected.
Permitted jobs are exactly `python-tests` and `wsl-build`. No shell command is
accepted from the model.

The host worker applies these changes only in a newly-created isolated copy of
the source checkout. It runs only the named allow-listed jobs.

## POST /v1/agent/report

Accepts a bounded JSON report for the authenticated session. The current
prototype acknowledges the report but does not persist it across restarts.

## Security limits

- Random expiring session tokens are compared in constant time.
- Model output is untrusted and must pass gateway and worker validation.
- There is no physical disk write, partition, format or install endpoint.
- No production enrollment, durable audit storage, artifact signatures,
  resumable jobs or mutual TLS yet.
- The host worker is not the native agent embedded in the boot ISO.
