#ifndef PROJECT141_AGENT_H
#define PROJECT141_AGENT_H

#include <stdint.h>

#define AGENT_PLAN_MAX_STEPS 12u

enum agent_step_state {
    AGENT_STEP_EMPTY = 0,
    AGENT_STEP_READY = 1,
    AGENT_STEP_CLAIMED = 2,
    AGENT_STEP_SUCCEEDED = 3,
    AGENT_STEP_FAILED = 4,
    AGENT_STEP_BLOCKED = 5
};

struct agent_plan_step {
    char id[32];
    char kind[32];
    char description[512];
    uint8_t state;
};

/* Fixed-capacity native task queue. No allocation, filesystem or shell access. */
void agent_plan_reset(void);
int agent_plan_add(const char *id, const char *kind, const char *description);
int agent_plan_finalize(void);
int agent_plan_claim_next(uint32_t *index, const struct agent_plan_step **step);
int agent_plan_release(uint32_t index);
int agent_plan_complete(uint32_t index, int success);
int agent_plan_retry(uint32_t index);
int agent_plan_block(uint32_t index);
uint32_t agent_plan_count(void);
uint32_t agent_plan_count_state(enum agent_step_state state);

#endif
