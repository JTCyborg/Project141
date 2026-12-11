#include "workspace.h"

static struct agent_workspace_file files[AGENT_WORKSPACE_MAX_FILES];
static uint32_t file_count;
static uint32_t total_size;

static int path_valid(const char *path, uint32_t length) {
    if (length < 5u || length >= AGENT_WORKSPACE_MAX_PATH) return 0;
    if (path[0] != 'o' || path[1] != 's' || path[2] != '/') return 0;
    uint8_t segment_has_character = 0;
    for (uint32_t i = 3; i < length; ++i) {
        char c = path[i];
        if (c == '/') {
            if (!segment_has_character) return 0;
            segment_has_character = 0;
            continue;
        }
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
              (c >= '0' && c <= '9') || c == '_' || c == '-' || c == '.'))
            return 0;
        if (c == '.' && i + 1u < length && path[i + 1u] == '.') return 0;
        segment_has_character = 1;
    }
    return segment_has_character;
}

static int read_decimal(const uint8_t *data, uint32_t end,
                        uint32_t *position, uint32_t *value) {
    uint32_t result = 0, digits = 0;
    while (*position < end && data[*position] >= '0' &&
           data[*position] <= '9') {
        uint32_t digit = (uint32_t)(data[(*position)++] - '0');
        if (result > (AGENT_WORKSPACE_MAX_FILE_SIZE - digit) / 10u)
            return 0;
        result = result * 10u + digit;
        ++digits;
    }
    if (digits == 0) return 0;
    *value = result;
    return 1;
}

void agent_workspace_reset(void) {
    for (uint32_t i = 0; i < AGENT_WORKSPACE_MAX_FILES; ++i) {
        for (uint32_t j = 0; j < sizeof(files[i]); ++j)
            ((uint8_t *)&files[i])[j] = 0;
    }
    file_count = 0;
    total_size = 0;
}

int agent_workspace_load(const uint8_t *data, uint32_t size) {
    static const char magic[] = "P141WS1\n";
    agent_workspace_reset();
    if (data == 0 || size < sizeof(magic) - 1u ||
        size > AGENT_WORKSPACE_MAX_TOTAL_SIZE + 4096u)
        return 0;
    for (uint32_t i = 0; i < sizeof(magic) - 1u; ++i)
        if (data[i] != (uint8_t)magic[i]) return 0;

    uint32_t position = (uint32_t)(sizeof(magic) - 1u);
    while (position < size) {
        static const char end_marker[] = "END\n";
        if (size - position >= sizeof(end_marker) - 1u) {
            uint32_t match = 1;
            for (uint32_t i = 0; i < sizeof(end_marker) - 1u; ++i)
                if (data[position + i] != (uint8_t)end_marker[i]) match = 0;
            if (match) {
                position += (uint32_t)(sizeof(end_marker) - 1u);
                return position == size && file_count != 0;
            }
        }

        static const char prefix[] = "FILE ";
        if (size - position < sizeof(prefix) - 1u) return 0;
        for (uint32_t i = 0; i < sizeof(prefix) - 1u; ++i)
            if (data[position + i] != (uint8_t)prefix[i]) return 0;
        position += (uint32_t)(sizeof(prefix) - 1u);

        uint32_t path_start = position;
        while (position < size && data[position] != ' ') ++position;
        if (position >= size) return 0;
        uint32_t path_length = position - path_start;
        if (!path_valid((const char *)&data[path_start], path_length) ||
            file_count >= AGENT_WORKSPACE_MAX_FILES)
            return 0;
        for (uint32_t i = 0; i < file_count; ++i) {
            uint32_t j = 0;
            while (files[i].path[j] != 0 &&
                   j < AGENT_WORKSPACE_MAX_PATH &&
                   files[i].path[j] == (char)data[path_start + j]) ++j;
            if (files[i].path[j] == 0 && j == path_length) return 0;
        }
        ++position;
        uint32_t content_length = 0;
        if (!read_decimal(data, size, &position, &content_length) ||
            position >= size || data[position++] != '\n' ||
            content_length > AGENT_WORKSPACE_MAX_FILE_SIZE ||
            content_length > AGENT_WORKSPACE_MAX_TOTAL_SIZE - total_size ||
            content_length > size - position ||
            position + content_length >= size)
            return 0;

        struct agent_workspace_file *file = &files[file_count];
        for (uint32_t i = 0; i < path_length; ++i)
            file->path[i] = (char)data[path_start + i];
        file->path[path_length] = 0;
        for (uint32_t i = 0; i < content_length; ++i) {
            if (data[position + i] == 0) return 0;
            file->content[i] = (char)data[position + i];
        }
        file->content[content_length] = 0;
        file->size = content_length;
        position += content_length;
        if (data[position++] != '\n') return 0;
        total_size += content_length;
        ++file_count;
    }
    return 0;
}

uint32_t agent_workspace_count(void) { return file_count; }
uint32_t agent_workspace_total_size(void) { return total_size; }

const struct agent_workspace_file *agent_workspace_get(uint32_t index) {
    return index < file_count ? &files[index] : 0;
}

int agent_workspace_replace(const char *path, const char *content, uint32_t size) {
    if (path == 0 || content == 0 || size > AGENT_WORKSPACE_MAX_FILE_SIZE)
        return 0;
    uint32_t path_length = 0;
    while (path[path_length] != 0 &&
           path_length < AGENT_WORKSPACE_MAX_PATH) ++path_length;
    if (!path_valid(path, path_length)) return 0;
    for (uint32_t i = 0; i < size; ++i)
        if (content[i] == 0) return 0;
    for (uint32_t i = 0; i < file_count; ++i) {
        struct agent_workspace_file *file = &files[i];
        uint32_t j = 0;
        while (j < AGENT_WORKSPACE_MAX_PATH &&
               file->path[j] == path[j] && path[j] != 0) ++j;
        if (file->path[j] == 0 && path[j] == 0) {
            uint32_t next_total = total_size - file->size + size;
            if (next_total > AGENT_WORKSPACE_MAX_TOTAL_SIZE) return 0;
            for (uint32_t k = 0; k < size; ++k)
                file->content[k] = content[k];
            file->content[size] = 0;
            file->size = size;
            total_size = next_total;
            return 1;
        }
    }
    return 0;
}

int agent_workspace_path_valid(const char *path) {
    if (path == 0) return 0;
    uint32_t path_length = 0;
    while (path[path_length] != 0 &&
           path_length < AGENT_WORKSPACE_MAX_PATH) ++path_length;
    return path_valid(path, path_length);
}

int agent_workspace_put(const char *path, const char *content, uint32_t size) {
    if (path == 0 || content == 0 || size > AGENT_WORKSPACE_MAX_FILE_SIZE)
        return 0;
    uint32_t path_length = 0;
    while (path[path_length] != 0 &&
           path_length < AGENT_WORKSPACE_MAX_PATH) ++path_length;
    if (!path_valid(path, path_length)) return 0;
    for (uint32_t i = 0; i < size; ++i)
        if (content[i] == 0) return 0;

    for (uint32_t i = 0; i < file_count; ++i) {
        struct agent_workspace_file *file = &files[i];
        uint32_t j = 0;
        while (j < AGENT_WORKSPACE_MAX_PATH &&
               file->path[j] == path[j] && path[j] != 0) ++j;
        if (file->path[j] == 0 && path[j] == 0) {
            uint32_t next_total = total_size - file->size + size;
            if (next_total > AGENT_WORKSPACE_MAX_TOTAL_SIZE) return 0;
            for (uint32_t k = 0; k < size; ++k)
                file->content[k] = content[k];
            file->content[size] = 0;
            file->size = size;
            total_size = next_total;
            return 1;
        }
    }

    if (file_count >= AGENT_WORKSPACE_MAX_FILES ||
        size > AGENT_WORKSPACE_MAX_TOTAL_SIZE - total_size)
        return 0;
    struct agent_workspace_file *file = &files[file_count];
    for (uint32_t i = 0; i < path_length; ++i) file->path[i] = path[i];
    file->path[path_length] = 0;
    for (uint32_t i = 0; i < size; ++i) file->content[i] = content[i];
    file->content[size] = 0;
    file->size = size;
    ++file_count;
    total_size += size;
    return 1;
}
