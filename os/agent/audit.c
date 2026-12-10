#include "audit.h"

static struct audit_record audit_records[AUDIT_MAX_RECORDS];
static uint32_t audit_used;
static uint64_t audit_next_sequence = 1u;

static uint32_t audit_string_length(const char *value, uint32_t capacity)
{
    uint32_t length;
    if (value == 0) {
        return capacity;
    }
    for (length = 0u; length < capacity; ++length) {
        if (value[length] == '\0') {
            return length;
        }
    }
    return capacity;
}

static uint32_t audit_content_hash(const uint8_t *data, uint32_t length)
{
    uint32_t hash = 2166136261u;
    uint32_t index;
    for (index = 0u; index < length; ++index) {
        hash ^= (uint32_t)data[index];
        hash *= 16777619u;
    }
    return hash;
}

static int audit_event_valid(enum audit_event_type event_type)
{
    return event_type >= AUDIT_EVENT_TASK_IDENTITY &&
           event_type <= AUDIT_EVENT_TEST_OUTCOME;
}

static int audit_status_valid(enum audit_status status)
{
    return status >= AUDIT_STATUS_PENDING &&
           status <= AUDIT_STATUS_REJECTED;
}

static void audit_record_copy(struct audit_record *destination,
                              const struct audit_record *source)
{
    destination->sequence = source->sequence;
    destination->timestamp = source->timestamp;
    destination->event_type = source->event_type;
    destination->status = source->status;
    destination->exit_code = source->exit_code;
    destination->content_length = source->content_length;
    destination->content_hash = source->content_hash;
    for (uint32_t index = 0u; index < AUDIT_TASK_ID_CAPACITY; ++index)
        destination->task_id[index] = source->task_id[index];
    for (uint32_t index = 0u; index < AUDIT_SUBJECT_CAPACITY; ++index)
        destination->subject[index] = source->subject[index];
    for (uint32_t index = 0u; index < AUDIT_CONTENT_CAPACITY; ++index)
        destination->content[index] = source->content[index];
}

void audit_reset(void)
{
    uint32_t byte;
    uint8_t *raw = (uint8_t *)audit_records;
    for (byte = 0u; byte < (uint32_t)sizeof(audit_records); ++byte) {
        raw[byte] = 0u;
    }
    audit_used = 0u;
    audit_next_sequence = 1u;
}

int audit_append(uint64_t timestamp,
                 enum audit_event_type event_type,
                 const char *task_id,
                 const char *subject,
                 enum audit_status status,
                 int32_t exit_code,
                 const uint8_t *content,
                 uint32_t content_length)
{
    struct audit_record record;
    uint32_t task_length;
    uint32_t subject_length;
    uint32_t index;

    task_length = audit_string_length(task_id, AUDIT_TASK_ID_CAPACITY);
    subject_length = audit_string_length(subject, AUDIT_SUBJECT_CAPACITY);
    if (task_length == 0u || task_length >= AUDIT_TASK_ID_CAPACITY ||
        subject_length == 0u || subject_length >= AUDIT_SUBJECT_CAPACITY ||
        !audit_event_valid(event_type) || !audit_status_valid(status) ||
        content_length > AUDIT_CONTENT_CAPACITY ||
        (content_length != 0u && content == 0)) {
        return AUDIT_ERROR_INVALID;
    }
    if (audit_used >= AUDIT_MAX_RECORDS) {
        return AUDIT_ERROR_FULL;
    }
    if (audit_next_sequence == 0u) {
        return AUDIT_ERROR_RANGE;
    }

    record.sequence = audit_next_sequence;
    record.timestamp = timestamp;
    record.event_type = event_type;
    record.status = status;
    record.exit_code = exit_code;
    record.content_length = content_length;
    record.content_hash = audit_content_hash(content, content_length);
    for (index = 0u; index < AUDIT_TASK_ID_CAPACITY; ++index) {
        record.task_id[index] = '\0';
    }
    for (index = 0u; index < AUDIT_SUBJECT_CAPACITY; ++index) {
        record.subject[index] = '\0';
    }
    for (index = 0u; index < AUDIT_CONTENT_CAPACITY; ++index) {
        record.content[index] = 0u;
    }
    for (index = 0u; index < task_length; ++index) {
        record.task_id[index] = task_id[index];
    }
    for (index = 0u; index < subject_length; ++index) {
        record.subject[index] = subject[index];
    }
    for (index = 0u; index < content_length; ++index) {
        record.content[index] = content[index];
    }

    audit_record_copy(&audit_records[audit_used], &record);
    ++audit_used;
    ++audit_next_sequence;
    return AUDIT_OK;
}

uint32_t audit_count(void)
{
    return audit_used;
}

int audit_read(uint32_t index, struct audit_record *record)
{
    if (record == 0) {
        return AUDIT_ERROR_INVALID;
    }
    if (index >= audit_used) {
        return AUDIT_ERROR_RANGE;
    }
    audit_record_copy(record, &audit_records[index]);
    return AUDIT_OK;
}
