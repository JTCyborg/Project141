#include "executor.h"
#include "audit.h"

static int text_equal(const char *a, const char *b) {
    uint32_t i = 0;
    if (!a || !b) return 0;
    while (a[i] && b[i] && a[i] == b[i]) ++i;
    return a[i] == 0 && b[i] == 0;
}

static int copy_text(char *dst, uint32_t cap, const char *src) {
    uint32_t i = 0;
    if (!dst || !src || cap == 0) return 0;
    while (src[i] && i + 1u < cap) { dst[i] = src[i]; ++i; }
    if (src[i]) return 0;
    dst[i] = 0;
    return 1;
}

enum agent_executor_action agent_executor_next(struct agent_executor_job *job) {
    uint32_t index = 0;
    const struct agent_plan_step *step = 0;
    if (!job) return AGENT_EXECUTOR_ERROR;
    job->index = 0;
    job->step = 0;
    job->action = AGENT_EXECUTOR_IDLE;
    int claim = agent_plan_claim_next(&index, &step);
    if (claim < 0) return AGENT_EXECUTOR_ERROR;
    if (claim == 0) return AGENT_EXECUTOR_IDLE;
    job->index = index;
    job->step = step;

    if (text_equal(step->kind, "build") || text_equal(step->kind, "test")) {
        if (!agent_plan_block(index)) return AGENT_EXECUTOR_ERROR;
        (void)audit_append(0, AUDIT_EVENT_TASK_OUTCOME, step->id,
            "blocked-native-runner-not-implemented", AUDIT_STATUS_REJECTED,
            -2, 0, 0);
        job->action = AGENT_EXECUTOR_BLOCKED;
        return AGENT_EXECUTOR_BLOCKED;
    }
    if (text_equal(step->kind, "inspect") || text_equal(step->kind, "design") ||
        text_equal(step->kind, "write_source_proposal") ||
        text_equal(step->kind, "review")) {
        job->action = AGENT_EXECUTOR_NEEDS_INFERENCE;
        (void)audit_append(0, AUDIT_EVENT_TASK_IDENTITY, step->id, step->kind,
                           AUDIT_STATUS_PENDING, 0, 0, 0);
        return AGENT_EXECUTOR_NEEDS_INFERENCE;
    }
    (void)agent_plan_block(index);
    job->action = AGENT_EXECUTOR_BLOCKED;
    return AGENT_EXECUTOR_BLOCKED;
}

int agent_executor_store_result(const struct agent_executor_job *job,
                                const char *content, uint32_t length,
                                char *path_out, uint32_t path_capacity) {
    char path[AGENT_WORKSPACE_MAX_PATH];
    uint32_t number;
    if (!job || !job->step || !content || length == 0 ||
        length > AGENT_WORKSPACE_MAX_FILE_SIZE ||
        job->index >= agent_plan_count()) return 0;
    number = job->index + 1u;
    path[0]='o'; path[1]='s'; path[2]='/';
    path[3]='a'; path[4]='g'; path[5]='e'; path[6]='n'; path[7]='t'; path[8]='/';
    path[9]='r'; path[10]='e'; path[11]='s'; path[12]='u'; path[13]='l';
    path[14]='t'; path[15]='s'; path[16]='/'; path[17]='s'; path[18]='t';
    path[19]='e'; path[20]='p'; path[21]='-';
    path[22]=(char)('0' + (number / 10u) % 10u);
    path[23]=(char)('0' + number % 10u);
    path[24]='.'; path[25]='m'; path[26]='d'; path[27]=0;
    if (!agent_workspace_put(path, content, length)) return 0;
    if (!agent_plan_complete(job->index, 1)) return 0;
    (void)audit_append(0, AUDIT_EVENT_TASK_OUTCOME, job->step->id, path,
        AUDIT_STATUS_SUCCESS, 0, (const uint8_t *)content,
        length < AUDIT_CONTENT_CAPACITY ? length : AUDIT_CONTENT_CAPACITY);
    if (path_out && !copy_text(path_out, path_capacity, path)) return 0;
    return 1;
}
