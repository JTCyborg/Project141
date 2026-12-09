# Project141 remote AI server

Run this service on the machine hosting the local AI model. The bootstrap PC
initiates an outbound connection. The model endpoint is configurable and uses
the OpenAI-compatible Chat Completions API.

## Run

Python 3.10+; no third-party packages are required.

Linux:

    export PROJECT141_BIND=0.0.0.0
    export PROJECT141_PORT=8787
    export PROJECT141_MODEL_ENDPOINT=http://127.0.0.1:1234/v1/chat/completions
    export PROJECT141_MODEL_NAME=your-model-name
    python3 ai-server/server.py

Set PROJECT141_MODEL_API_KEY if the model server requires a bearer key.
For an Ollama OpenAI-compatible endpoint, a common URL is
http://127.0.0.1:11434/v1/chat/completions; set the model name to one installed
on that server. Other compatible servers can be configured similarly.

Check liveness with GET http://SERVER:8787/v1/health. This does not yet test
the model backend; the first plan request does.

## First integration test

From another terminal (or the bootstrap PC when the reference client is copied):

    python3 agent/client.py --server http://SERVER:8787 \
      --goal "Plan the next safe, testable milestone for Project141"

The client enrolls a temporary session, submits a planning request, prints the
model-generated plan and reports that it received the plan.

## Current limitations

This is the first vertical integration slice, not the finished autonomous
developer. The client is a host-side Python reference implementation; it is
not yet compiled into the freestanding bootstrap. Sessions are memory-only.
The server does not yet create a source workspace, modify files, run builds,
execute tests, publish signed artifacts or install an OS. Those are subsequent
milestones. Do not expose this development HTTP service to an untrusted network.
Use HTTPS, device enrollment and durable policy/audit services before deployment.
