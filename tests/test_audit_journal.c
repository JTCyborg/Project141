#include "audit_journal.h"
#include "../os/agent/audit.h"
#include <assert.h>
#include <stdint.h>
#include <string.h>

static uint8_t disk[128][512];
static int read_sector(void *ctx,uint64_t lba,uint8_t *out) {
    (void)ctx;if(lba>=128)return -1;memcpy(out,disk[lba],512);return 0;
}
static int write_sector(void *ctx,uint64_t lba,const uint8_t *in) {
    (void)ctx;if(lba>=128)return -1;memcpy(disk[lba],in,512);return 0;
}
static int flush_disk(void *ctx) {(void)ctx;return 0;}

int main(void) {
    struct p141_block_device dev={0,read_sector,write_sector,flush_disk,128};
    struct p141_journal journal,recovered;
    memset(disk,0,sizeof(disk));
    audit_reset();
    const uint8_t first[]="network session established";
    const uint8_t second[]="proposal accepted into RAM";
    assert(audit_append(100,AUDIT_EVENT_TASK_IDENTITY,"step_01","gateway",
                        AUDIT_STATUS_SUCCESS,0,first,sizeof(first))==AUDIT_OK);
    assert(p141_journal_format(&journal,&dev,16,96)==0);
    assert(p141_audit_journal_commit_pending(&journal)==0);
    assert(journal.record_count==1u);
    assert(audit_append(200,AUDIT_EVENT_RAM_PROPOSAL_ACCEPTED,"step_02","os/agent/audit.c",
                        AUDIT_STATUS_SUCCESS,0,second,sizeof(second))==AUDIT_OK);
    assert(p141_audit_journal_commit_pending(&journal)==0);
    assert(journal.record_count==2u);

    assert(p141_journal_mount(&recovered,&dev,16,96)==0);
    assert(p141_audit_journal_restore(&recovered)==0);
    assert(audit_count()==2u);
    struct audit_record record;
    assert(audit_read(0,&record)==AUDIT_OK);
    assert(record.sequence==1u && record.timestamp==100u);
    assert(record.event_type==AUDIT_EVENT_TASK_IDENTITY);
    assert(record.content_length==sizeof(first));
    assert(memcmp(record.content,first,sizeof(first))==0);
    assert(audit_read(1,&record)==AUDIT_OK);
    assert(record.sequence==2u && record.timestamp==200u);
    assert(record.event_type==AUDIT_EVENT_RAM_PROPOSAL_ACCEPTED);
    assert(memcmp(record.content,second,sizeof(second))==0);
    assert(p141_audit_journal_commit_pending(&recovered)==0);
    assert(recovered.record_count==2u);
    return 0;
}
