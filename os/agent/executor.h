#ifndef PROJECT141_EXECUTOR_H
#define PROJECT141_EXECUTOR_H

#include <stdint.h>
#include "agent.h"
#include "workspace.h"

enum agent_executor_action {
    AGENT_EXECUTOR_IDLE = 0,
    AGENT_EXECUTOR_NEEDS_INFERENCE = 1,
    AGENT_EXECUTOR_BLOCKED = 2,
    AGENT_EXECUTOR_ERROR = -1
};

struct agent_executor_job {
    uint32_t index;
    const struct agent_plan_step *step;
    enum agent_executor_action action;
};

/* Claims the next plan entry and classifies it for the native executor.
 * Build/test remain blocked until a real compiler/process runner exists. */
enum agent_executor_action agent_executor_next(struct agent_executor_job *job);

/* Stores model-produced analysis/proposal as a workspace artifact and marks
 * the claimed plan entry successful. This never edits source files or disks. */
int agent_executor_run_local(const struct agent_executor_job *job,
                             char *path_out, uint32_t path_capacity);
int agent_executor_store_result(const struct agent_executor_job *job,
                                const char *content, uint32_t length,
                                char *path_out, uint32_t path_capacity);

#endif
