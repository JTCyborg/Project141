#include "provider.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>

static void fill_connection(struct p141_ai_connection *c,
                            enum p141_ai_provider_id id) {
    const struct p141_ai_provider_definition *d = p141_ai_provider_get(id);
    memset(c, 0, sizeof(*c));
    c->provider = id;
    snprintf(c->host, sizeof(c->host), "%s", d->default_host);
    c->port = d->default_port;
    snprintf(c->model, sizeof(c->model), "%s", "test-model");
    if (d->auth != P141_AI_AUTH_NONE)
        snprintf(c->api_key, sizeof(c->api_key), "%s", "runtime-test-key");
    c->timeout_ms = 30000u;
    c->context_tokens = 8192u;
    c->use_tls = d->tls_required;
    c->enabled = 1u;
}

int main(void) {
    struct p141_ai_connection c;
    for (uint32_t i = 0; i < P141_AI_PROVIDER_COUNT; ++i) {
        const struct p141_ai_provider_definition *d =
            p141_ai_provider_get((enum p141_ai_provider_id)i);
        p141_ai_connection_init(&c, (enum p141_ai_provider_id)i);
        assert(c.provider == (enum p141_ai_provider_id)i);
        assert(strcmp(c.host, d->default_host) == 0);
        assert(c.port == d->default_port);
        assert(c.model[0] == 'a' && c.model[1] == 'u');
        assert(c.use_tls == d->tls_required);
        assert(c.enabled == 1u);
        assert(c.api_key[0] == 0);
    }
    for (uint32_t i = 0; i < P141_AI_PROVIDER_COUNT; ++i) {
        const struct p141_ai_provider_definition *d =
            p141_ai_provider_get((enum p141_ai_provider_id)i);
        assert(d != 0 && d->name != 0 && d->models_path[0] == '/');
        assert(d->chat_path[0] == '/');
        fill_connection(&c, (enum p141_ai_provider_id)i);
        assert(p141_ai_connection_validate(&c));
    }
    assert(p141_ai_provider_get((enum p141_ai_provider_id)99) == 0);

    fill_connection(&c, P141_AI_GROQ);
    c.use_tls = 0u;
    assert(!p141_ai_connection_validate(&c));
    c.use_tls = 1u;
    c.port = 8443u;
    assert(p141_ai_connection_validate(&c));
    fill_connection(&c, P141_AI_OPENAI);
    c.api_key[0] = 0;
    assert(!p141_ai_connection_validate(&c));
    fill_connection(&c, P141_AI_OLLAMA);
    c.api_key[0] = 'x';
    assert(!p141_ai_connection_validate(&c));
    fill_connection(&c, P141_AI_OLLAMA);
    c.host[0] = ' ';
    assert(!p141_ai_connection_validate(&c));

    puts("AI provider profile tests: PASS");
    return 0;
}
