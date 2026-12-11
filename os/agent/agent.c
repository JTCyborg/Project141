#include "agent.h"

static struct agent_plan_step plan[AGENT_PLAN_MAX_STEPS];
static uint32_t plan_count;
static uint8_t plan_finalized;

static uint32_t bounded_length(const char *value, uint32_t limit) {
    if (value == 0) return limit;
    uint32_t n = 0;
    while (n < limit && value[n] != 0) ++n;
    return n;
}

static int copy_field(char *destination, uint32_t capacity,
                      const char *source) {
    uint32_t length = bounded_length(source, capacity);
    if (source == 0 || length == 0 || length >= capacity) return 0;
    for (uint32_t i = 0; i < length; ++i) destination[i] = source[i];
    destination[length] = 0;
    return 1;
}

static int kind_allowed(const char *kind) {
    static const char *const allowed[] = {
        "inspect", "design", "write_source_proposal", "build", "test", "review"
    };
    if (kind == 0) return 0;
    for (uint32_t i = 0; i < sizeof(allowed) / sizeof(allowed[0]); ++i) {
        uint32_t j = 0;
        while (kind[j] != 0 && allowed[i][j] == kind[j]) ++j;
        if (kind[j] == 0 && allowed[i][j] == 0) return 1;
    }
    return 0;
}

void agent_plan_reset(void) {
    for (uint32_t i = 0; i < AGENT_PLAN_MAX_STEPS; ++i) {
        for (uint32_t j = 0; j < sizeof(plan[i]); ++j)
            ((uint8_t *)&plan[i])[j] = 0;
    }
    plan_count = 0;
    plan_finalized = 0;
}

int agent_plan_add(const char *id, const char *kind, const char *description) {
    if (plan_finalized || plan_count >= AGENT_PLAN_MAX_STEPS ||
        !kind_allowed(kind) || bounded_length(id, sizeof(plan[0].id)) == 0 ||
        bounded_length(description, sizeof(plan[0].description)) == 0 ||
        bounded_length(id, sizeof(plan[0].id)) >= sizeof(plan[0].id) ||
        bounded_length(kind, sizeof(plan[0].kind)) >= sizeof(plan[0].kind) ||
        bounded_length(description, sizeof(plan[0].description)) >=
            sizeof(plan[0].description))
        return 0;

    for (uint32_t i = 0; i < plan_count; ++i) {
        uint32_t j = 0;
        while (plan[i].id[j] != 0 && plan[i].id[j] == id[j]) ++j;
        if (plan[i].id[j] == 0 && id[j] == 0) return 0;
    }

    struct agent_plan_step *entry = &plan[plan_count];
    if (!copy_field(entry->id, sizeof(entry->id), id) ||
        !copy_field(entry->kind, sizeof(entry->kind), kind) ||
        !copy_field(entry->description, sizeof(entry->description), description)) {
        for (uint32_t j = 0; j < sizeof(*entry); ++j)
            ((uint8_t *)entry)[j] = 0;
        return 0;
    }
    entry->state = AGENT_STEP_READY;
    ++plan_count;
    return 1;
}

int agent_plan_finalize(void) {
    if (plan_finalized || plan_count == 0) return 0;
    plan_finalized = 1;
    return 1;
}

int agent_plan_claim_next(uint32_t *index,
                          const struct agent_plan_step **step) {
    if (!plan_finalized || index == 0 || step == 0) return -1;
    for (uint32_t i = 0; i < plan_count; ++i)
        if (plan[i].state == AGENT_STEP_CLAIMED) return 0;
    for (uint32_t i = 0; i < plan_count; ++i) {
        if (plan[i].state == AGENT_STEP_READY) {
            plan[i].state = AGENT_STEP_CLAIMED;
            *index = i;
            *step = &plan[i];
            return 1;
        }
    }
    return 0;
}

int agent_plan_release(uint32_t index) {
    if (index >= plan_count || plan[index].state != AGENT_STEP_CLAIMED)
        return 0;
    plan[index].state = AGENT_STEP_READY;
    return 1;
}

int agent_plan_complete(uint32_t index, int success) {
    if (index >= plan_count || plan[index].state != AGENT_STEP_CLAIMED)
        return 0;
    plan[index].state = success ? AGENT_STEP_SUCCEEDED : AGENT_STEP_FAILED;
    return 1;
}

int agent_plan_retry(uint32_t index) {
    if (index >= plan_count || plan[index].state != AGENT_STEP_FAILED)
        return 0;
    plan[index].state = AGENT_STEP_READY;
    return 1;
}

int agent_plan_block(uint32_t index) {
    if (index >= plan_count || plan[index].state != AGENT_STEP_CLAIMED)
        return 0;
    plan[index].state = AGENT_STEP_BLOCKED;
    return 1;
}


static uint64_t plan_fingerprint(void) {
    uint64_t hash = 1469598103934665603ull;
    for (uint32_t i = 0; i < plan_count; ++i) {
        const char *fields[3] = {plan[i].id, plan[i].kind, plan[i].description};
        for (uint32_t field = 0; field < 3u; ++field) {
            const char *p = fields[field];
            while (*p) {
                hash ^= (uint8_t)*p++;
                hash *= 1099511628211ull;
            }
            hash ^= 0xffu;
            hash *= 1099511628211ull;
        }
    }
    hash ^= plan_count;
    hash *= 1099511628211ull;
    return hash;
}

int agent_plan_export_state(uint64_t *fingerprint, uint8_t *states,
                            uint32_t capacity, uint32_t *count) {
    if (!plan_finalized || !fingerprint || !states || !count ||
        capacity < plan_count)
        return 0;
    *fingerprint = plan_fingerprint();
    *count = plan_count;
    for (uint32_t i = 0; i < plan_count; ++i)
        states[i] = plan[i].state;
    return 1;
}

int agent_plan_import_state(uint64_t fingerprint, const uint8_t *states,
                            uint32_t count) {
    if (!plan_finalized || !states || count != plan_count ||
        fingerprint != plan_fingerprint())
        return 0;
    for (uint32_t i = 0; i < count; ++i) {
        uint8_t state = states[i];
        if (state < AGENT_STEP_READY || state > AGENT_STEP_BLOCKED)
            return 0;
    }
    /* Validate the whole snapshot before mutating any live plan state. */
    for (uint32_t i = 0; i < count; ++i)
        plan[i].state = states[i] == AGENT_STEP_CLAIMED ?
                        AGENT_STEP_READY : states[i];
    return 1;
}

const struct agent_plan_step *agent_plan_get(uint32_t index) {
    return index < plan_count ? &plan[index] : 0;
}

uint32_t agent_plan_count(void) {
    return plan_count;
}

uint32_t agent_plan_count_state(enum agent_step_state state) {
    uint32_t count = 0;
    for (uint32_t i = 0; i < plan_count; ++i)
        if (plan[i].state == (uint8_t)state) ++count;
    return count;
}
