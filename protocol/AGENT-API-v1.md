# Project141 Agent API v1

The first executable boundary between the bootstrap agent and remote AI gateway.
All request and response bodies are UTF-8 JSON objects.

## Transport

- The target initiates all connections; the server does not connect inbound.
- Production MUST use HTTPS with certificate validation.
- Plain HTTP is only for isolated development networks and QEMU tests.
- Request bodies are limited to 1 MiB; reports are limited to 64 KiB.
- Protocol version is the string "1".

## GET /v1/health

Returns service identity and configured model name. Liveness only; it does not
prove the model backend is reachable.

## POST /v1/sessions

Request fields: device_id (non-empty string) and inventory (JSON object).

Response 201 fields: session_id, session_token, expires_at (Unix seconds),
protocol_version. The token is short-lived and remains in agent memory. It is
not a permanent device identity or an installation authorization.

## POST /v1/agent/plan

Request fields: session_id, session_token, goal. The gateway forwards the goal
and inventory to the configured OpenAI-compatible Chat Completions endpoint.

Response fields: protocol_version, device_id, execution_status="proposal_only",
plan. Plan contains summary and up to 12 ordered steps. Each step has id, kind,
description and inputs. Allowed kinds: inspect, design, write_source_proposal,
build, test, review.

The gateway validates structure and bounds. It does not execute steps or treat
model output as trusted code.

## POST /v1/agent/report

Accepts a bounded JSON report for the authenticated session. The prototype
acknowledges but does not persist the report.

## Security limits of v1

- Random expiring session tokens are compared in constant time.
- The model cannot issue shell commands through this API.
- There is no disk-write, partition, format or install endpoint.
- No production enrollment, durable audit storage, artifact signatures,
  resumable jobs or mutual TLS yet.
- Sessions are memory-only; a server restart invalidates them.
- Model responses are untrusted proposals. A later policy engine must validate
  generated source, builds and signed artifacts before target-side execution.
