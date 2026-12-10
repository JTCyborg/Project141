# Project141 development agents

## Vendored Mini-SWE-Agent — primary host coding agent

Project141 includes the upstream **Mini-SWE-Agent 2.4.6** core under
`vendor/minisweagent/`, licensed under MIT. The upstream implementation is
retained for the agent loop, tool-call handling, LiteLLM model adapter, local
command environment, retries, and trajectory serialization. Attribution and
the original license are in `vendor/mini-swe-agent/`.

Run `Run-Project141-AI-Worker.bat`. The launcher creates a Python virtual
environment, installs the runtime dependencies, asks for a task, and starts
the vendored agent. The runner creates a new timestamped workspace beside the
checkout, keeps the source checkout separate, and saves the trajectory beside
the workspace. On Windows it invokes Bash through WSL2; on Linux it uses the
host Bash environment.

The runner first reads `agent/provider.json` when present. If it is absent,
it falls back to the existing `ai-server/provider.json` profile.

For an OpenAI-compatible endpoint, copy `agent/provider.example.json` to
`agent/provider.json` and set the endpoint/model. Example:

```json
{
  "provider_name": "Ollama on LAN",
  "api_type": "openai-compatible",
  "base_url": "http://127.0.0.1:11434/v1",
  "model": "qwen3.5:4b",
  "api_key_env": "PROJECT141_MODEL_API_KEY"
}
```

For any provider supported by LiteLLM, copy
`agent/provider.litellm.example.json` to `agent/provider.json`, set
`litellm_model`, and set `api_key_env` to the environment variable containing
the provider key. Optional `model_kwargs` are passed to LiteLLM. This supports
LiteLLM's provider integrations rather than only OpenAI-compatible servers.

Python 3.10+ is required. The first launch needs package-index access.

### Execution boundary

This is a host-side coding agent, not the native kernel agent. The upstream
local environment executes model-generated bash commands on the host with the
copied workspace as its working directory. The source checkout is not the
working tree, but this local mode is **not an OS security sandbox**. Use only a
trusted model/provider and task. For stronger isolation, run it inside a
disposable VM/container.

The generated workspace is named `<repo>-agent-work-<timestamp>` and contains
the base-commit marker expected by `Upload-Project141-AI-Changes.bat`. Review
the resulting changes before reverse synchronization.

## Other agent components

- `worker.py`: existing gateway-driven worker prototype.
- `autonomous.py`: existing bounded-tool experimental runner.
- `os/agent/`: separate freestanding C agent running in the target OS; the
  Python Mini-SWE-Agent does not run inside the kernel or replace that native
  component.
