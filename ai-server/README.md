# Project141 gateway for the existing Ollama server

The user's local model server is already running on host \`ai-server\`, with
Ollama listening on TCP port \`11434\`. The configured model is
\`qwen3.5:4b\`. This gateway runs alongside Ollama on that same Linux host and
exposes the Project141 agent API on port \`8787\`.

No Ollama installation or model download is needed.

## Start the Project141 gateway on ai-server

From a checkout of this repository on the Linux host:

    cd Project141
    python3 ai-server/server.py

Defaults are already configured for:
- Ollama OpenAI-compatible endpoint: \`http://127.0.0.1:11434/v1/chat/completions\`
- Model: \`qwen3.5:4b\`
- Project141 gateway: \`0.0.0.0:8787\`

Environment variables can override these defaults:
\`PROJECT141_BIND\`, \`PROJECT141_PORT\`, \`PROJECT141_MODEL_ENDPOINT\`,
\`PROJECT141_MODEL_NAME\`, and \`PROJECT141_MODEL_API_KEY\`.

Check gateway liveness from the target PC:

    curl http://ai-server:8787/v1/health

A health response confirms the gateway is reachable and shows the configured
model endpoint/name. It does not by itself prove the model can generate a plan.

## Test a real model request from the target PC

From the Project141 repository root on Windows:

    py -3 agent/client.py --server http://ai-server:8787 --goal "Create a concrete, testable implementation plan for the Project141 autonomous OS development loop. Prioritize a server-side source workspace, model-generated patches, isolated builds, QEMU tests, and feedback of failures to the model. Do not propose physical disk writes."

The first request calls the existing Ollama model. A successful response contains
a validated JSON plan with \`execution_status=proposal_only\`.

If hostname resolution is unavailable on the target, replace \`ai-server\` with
that host's LAN IP address. Do not use 127.0.0.1 from the target PC: that would
refer to the target itself, not the Linux model server.

## Current limitations

This is still the initial planning protocol, not the completed autonomous
developer. The reference client is host-side Python and is not embedded in the
freestanding bootstrap. The gateway currently returns plans but does not yet
create a source workspace, apply model-generated patches, run builds/tests or
publish artifacts. Those are the next implementation steps. Do not expose this
development HTTP service to an untrusted network.
