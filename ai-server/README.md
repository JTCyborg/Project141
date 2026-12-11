# Project141 AI gateway and local model

The model server already runs on the separate Linux computer. The Project141
gateway runs on the Windows development PC and forwards requests to its
OpenAI-compatible Ollama API.

## Configure an AI provider

Choose the provider in `ai-server/provider.json`. The profile is read at
gateway startup; API keys should be supplied through the named environment
variable and are not committed to Git.

All profiles use the same Project141 planner/task/iteration interface. The
adapter translates requests and normalizes responses for these provider APIs:

- `openai-compatible`: OpenAI-compatible services such as Ollama, LM Studio,
  vLLM and OpenRouter.
- `anthropic`: Anthropic Messages API.
- `gemini`: Google Gemini generateContent API.

Example OpenAI-compatible profile:

    {
      "provider_name": "Ollama on LAN",
      "api_type": "openai-compatible",
      "base_url": "http://192.168.1.133:11434/v1",
      "model": "qwen3.5:4b",
      "api_key_env": "PROJECT141_MODEL_API_KEY"
    }

Example Anthropic profile:

    {
      "provider_name": "Anthropic",
      "api_type": "anthropic",
      "base_url": "https://api.anthropic.com",
      "model": "claude-sonnet-4-5",
      "api_key_env": "ANTHROPIC_API_KEY"
    }

Example Gemini profile:

    {
      "provider_name": "Google Gemini",
      "api_type": "gemini",
      "base_url": "https://generativelanguage.googleapis.com",
      "model": "gemini-2.5-pro",
      "api_key_env": "GEMINI_API_KEY"
    }

For several selectable providers, copy `provider-profiles.example.json`
to `provider.json` and edit the profiles. The profile IDs are the names sent
by the native console; the supplied example uses `OPENAI`, `ANTHROPIC` and
`GEMINI`. Set `default_profile` to the profile used at startup. API keys stay
in environment variables named by each profile's `api_key_env` field.

In the running Project141 framebuffer console, enter `AI PROVIDER` to see the
current selection, or use `AI PROVIDER DEFAULT`, `AI PROVIDER OPENAI`,
`AI PROVIDER ANTHROPIC` or `AI PROVIDER GEMINI`. The selection is held in
kernel RAM and is attached to subsequent plan/task/iteration requests. It is
not yet persisted across reboot; the gateway profile file is the persistent
configuration. The initial plan may already have been requested during boot,
so select the provider as early as possible after the console appears.

For a compatible custom endpoint, set `endpoint` explicitly. Anthropic profiles
may set `anthropic_version` (default `2023-06-01`). The legacy
`PROJECT141_MODEL_ENDPOINT`, `PROJECT141_MODEL_NAME` and
`PROJECT141_MODEL_API_KEY` environment overrides remain supported for the
default profile.

This provides selectable gateway-side provider adapters, not direct provider
transport from the freestanding kernel. The kernel still communicates with
the Project141 gateway over its current plain HTTP transport; production use
requires native TLS with certificate validation, secure credential handling
and authenticated gateway configuration. Proprietary APIs need a dedicated
adapter rather than being assumed compatible.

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


## Native Ollama tool calling

The authenticated `POST /v1/agent/tools` endpoint enables the OpenAI-compatible
Ollama tool-calling protocol. Send the normal session credentials and a
`goal`. The gateway advertises project tools, preserves assistant
`tool_calls` messages, executes each function, appends `role=tool` results,
and continues until the model returns a final message.

Available functions: `list_files`, `read_file`, `write_file`,
`search_files`, and `run_command`. Set
`PROJECT141_TOOL_WORKSPACE` to the project root before starting the gateway.
Paths passed to file tools are resolved and rejected if they escape that root.
The command tool runs a shell in that directory **with the gateway process'
operating-system permissions**; a shell command can access other host resources.
Only use this endpoint with a trusted model and trusted authenticated clients.
Do not expose the gateway to untrusted networks. The current tool-call adapter
is for OpenAI-compatible APIs (including Ollama); Anthropic and Gemini profiles
return HTTP 501 until their native tool schemas and result formats are adapted.
