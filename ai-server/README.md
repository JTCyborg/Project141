# Project141 AI gateway and local model

The model server already runs on the separate Linux computer. The Project141
gateway runs on the Windows development PC and forwards requests to its
OpenAI-compatible Ollama API.

## Start the gateway

From the repository root in PowerShell:

    $env:PROJECT141_MODEL_ENDPOINT = "http://192.168.1.133:11434/v1/chat/completions"
    $env:PROJECT141_MODEL_NAME = "qwen3.5:4b"
    py -3 .\ai-server\server.py

The gateway listens on `0.0.0.0:8787`. Keep this PowerShell window open.
The model server does not need to be restarted.

## Run the connectivity check

In a second PowerShell window:

    py -3 .\agent\client.py --server http://127.0.0.1:8787 --goal "Plan Project141 bootstrap-agent development"

This checks the session, model request and response path. It returns a
proposal only; it does not edit source files.

## Run the autonomous development worker

Still from the repository root, use a new workspace path:

    py -3 .\agent\worker.py --source C:\Temp\trdos\141 --workspace C:\Temp\trdos\141-agent-work --iterations 3

The worker copies the source checkout into that isolated directory, asks the
model for bounded file replacements, applies permitted text files, and runs
only named jobs: Python unit tests and the WSL2 `make` build. Results are
reported to the model on the next iteration. The source checkout is not
modified. The workspace must not already exist.

The worker does not execute arbitrary model commands and does not access or
write physical disks. Review the isolated workspace before manually merging
any changes. The report endpoint currently acknowledges reports in memory;
durable audit storage is not implemented.

Do not expose this development HTTP gateway to an untrusted network. Production
bootstrap-agent communication will require TLS, device identity, signed
artifacts and a hardened authorization policy.
