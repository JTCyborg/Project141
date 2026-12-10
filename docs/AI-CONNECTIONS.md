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

The screen is a native runtime connection editor. Select a provider with Up/Down, press `E`, choose Host/IP, Port, Model ID, or API Key with Up/Down, then press Enter and type the value. Enter applies the value; Esc cancels the value edit or leaves edit mode. API keys are masked on screen. The editor supports DNS names for cloud profiles; the active Ollama transport currently requires an IPv4 address. Profile values exist in RAM only and are reset at reboot.

The other five provider definitions describe their real API hosts, authentication methods, model-catalog endpoints, and chat endpoints. They are deliberately not marked connected: native HTTPS/TLS, certificate-chain and hostname verification, trusted time, secure runtime credential entry, and provider-specific request/response adapters are not yet integrated. Selecting a cloud provider therefore sends no request and does not silently fall back to Ollama.

The API key entered in the editor is kept only in the runtime profile in RAM. It is not printed, logged, copied to the workspace, or committed to Git. It is lost on reboot. Persistent profile storage and credentials remain blocked until an encrypted credential store and unlock flow are implemented.
