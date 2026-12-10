#include "audit_journal.h"
#include "../agent/audit.h"

#define AUDIT_WIRE_SIZE 308u
static uint64_t persisted_audit_records;

static void put32(uint8_t *p,uint32_t v) {
    p[0]=(uint8_t)v;p[1]=(uint8_t)(v>>8);p[2]=(uint8_t)(v>>16);p[3]=(uint8_t)(v>>24);
}
static void put64(uint8_t *p,uint64_t v) {
    put32(p,(uint32_t)v);put32(p+4,(uint32_t)(v>>32));
}
static uint32_t get32(const uint8_t *p) {
    return (uint32_t)p[0]|((uint32_t)p[1]<<8)|((uint32_t)p[2]<<16)|((uint32_t)p[3]<<24);
}
static uint64_t get64(const uint8_t *p) {
    return (uint64_t)get32(p)|((uint64_t)get32(p+4)<<32);
}
static void copy(uint8_t *d,const uint8_t *s,uint32_t n) {
    for(uint32_t i=0;i<n;++i)d[i]=s[i];
}
static void clear(uint8_t *d,uint32_t n) {
    for(uint32_t i=0;i<n;++i)d[i]=0;
}
static void encode(const struct audit_record *r,uint8_t *out) {
    clear(out,AUDIT_WIRE_SIZE);
    put64(out,r->sequence);put64(out+8,r->timestamp);
    put32(out+16,(uint32_t)r->event_type);
    put32(out+20,(uint32_t)r->status);
    put32(out+24,(uint32_t)r->exit_code);
    put32(out+28,r->content_length);put32(out+32,r->content_hash);
    copy(out+36,(const uint8_t *)r->task_id,AUDIT_TASK_ID_CAPACITY);
    copy(out+84,(const uint8_t *)r->subject,AUDIT_SUBJECT_CAPACITY);
    copy(out+180,r->content,AUDIT_CONTENT_CAPACITY);
}
static int decode(const uint8_t *in,struct audit_record *r) {
    r->sequence=get64(in);r->timestamp=get64(in+8);
    r->event_type=(enum audit_event_type)get32(in+16);
    r->status=(enum audit_status)get32(in+20);
    r->exit_code=(int32_t)get32(in+24);
    r->content_length=get32(in+28);r->content_hash=get32(in+32);
    if(r->content_length>AUDIT_CONTENT_CAPACITY)return 0;
    copy((uint8_t *)r->task_id,in+36,AUDIT_TASK_ID_CAPACITY);
    copy((uint8_t *)r->subject,in+84,AUDIT_SUBJECT_CAPACITY);
    copy(r->content,in+180,AUDIT_CONTENT_CAPACITY);
    return 1;
}

int p141_audit_journal_restore(struct p141_journal *journal) {
    if(!journal||!journal->mounted)return -1;
    audit_reset();
    persisted_audit_records=0;
    for(uint64_t i=0;i<journal->record_count;++i) {
        struct p141_journal_record meta;
        uint8_t payload[P141_JOURNAL_MAX_PAYLOAD];
        struct audit_record decoded;
        if(p141_journal_read(journal,i,&meta,payload,sizeof(payload))!=0)return -2;
        if(meta.type!=P141_JOURNAL_RECORD_AUDIT)continue;
        if(meta.payload_length!=AUDIT_WIRE_SIZE||!decode(payload,&decoded))return -3;
        if(decoded.sequence!=persisted_audit_records+1u)return -4;
        if(audit_append(decoded.timestamp,decoded.event_type,decoded.task_id,
                        decoded.subject,decoded.status,decoded.exit_code,
                        decoded.content,decoded.content_length)!=AUDIT_OK)return -5;
        struct audit_record restored;
        if(audit_read((uint32_t)persisted_audit_records,&restored)!=AUDIT_OK||
           restored.content_hash!=decoded.content_hash||
           restored.sequence!=decoded.sequence)return -6;
        ++persisted_audit_records;
    }
    return 0;
}

int p141_audit_journal_commit_pending(struct p141_journal *journal) {
    if(!journal||!journal->mounted)return -1;
    uint32_t count=audit_count();
    if(persisted_audit_records>count)return -2;
    for(uint32_t i=(uint32_t)persisted_audit_records;i<count;++i) {
        struct audit_record record;
        uint8_t payload[P141_JOURNAL_MAX_PAYLOAD];
        if(audit_read(i,&record)!=AUDIT_OK)return -3;
        encode(&record,payload);
        if(p141_journal_append(journal,P141_JOURNAL_RECORD_AUDIT,
                               payload,AUDIT_WIRE_SIZE,0)!=0)return -4;
        ++persisted_audit_records;
    }
    return 0;
}
