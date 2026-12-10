#include "raw_journal.h"

#define SUPERBLOCK_A 0u
#define SUPERBLOCK_B 1u
#define JOURNAL_DATA_START 2u
#define RECORD_HEADER_SIZE 32u

static void zero_bytes(uint8_t *p, uint32_t n) {
    for (uint32_t i = 0; i < n; ++i) p[i] = 0;
}
static void copy_bytes(uint8_t *d, const uint8_t *s, uint32_t n) {
    for (uint32_t i = 0; i < n; ++i) d[i] = s[i];
}
static int equal_bytes(const uint8_t *a, const char *b, uint32_t n) {
    for (uint32_t i = 0; i < n; ++i) if (a[i] != (uint8_t)b[i]) return 0;
    return 1;
}
static void put32(uint8_t *p, uint32_t v) {
    p[0]=(uint8_t)v; p[1]=(uint8_t)(v>>8); p[2]=(uint8_t)(v>>16); p[3]=(uint8_t)(v>>24);
}
static void put64(uint8_t *p, uint64_t v) {
    put32(p,(uint32_t)v); put32(p+4,(uint32_t)(v>>32));
}
static uint32_t get32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1]<<8) | ((uint32_t)p[2]<<16) | ((uint32_t)p[3]<<24);
}
static uint64_t get64(const uint8_t *p) {
    return (uint64_t)get32(p) | ((uint64_t)get32(p+4)<<32);
}

uint32_t p141_journal_crc32(const void *data, uint32_t length) {
    const uint8_t *p=(const uint8_t *)data;
    uint32_t crc=0xffffffffu;
    if (!p && length) return 0;
    for (uint32_t i=0;i<length;++i) {
        crc ^= p[i];
        for (uint32_t bit=0;bit<8u;++bit)
            crc=(crc>>1) ^ (0xedb88320u & (uint32_t)-(int32_t)(crc&1u));
    }
    return ~crc;
}

static int valid_device(const struct p141_block_device *d,
                        uint64_t start, uint64_t count, int writing) {
    if (!d || !d->read || !d->capacity_sectors || count < 4u ||
        start > d->capacity_sectors || count > d->capacity_sectors-start)
        return 0;
    if (writing && (!d->write || !d->flush)) return 0;
    return 1;
}

static int read_super(const struct p141_block_device *d, uint64_t lba,
                      uint64_t start, uint64_t count, uint8_t *out) {
    uint8_t b[512];
    if (d->read(d->context,lba,b)!=0 || !equal_bytes(b,P141_JOURNAL_MAGIC,8u))
        return 0;
    if (get32(b+8)!=P141_JOURNAL_VERSION || get32(b+12)!=512u ||
        get64(b+16)!=start || get64(b+24)!=count ||
        get32(b+508)!=p141_journal_crc32(b,508u))
        return 0;
    copy_bytes(out,b,512u);
    return 1;
}

static int write_super(struct p141_journal *j, uint32_t slot,
                       uint64_t generation, uint64_t next_sequence,
                       uint64_t next_sector) {
    uint8_t b[512];
    zero_bytes(b,512u);
    copy_bytes(b,(const uint8_t *)P141_JOURNAL_MAGIC,8u);
    put32(b+8,P141_JOURNAL_VERSION);
    put32(b+12,512u);
    put64(b+16,j->start_lba);
    put64(b+24,j->sector_count);
    put64(b+32,generation);
    put64(b+40,next_sequence);
    put64(b+48,next_sector);
    put32(b+508,p141_journal_crc32(b,508u));
    if (j->device.write(j->device.context,j->start_lba+slot,b)!=0 ||
        j->device.flush(j->device.context)!=0) return -1;
    return 0;
}

static int validate_record(const uint8_t *b, uint64_t sequence,
                           struct p141_journal_record *record) {
    if (!equal_bytes(b,P141_JOURNAL_RECORD_MAGIC,8u) ||
        get32(b+28)!=p141_journal_crc32(b,28u)) return 0;
    uint32_t length=get32(b+12);
    if (length>P141_JOURNAL_MAX_PAYLOAD || get64(b+16)!=sequence ||
        get32(b+24)!=p141_journal_crc32(b+RECORD_HEADER_SIZE,length))
        return 0;
    if (record) {
        record->type=get32(b+8);
        record->payload_length=length;
        record->sequence=sequence;
    }
    return 1;
}

int p141_journal_mount(struct p141_journal *j,
                       const struct p141_block_device *d,
                       uint64_t start, uint64_t count) {
    if (!j || !valid_device(d,start,count,0)) return -1;
    zero_bytes((uint8_t *)j,(uint32_t)sizeof(*j));
    uint8_t a[512],b[512];
    int va=read_super(d,start+SUPERBLOCK_A,start,count,a);
    int vb=read_super(d,start+SUPERBLOCK_B,start,count,b);
    if (!va && !vb) return -2;
    const uint8_t *chosen;
    uint32_t slot;
    if (va && vb && get64(b+32)>get64(a+32)) { chosen=b; slot=SUPERBLOCK_B; }
    else if (va) { chosen=a; slot=SUPERBLOCK_A; }
    else { chosen=b; slot=SUPERBLOCK_B; }
    uint64_t next=get64(chosen+48);
    uint64_t next_sequence=get64(chosen+40);
    if (next<JOURNAL_DATA_START || next>count ||
        next_sequence<1u || next_sequence-1u!=next-JOURNAL_DATA_START)
        return -3;
    j->device=*d; j->start_lba=start; j->sector_count=count;
    j->generation=get64(chosen+32); j->next_sequence=next_sequence;
    j->next_sector=next; j->active_superblock=slot;
    uint8_t record_sector[512];
    uint64_t expected_sequence=1u;
    for (uint64_t sector=JOURNAL_DATA_START; sector<next; ++sector) {
        if (d->read(d->context,start+sector,record_sector)!=0 ||
            !validate_record(record_sector,expected_sequence,0)) return -4;
        ++expected_sequence;
    }
    j->record_count=expected_sequence-1u;
    j->mounted=1u;
    return 0;
}

int p141_journal_format(struct p141_journal *j,
                        const struct p141_block_device *d,
                        uint64_t start, uint64_t count) {
    if (!j || !valid_device(d,start,count,1)) return -1;
    zero_bytes((uint8_t *)j,(uint32_t)sizeof(*j));
    j->device=*d; j->start_lba=start; j->sector_count=count;
    j->generation=1u; j->next_sequence=1u;
    j->next_sector=JOURNAL_DATA_START; j->record_count=0u;
    j->active_superblock=SUPERBLOCK_A;
    if (write_super(j,SUPERBLOCK_A,1u,1u,JOURNAL_DATA_START)!=0) return -2;
    if (write_super(j,SUPERBLOCK_B,0u,1u,JOURNAL_DATA_START)!=0) return -3;
    j->mounted=1u;
    return 0;
}

int p141_journal_append(struct p141_journal *j,
                        uint32_t type, const void *payload,
                        uint32_t length, uint64_t *sequence_out) {
    if (!j || !j->mounted || !j->device.write || !j->device.flush ||
        (!payload && length) || length>P141_JOURNAL_MAX_PAYLOAD) return -1;
    if (j->next_sector>=j->sector_count) return -2;
    uint8_t b[512];
    zero_bytes(b,512u);
    copy_bytes(b,(const uint8_t *)P141_JOURNAL_RECORD_MAGIC,8u);
    put32(b+8,type); put32(b+12,length);
    put64(b+16,j->next_sequence);
    if (length) copy_bytes(b+RECORD_HEADER_SIZE,(const uint8_t *)payload,length);
    put32(b+24,p141_journal_crc32(b+RECORD_HEADER_SIZE,length));
    put32(b+28,p141_journal_crc32(b,28u));
    uint64_t record_lba=j->start_lba+j->next_sector;
    if (j->device.write(j->device.context,record_lba,b)!=0 ||
        j->device.flush(j->device.context)!=0) return -3;
    uint32_t next_slot=1u-j->active_superblock;
    uint64_t next_generation=j->generation+1u;
    uint64_t next_sector=j->next_sector+1u;
    if (write_super(j,next_slot,next_generation,j->next_sequence+1u,next_sector)!=0)
        return -4;
    j->active_superblock=next_slot; j->generation=next_generation;
    if (sequence_out) *sequence_out=j->next_sequence;
    ++j->next_sequence; j->next_sector=next_sector;
    ++j->record_count;
    return 0;
}

int p141_journal_read(struct p141_journal *j, uint64_t index,
                      struct p141_journal_record *record,
                      void *payload, uint32_t capacity) {
    if (!j || !j->mounted || !record || index>=j->record_count) return -1;
    uint8_t b[512];
    uint64_t sequence=index+1u;
    uint64_t lba=j->start_lba+JOURNAL_DATA_START+index;
    if (j->device.read(j->device.context,lba,b)!=0 ||
        !validate_record(b,sequence,record)) return -2;
    if (record->payload_length>capacity ||
        (record->payload_length && !payload)) return -3;
    if (record->payload_length)
        copy_bytes((uint8_t *)payload,b+RECORD_HEADER_SIZE,record->payload_length);
    return 0;
}
