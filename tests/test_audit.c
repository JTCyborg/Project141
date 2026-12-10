#include "audit.h"

#include <assert.h>
#include <stdint.h>

int main(void)
{
    struct audit_record record;
    const uint8_t payload[] = {0x41u, 0x42u, 0x43u};

    audit_reset();
    assert(AUDIT_MAX_RECORDS == 64u);
    assert(audit_count() == 0u);
    assert(audit_read(0u, &record) == AUDIT_ERROR_RANGE);
    assert(audit_read(0u, 0) == AUDIT_ERROR_INVALID);

    assert(audit_append(123u, AUDIT_EVENT_SOURCE_FINDING, "step-1",
                        "tcp.h:L12", AUDIT_STATUS_SUCCESS, 0,
                        payload, sizeof(payload)) == AUDIT_OK);
    assert(audit_count() == 1u);
    assert(audit_read(0u, &record) == AUDIT_OK);
    assert(record.sequence == 1u);
    assert(record.timestamp == 123u);
    assert(record.event_type == AUDIT_EVENT_SOURCE_FINDING);
    assert(record.status == AUDIT_STATUS_SUCCESS);
    assert(record.content_length == sizeof(payload));
    assert(record.content[0] == 0x41u);
    assert(record.content[1] == 0x42u);
    assert(record.content[2] == 0x43u);
    assert(record.content_hash == 0x5c842f6bu); /* FNV-1a("ABC") */

    assert(audit_append(124u, AUDIT_EVENT_TASK_OUTCOME, "step-1",
                        "completed", AUDIT_STATUS_SUCCESS, 0,
                        0, 0u) == AUDIT_OK);
    assert(audit_read(1u, &record) == AUDIT_OK);
    assert(record.event_type == AUDIT_EVENT_TASK_OUTCOME);
    assert(record.status == AUDIT_STATUS_SUCCESS);

    assert(audit_append(124u, AUDIT_EVENT_TASK_IDENTITY, 0, "bad",
                        AUDIT_STATUS_PENDING, 0, 0, 0u) == AUDIT_ERROR_INVALID);
    assert(audit_append(124u, AUDIT_EVENT_TASK_IDENTITY, "step-2", "",
                        AUDIT_STATUS_PENDING, 0, 0, 0u) == AUDIT_ERROR_INVALID);
    assert(audit_append(124u, AUDIT_EVENT_TASK_IDENTITY, "step-2", "bad",
                        (enum audit_status)99, 0, 0, 0u) == AUDIT_ERROR_INVALID);
    assert(audit_append(124u, AUDIT_EVENT_TASK_IDENTITY, "step-2", "bad",
                        AUDIT_STATUS_PENDING, 0, payload,
                        AUDIT_CONTENT_CAPACITY + 1u) == AUDIT_ERROR_INVALID);
    assert(audit_count() == 2u);

    for (uint32_t index = 2u; index < AUDIT_MAX_RECORDS; ++index) {
        assert(audit_append(200u + index, AUDIT_EVENT_TEST_OUTCOME,
                            "test-step", "bounded-test", AUDIT_STATUS_SUCCESS,
                            0, 0, 0u) == AUDIT_OK);
    }
    assert(audit_count() == AUDIT_MAX_RECORDS);
    assert(audit_append(999u, AUDIT_EVENT_TEST_OUTCOME, "overflow",
                        "must-not-overwrite", AUDIT_STATUS_SUCCESS,
                        0, 0, 0u) == AUDIT_ERROR_FULL);
    assert(audit_count() == AUDIT_MAX_RECORDS);
    assert(audit_read(0u, &record) == AUDIT_OK);
    assert(record.sequence == 1u);
    assert(record.content[0] == 0x41u);
    return 0;
}
