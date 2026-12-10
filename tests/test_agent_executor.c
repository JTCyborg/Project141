#include <assert.h>
#include <string.h>
#include "../os/agent/agent.h"
#include "../os/agent/executor.h"
#include "../os/agent/workspace.h"
#include "../os/agent/audit.h"

int main(void) {
    struct agent_executor_job job;
    char path[64];
    static const char report[] = "Inspection report";
    static const char design[] = "Design result";
    agent_plan_reset(); agent_workspace_reset(); audit_reset();
    assert(agent_plan_add("inspect-1", "inspect", "Inspect native state"));
    assert(agent_plan_add("design-1", "design", "Design task lifecycle"));
    assert(agent_plan_add("build-1", "build", "Build kernel"));
    assert(agent_plan_finalize());
    assert(agent_executor_next(&job) == AGENT_EXECUTOR_NEEDS_INFERENCE);
    assert(job.index == 0 && job.step != 0);
    assert(agent_executor_store_result(&job, report, sizeof(report)-1,
                                       path, sizeof(path)));
    assert(strcmp(path, "os/agent/results/step-01.md") == 0);
    assert(agent_workspace_count() == 1);
    assert(agent_executor_next(&job) == AGENT_EXECUTOR_NEEDS_INFERENCE);
    assert(job.index == 1 && job.step != 0);
    assert(agent_executor_store_result(&job, design, sizeof(design)-1,
                                       path, sizeof(path)));
    assert(agent_workspace_count() == 1);
    const struct agent_workspace_file *artifact = agent_workspace_get(0);
    assert(artifact != 0);
    assert(strstr(artifact->content, "Inspection report") != 0);
    assert(strstr(artifact->content, "Design result") != 0);
    assert(agent_executor_next(&job) == AGENT_EXECUTOR_BLOCKED);
    assert(agent_plan_count_state(AGENT_STEP_SUCCEEDED) == 2);
    assert(agent_plan_count_state(AGENT_STEP_BLOCKED) == 1);
    assert(agent_executor_next(&job) == AGENT_EXECUTOR_IDLE);
    return 0;
}
