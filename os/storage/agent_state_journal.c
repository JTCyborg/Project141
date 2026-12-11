#include "agent_state_journal.h"
#include "../agent/agent.h"

#define AGENT_PLAN_WIRE_VERSION 1u
#define AGENT_PLAN_WIRE_SIZE (8u + 4u + 4u + 8u + AGENT_PLAN_MAX_STEPS)

static const uint8_t agent_plan_magic[8] = {
    'P','1','4','1','A','P','S','1'
};

static void put32(uint8_t *p, uint32_t v) {
    p[0]=(uint8_t)v; p[1]=(uint8_t)(v>>8);
    p[2]=(uint8_t)(v>>16); p[3]=(uint8_t)(v>>24);
}
static void put64(uint8_t *p, uint64_t v) {
    put32(p,(uint32_t)v); put32(p+4,(uint32_t)(v>>32));
}
static uint32_t get32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1]<<8) |
           ((uint32_t)p[2]<<16) | ((uint32_t)p[3]<<24);
}
static uint64_t get64(const uint8_t *p) {
    return (uint64_t)get32(p) | ((uint64_t)get32(p+4)<<32);
}
static int magic_matches(const uint8_t *p) {
    for (uint32_t i=0;i<sizeof(agent_plan_magic);++i)
        if (p[i]!=agent_plan_magic[i]) return 0;
    return 1;
}

int p141_agent_state_journal_save(struct p141_journal *journal) {
    uint8_t payload[P141_JOURNAL_MAX_PAYLOAD];
    uint8_t states[AGENT_PLAN_MAX_STEPS];
    uint64_t fingerprint=0;
    uint32_t count=0;
    if (!journal || !journal->mounted) return -1;
    if (!agent_plan_export_state(&fingerprint,states,
                                 AGENT_PLAN_MAX_STEPS,&count))
        return -2;
    if (count==0u || count>AGENT_PLAN_MAX_STEPS) return -3;

    for (uint32_t i=0;i<sizeof(agent_plan_magic);++i)
        payload[i]=agent_plan_magic[i];
    put32(payload+8,AGENT_PLAN_WIRE_VERSION);
    put32(payload+12,count);
    put64(payload+16,fingerprint);
    for (uint32_t i=0;i<count;++i) payload[24u+i]=states[i];

    return p141_journal_append(journal,P141_JOURNAL_RECORD_AGENT_PLAN,
                               payload,24u+count,0);
}

int p141_agent_state_journal_restore(struct p141_journal *journal) {
    uint8_t latest[AGENT_PLAN_MAX_STEPS];
    uint8_t candidate[AGENT_PLAN_MAX_STEPS];
    uint64_t current_fingerprint=0;
    uint32_t current_count=0;
    uint32_t latest_count=0;
    int found=0;

    if (!journal || !journal->mounted) return -1;
    if (!agent_plan_export_state(&current_fingerprint,latest,
                                 AGENT_PLAN_MAX_STEPS,&current_count))
        return -2;

    for (uint64_t i=0;i<journal->record_count;++i) {
        struct p141_journal_record record;
        uint8_t payload[P141_JOURNAL_MAX_PAYLOAD];
        if (p141_journal_read(journal,i,&record,payload,sizeof(payload))!=0)
            return -3;
        if (record.type!=P141_JOURNAL_RECORD_AGENT_PLAN) continue;
        if (record.payload_length<24u || !magic_matches(payload)) continue;
        if (get32(payload+8)!=AGENT_PLAN_WIRE_VERSION) continue;
        uint32_t count=get32(payload+12);
        if (count==0u || count>AGENT_PLAN_MAX_STEPS ||
            record.payload_length!=24u+count)
            continue;
        if (count!=current_count ||
            get64(payload+16)!=current_fingerprint)
            continue;
        for (uint32_t j=0;j<count;++j) candidate[j]=payload[24u+j];
        for (uint32_t j=0;j<count;++j) {
            if (candidate[j]<AGENT_STEP_READY ||
                candidate[j]>AGENT_STEP_BLOCKED) return -4;
        }
        for (uint32_t j=0;j<count;++j) latest[j]=candidate[j];
        latest_count=count;
        found=1;
    }

    if (!found) return 1; /* No checkpoint for this exact plan yet. */
    return agent_plan_import_state(current_fingerprint,latest,latest_count) ? 0 : -5;
}
