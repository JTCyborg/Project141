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

The runner reads `ai-server/provider.json`. OpenAI-compatible example:

```json
{
  "provider_name": "Ollama on LAN",
  "api_type": "openai-compatible",
  "base_url": "http://127.0.0.1:11434/v1",
  "model": "qwen3.5:4b",
  "api_key_env": "PROJECT141_MODEL_API_KEY"
}
```

For providers supported by LiteLLM, set `api_type` to `litellm` and
`litellm_model` to a provider-qualified model name such as
`anthropic/claude-sonnet-4-5`, `gemini/gemini-2.5-pro`, or
`openai/gpt-4.1`. Set `api_key_env` to the environment variable containing
the provider key. Optional `model_kwargs` are passed to LiteLLM.

Python 3.10+ is required. The first launch needs package-index access.

### Execution boundary

This is a host-side coding agent, not the native kernel agent. The upstream
local environment executes model-generated bash commands on the host with the
copied workspace as its working directory. The source checkout is not the
working tree, but this local mode is **not an OS security sandbox**. Use only a
trusted model/provider and task. For stronger isolation, run it inside a
disposable VM/container.

## Other agent components

- `worker.py`: existing gateway-driven worker prototype.
- `autonomous.py`: existing bounded-tool experimental runner.
- `os/agent/`: separate freestanding C agent running in the target OS; the
  Python Mini-SWE-Agent does not run inside the kernel or replace it.
