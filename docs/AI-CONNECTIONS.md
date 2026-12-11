# AI Connections

The native framebuffer UI exposes the provider catalogue from the running kernel.

## Open the screens

At the Project141 console, enter:

- \`AI CONNECTIONS\` — open the provider manager.
- \`AI MODELS\` — reopen the discovered Ollama model list after Ollama has connected.
- \`AI PROVIDER\` — print the currently selected provider identifier.

The native Providers and Models screens are adapted from the corresponding screen structure in [ducks/llm-tui](https://github.com/ducks/llm-tui) (MIT): provider list, default marker, selected-provider details, dedicated keybinding footer, and model-list layout. The UI is ported to Project141's freestanding C framebuffer; the upstream Rust TUI runtime is not included.

## Provider screen keys

- \`Up\` / \`Down\` — move through the provider list.
- \`1\`–\`6\` — select a provider directly.
- \`Enter\` — connect; for Ollama this fetches the model catalog.
- \`T\` — test the selected endpoint. For Ollama this performs the real model-catalog request; cloud providers report that TLS is pending.
- \`E\` — edit the selected provider profile.
- \`S\` — mark the selected provider as the default for this boot session.
- \`Esc\` — close the screen.

## Profile editor keys

- \`Up\` / \`Down\` — choose Host/IP, Port, Model ID, or API Key.
- \`Enter\` — edit the highlighted field.
- Type to enter or extend the value; \`Backspace\` deletes the last character.
- \`Enter\` saves the value; \`Esc\` cancels value editing or leaves the editor.
- API key characters are masked on screen.

## Model screen keys

- \`Up\` / \`Down\` — move through discovered Ollama models.
- \`1\`–\`8\` — quick-select a model.
- \`Enter\` — use the selected model.
- \`Esc\` — return to the console.

## Registered providers

| Provider | Default endpoint | Authentication | API |
|---|---|---|---|
| Ollama | \`192.168.1.133:11434\` | None | \`/api/tags\`, \`/api/chat\` |
| Gemini | \`generativelanguage.googleapis.com:443\` | Query API key | Gemini models / generateContent |
| Groq | \`api.groq.com:443\` | Bearer token | OpenAI-compatible |
| OpenRouter | \`openrouter.ai:443\` | Bearer token | OpenAI-compatible |
| OpenAI | \`api.openai.com:443\` | Bearer token | Responses API |
| Anthropic | \`api.anthropic.com:443\` | Anthropic API key | Messages API |

## Current implementation boundary

The profile editor supports DNS names for cloud profiles; the active Ollama transport currently requires an IPv4 address. Profile values and the default-provider choice exist in RAM only and reset at reboot.

The other five provider definitions describe their real API hosts, authentication methods, model-catalog endpoints, and chat endpoints. They are deliberately not marked connected: native HTTPS/TLS, certificate-chain and hostname verification, trusted time, secure runtime credential entry, and provider-specific request/response adapters are not yet integrated. Selecting a cloud provider therefore sends no request and does not silently fall back to Ollama.

The API key entered in the editor is kept only in the runtime profile in RAM. It is not printed, logged, copied to the workspace, or committed to Git. It is lost on reboot. Persistent profile storage and credentials remain blocked until an encrypted credential store and unlock flow are implemented.
