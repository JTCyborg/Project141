#ifndef PROJECT141_AUDIT_H
#define PROJECT141_AUDIT_H

#include <stdint.h>

#define AUDIT_MAX_RECORDS 24u
#define AUDIT_TASK_ID_CAPACITY 48u
#define AUDIT_SUBJECT_CAPACITY 96u
#define AUDIT_CONTENT_CAPACITY 128u

enum audit_event_type {
    AUDIT_EVENT_TASK_IDENTITY = 1,
    AUDIT_EVENT_SOURCE_FINDING = 2,
    AUDIT_EVENT_RAM_PROPOSAL_ACCEPTED = 3,
    AUDIT_EVENT_RAM_PROPOSAL_REJECTED = 4,
    AUDIT_EVENT_BUILD_OUTCOME = 5,
    AUDIT_EVENT_TEST_OUTCOME = 6,
    AUDIT_EVENT_TASK_OUTCOME = 7
};

enum audit_status {
    AUDIT_STATUS_PENDING = 1,
    AUDIT_STATUS_SUCCESS = 2,
    AUDIT_STATUS_FAILURE = 3,
    AUDIT_STATUS_REJECTED = 4
};

enum audit_result {
    AUDIT_OK = 0,
    AUDIT_ERROR_INVALID = -1,
    AUDIT_ERROR_FULL = -2,
    AUDIT_ERROR_RANGE = -3
};

struct audit_record {
    uint64_t sequence;
    uint64_t timestamp;
    enum audit_event_type event_type;
    char task_id[AUDIT_TASK_ID_CAPACITY];
    char subject[AUDIT_SUBJECT_CAPACITY];
    enum audit_status status;
    int32_t exit_code;
    uint32_t content_length;
    uint32_t content_hash;
    uint8_t content[AUDIT_CONTENT_CAPACITY];
};

void audit_reset(void);
int audit_append(uint64_t timestamp,
                 enum audit_event_type event_type,
                 const char *task_id,
                 const char *subject,
                 enum audit_status status,
                 int32_t exit_code,
                 const uint8_t *content,
                 uint32_t content_length);
uint32_t audit_count(void);
int audit_read(uint32_t index, struct audit_record *record);

#endif
