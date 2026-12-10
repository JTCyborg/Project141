# AI Connections

The native framebuffer UI exposes the provider catalogue from the running kernel.

## Open the screens

At the Project141 console, enter:

- `AI CONNECTIONS` — open the provider catalogue.
- `AI MODELS` — reopen the discovered Ollama model list after Ollama has connected.
- `AI PROVIDER` — print the currently selected provider identifier.

In the provider catalogue, use Up/Down to inspect the six registered providers, Enter to select, and Esc to close. The selected provider detail panel displays its configured default host and port, authentication scheme, transport requirement, model-list endpoint, and chat endpoint.

## Registered providers

| Provider | Default endpoint | Authentication | API |
|---|---|---|---|
| Ollama | `192.168.1.133:11434` | None | `/api/tags`, `/api/chat` |
| Gemini | `generativelanguage.googleapis.com:443` | Query API key | Gemini models / generateContent |
| Groq | `api.groq.com:443` | Bearer token | OpenAI-compatible |
| OpenRouter | `openrouter.ai:443` | Bearer token | OpenAI-compatible |
| OpenAI | `api.openai.com:443` | Bearer token | Responses API |
| Anthropic | `api.anthropic.com:443` | Anthropic API key | Messages API |

## Current implementation boundary

This screen is a native provider/API catalogue, not yet a persistent connection editor. The active runtime still connects only to the configured Ollama LAN endpoint and discovers its models through the real Ollama API.

The other five provider definitions describe their real API hosts, authentication methods, model-catalog endpoints, and chat endpoints. They are deliberately not marked connected: native HTTPS/TLS, certificate-chain and hostname verification, trusted time, secure runtime credential entry, and provider-specific request/response adapters are not yet integrated. Selecting a cloud provider therefore sends no request and does not silently fall back to Ollama.

No API keys are stored in the kernel, configuration files, serial logs, workspace, or Git. A future credential editor must use an encrypted credential store; plaintext persistent API keys are not acceptable.
