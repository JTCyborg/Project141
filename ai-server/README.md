# Project141 gateway connected to the existing Ollama host

The local model server is already running on the separate Linux machine named
\`ai-server\`, using Ollama on port \`11434\`. Project141's gateway runs on the
machine containing the Project141 checkout (Windows/WSL2) and connects to
Ollama over the LAN. No model installation or download is required.

## Start the Project141 gateway on the Project141 development PC

From the repository root in PowerShell:

    py -3 ai-server\server.py

The defaults are configured for:
- Existing Ollama API: \`http://ai-server:11434/v1/chat/completions\`
- Existing model: \`qwen3.5:4b\`
- Project141 gateway: \`0.0.0.0:8787\`

If the Project141 gateway is run inside WSL2 and the hostname \`ai-server\`
does not resolve there, set \`PROJECT141_MODEL_ENDPOINT\` to the server's LAN
IP address before starting it. Other settings can be overridden with
\`PROJECT141_BIND\`, \`PROJECT141_PORT\`, \`PROJECT141_MODEL_NAME\`, and
\`PROJECT141_MODEL_API_KEY\`.

Check the gateway from PowerShell:

    Invoke-RestMethod http://127.0.0.1:8787/v1/health

The response should identify model \`qwen3.5:4b\` and the Ollama endpoint.
This checks gateway liveness, not model inference.

## Send a real task to the existing model

In a second PowerShell window, from the repository root:

    py -3 agent\client.py --server http://127.0.0.1:8787 --goal "Create a concrete, testable implementation plan for the Project141 autonomous OS development loop. Prioritize a server-side source workspace, model-generated patches, isolated builds, QEMU tests, and feedback of failures to the model. Do not propose physical disk writes."

The request travels from the reference agent to the Project141 gateway, then
over the LAN to the already-running Ollama model. A successful response contains
a validated JSON plan with \`execution_status=proposal_only\`.

If the gateway is on another machine, use that machine's LAN address instead of
127.0.0.1 in the client command.

## Current limitations

This is still the initial planning protocol, not the completed autonomous
developer. The reference client is host-side Python and is not embedded in the
freestanding bootstrap. The gateway currently returns plans but does not yet
create a source workspace, apply model-generated patches, run builds/tests or
publish artifacts. Those are the next implementation steps. Do not expose this
development HTTP service to an untrusted network.
