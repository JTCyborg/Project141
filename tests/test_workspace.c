#include "workspace.h"

#include <assert.h>
#include <stdint.h>
#include <string.h>

int main(void) {
    agent_workspace_reset();
    assert(agent_workspace_count() == 0u);
    assert(agent_workspace_total_size() == 0u);
    assert(agent_workspace_path_valid("os/agent/audit.c"));
    assert(!agent_workspace_path_valid("os/../audit.c"));
    assert(!agent_workspace_path_valid("os//audit.c"));
    assert(!agent_workspace_path_valid("README.md"));

    assert(agent_workspace_put("os/agent/audit.c", "abc", 3u));
    assert(agent_workspace_count() == 1u);
    assert(agent_workspace_total_size() == 3u);
    assert(agent_workspace_put("os/agent/audit.c", "xy", 2u));
    assert(agent_workspace_count() == 1u);
    assert(agent_workspace_total_size() == 2u);
    const struct agent_workspace_file *first = agent_workspace_get(0u);
    assert(first != 0);
    assert(strcmp(first->path, "os/agent/audit.c") == 0);
    assert(first->size == 2u);
    assert(strcmp(first->content, "xy") == 0);

    for (uint32_t i = 1u; i < AGENT_WORKSPACE_MAX_FILES; ++i) {
        char path[AGENT_WORKSPACE_MAX_PATH];
        path[0] = 'o'; path[1] = 's'; path[2] = '/';
        path[3] = 'f'; path[4] = 'i'; path[5] = 'l'; path[6] = 'e';
        path[7] = '_';
        path[8] = (char)('0' + (i / 10u));
        path[9] = (char)('0' + (i % 10u));
        path[10] = '.'; path[11] = 'c'; path[12] = 0;
        assert(agent_workspace_put(path, "z", 1u));
    }
    assert(agent_workspace_count() == AGENT_WORKSPACE_MAX_FILES);
    assert(!agent_workspace_put("os/overflow.c", "z", 1u));

    /* The native workspace must accommodate generated reports in
     * addition to the preloaded source tree, which can exceed 48 KiB. */
    agent_workspace_reset();
    static char large_payload[12000];
    memset(large_payload, 'R', sizeof(large_payload));
    for (uint32_t i = 0u; i < 5u; ++i) {
        char path[AGENT_WORKSPACE_MAX_PATH] = "os/data_00.bin";
        path[8] = (char)('0' + (i / 10u));
        path[9] = (char)('0' + (i % 10u));
        assert(agent_workspace_put(path, large_payload,
                                   (uint32_t)sizeof(large_payload)));
    }
    assert(agent_workspace_total_size() == 60000u);
    assert(agent_workspace_total_size() > 48u * 1024u);
    assert(!agent_workspace_put("os/data_05.bin", large_payload,
                                (uint32_t)sizeof(large_payload)));

    static const uint8_t image[] =
        "P141WS1\nFILE os/agent/reload.c 3\nxyz\nEND\n";
    assert(agent_workspace_load(image, (uint32_t)(sizeof(image) - 1u)));
    assert(agent_workspace_count() == 1u);
    assert(agent_workspace_total_size() == 3u);
    const struct agent_workspace_file *loaded = agent_workspace_get(0u);
    assert(loaded != 0);
    assert(strcmp(loaded->path, "os/agent/reload.c") == 0);
    assert(strcmp(loaded->content, "xyz") == 0);

    static const uint8_t invalid_image[] =
        "P141WS1\nFILE os/../escape.c 1\nx\nEND\n";
    assert(!agent_workspace_load(invalid_image,
                                 (uint32_t)(sizeof(invalid_image) - 1u)));
    assert(agent_workspace_count() == 0u);
    return 0;
}
