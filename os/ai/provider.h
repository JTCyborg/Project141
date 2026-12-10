#ifndef PROJECT141_AI_PROVIDER_H
#define PROJECT141_AI_PROVIDER_H

#include <stdint.h>

#define P141_AI_PROVIDER_COUNT 6u
#define P141_AI_HOST_CAPACITY 128u
#define P141_AI_MODEL_CAPACITY 96u
#define P141_AI_KEY_CAPACITY 256u

enum p141_ai_provider_id {
    P141_AI_OLLAMA = 0,
    P141_AI_GEMINI,
    P141_AI_GROQ,
    P141_AI_OPENROUTER,
    P141_AI_OPENAI,
    P141_AI_ANTHROPIC
};

enum p141_ai_api_kind {
    P141_AI_API_OLLAMA = 0,
    P141_AI_API_GEMINI,
    P141_AI_API_OPENAI_COMPATIBLE,
    P141_AI_API_OPENAI_RESPONSES,
    P141_AI_API_ANTHROPIC
};

enum p141_ai_auth_kind {
    P141_AI_AUTH_NONE = 0,
    P141_AI_AUTH_BEARER,
    P141_AI_AUTH_QUERY_KEY,
    P141_AI_AUTH_ANTHROPIC_KEY
};

struct p141_ai_provider_definition {
    enum p141_ai_provider_id id;
    enum p141_ai_api_kind api;
    enum p141_ai_auth_kind auth;
    const char *name;
    const char *default_host;
    uint16_t default_port;
    uint8_t tls_required;
    const char *models_path;
    const char *chat_path;
};

struct p141_ai_connection {
    enum p141_ai_provider_id provider;
    char host[P141_AI_HOST_CAPACITY];
    uint16_t port;
    char model[P141_AI_MODEL_CAPACITY];
    char api_key[P141_AI_KEY_CAPACITY];
    uint32_t timeout_ms;
    uint32_t context_tokens;
    uint8_t use_tls;
    uint8_t enabled;
};

const struct p141_ai_provider_definition *
p141_ai_provider_get(enum p141_ai_provider_id id);

/* Initialize a runtime-only connection profile from provider defaults. */
void p141_ai_connection_init(struct p141_ai_connection *connection,
                             enum p141_ai_provider_id provider);

/* Validates user-editable connection fields. It never logs or exposes keys. */
int p141_ai_connection_validate(const struct p141_ai_connection *connection);

#endif
