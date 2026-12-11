#include "provider.h"

static const struct p141_ai_provider_definition providers[P141_AI_PROVIDER_COUNT] = {
    { P141_AI_OLLAMA, P141_AI_API_OLLAMA, P141_AI_AUTH_NONE,
      "Ollama", "192.168.1.133", 11434u, 0u, "/api/tags", "/api/chat" },
    { P141_AI_GEMINI, P141_AI_API_GEMINI, P141_AI_AUTH_QUERY_KEY,
      "Google Gemini", "generativelanguage.googleapis.com", 443u, 1u,
      "/v1beta/models", "/v1beta/models/{model}:generateContent" },
    { P141_AI_GROQ, P141_AI_API_OPENAI_COMPATIBLE, P141_AI_AUTH_BEARER,
      "Groq", "api.groq.com", 443u, 1u,
      "/openai/v1/models", "/openai/v1/chat/completions" },
    { P141_AI_OPENROUTER, P141_AI_API_OPENAI_COMPATIBLE, P141_AI_AUTH_BEARER,
      "OpenRouter", "openrouter.ai", 443u, 1u,
      "/api/v1/models", "/api/v1/chat/completions" },
    { P141_AI_OPENAI, P141_AI_API_OPENAI_RESPONSES, P141_AI_AUTH_BEARER,
      "OpenAI", "api.openai.com", 443u, 1u,
      "/v1/models", "/v1/responses" },
    { P141_AI_ANTHROPIC, P141_AI_API_ANTHROPIC, P141_AI_AUTH_ANTHROPIC_KEY,
      "Anthropic", "api.anthropic.com", 443u, 1u,
      "/v1/models", "/v1/messages" }
};

void p141_ai_connection_init(struct p141_ai_connection *connection,
                             enum p141_ai_provider_id provider) {
    const struct p141_ai_provider_definition *definition =
        p141_ai_provider_get(provider);
    if (!connection || !definition) return;
    uint8_t *bytes = (uint8_t *)connection;
    for (uint32_t i = 0u; i < sizeof(*connection); ++i) bytes[i] = 0u;
    connection->provider = provider;
    uint32_t i = 0u;
    while (definition->default_host[i] != '\0' &&
           i + 1u < sizeof(connection->host)) {
        connection->host[i] = definition->default_host[i];
        ++i;
    }
    connection->host[i] = '\0';
    connection->port = definition->default_port;
    connection->timeout_ms = 30000u;
    connection->context_tokens = 8192u;
    connection->use_tls = definition->tls_required;
    connection->enabled = 1u;
    /* Model discovery is provider-specific; "auto" is not sent as a model ID. */
    connection->model[0] = 'a';
    connection->model[1] = 'u';
    connection->model[2] = 't';
    connection->model[3] = 'o';
    connection->model[4] = '\0';
}

static uint32_t bounded_length(const char *text, uint32_t capacity) {
    uint32_t length = 0u;
    if (!text) return capacity;
    while (length < capacity && text[length] != '\0') ++length;
    return length;
}

static int valid_host_character(char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
           (c >= '0' && c <= '9') || c == '.' || c == '-';
}

const struct p141_ai_provider_definition *
p141_ai_provider_get(enum p141_ai_provider_id id) {
    if ((uint32_t)id >= P141_AI_PROVIDER_COUNT) return 0;
    return &providers[(uint32_t)id];
}

int p141_ai_connection_validate(const struct p141_ai_connection *connection) {
    if (!connection || !p141_ai_provider_get(connection->provider) ||
        connection->port == 0u || connection->timeout_ms < 1000u ||
        connection->timeout_ms > 300000u ||
        connection->context_tokens < 256u ||
        connection->context_tokens > 1048576u)
        return 0;

    uint32_t host_length = bounded_length(connection->host,
                                           sizeof(connection->host));
    uint32_t model_length = bounded_length(connection->model,
                                            sizeof(connection->model));
    uint32_t key_length = bounded_length(connection->api_key,
                                          sizeof(connection->api_key));
    if (host_length == 0u || host_length >= sizeof(connection->host) ||
        model_length == 0u || model_length >= sizeof(connection->model) ||
        key_length >= sizeof(connection->api_key))
        return 0;

    for (uint32_t i = 0; i < host_length; ++i)
        if (!valid_host_character(connection->host[i])) return 0;

    const struct p141_ai_provider_definition *definition =
        p141_ai_provider_get(connection->provider);
    if (definition->tls_required && !connection->use_tls)
        return 0;
    if (!definition->tls_required && connection->use_tls) return 0;
    if (definition->auth != P141_AI_AUTH_NONE && key_length == 0u) return 0;
    if (definition->auth == P141_AI_AUTH_NONE && key_length != 0u) return 0;
    return 1;
}
