#ifndef PROJECT141_WORKSPACE_H
#define PROJECT141_WORKSPACE_H

#include <stdint.h>

#define AGENT_WORKSPACE_MAX_FILES 16u
#define AGENT_WORKSPACE_MAX_PATH 64u
#define AGENT_WORKSPACE_MAX_FILE_SIZE (16u * 1024u)
#define AGENT_WORKSPACE_MAX_TOTAL_SIZE (64u * 1024u)

struct agent_workspace_file {
    char path[AGENT_WORKSPACE_MAX_PATH];
    char content[AGENT_WORKSPACE_MAX_FILE_SIZE + 1u];
    uint32_t size;
};

void agent_workspace_reset(void);
int agent_workspace_load(const uint8_t *data, uint32_t size);
uint32_t agent_workspace_count(void);
uint32_t agent_workspace_total_size(void);
const struct agent_workspace_file *agent_workspace_get(uint32_t index);
int agent_workspace_replace(const char *path, const char *content, uint32_t size);
int agent_workspace_path_valid(const char *path);
int agent_workspace_put(const char *path, const char *content, uint32_t size);

#endif
