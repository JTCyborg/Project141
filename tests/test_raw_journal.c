#include "raw_journal.h"
#include <assert.h>
#include <stdint.h>
#include <string.h>

#define DISK_SECTORS 128u
static uint8_t disk[DISK_SECTORS][512];
static int reads, writes, flushes;\nstatic int fail_write_lba=-1;
static int rd(void *ctx,uint64_t lba,uint8_t *out) {
    (void)ctx; ++reads; if(lba>=DISK_SECTORS)return -1;
    memcpy(out,disk[lba],512); return 0;
}
static int wr(void *ctx,uint64_t lba,const uint8_t *in) {
    (void)ctx; ++writes; if(lba>=DISK_SECTORS)return -1;
    if(fail_write_lba>=0 && lba==(uint64_t)fail_write_lba) {
        fail_write_lba=-1;
        return -1;
    }
    memcpy(disk[lba],in,512); return 0;
}
static int fl(void *ctx) {(void)ctx;++flushes;return 0;}

int main(void) {
    struct p141_block_device dev={0,rd,wr,fl,DISK_SECTORS};
    struct p141_journal j;
    memset(disk,0,sizeof(disk));
    assert(p141_journal_mount(&j,&dev,8,64)==-2);
    assert(writes==0);
    assert(p141_journal_format(&j,&dev,8,64)==0);
    assert(writes==2 && flushes==2);
    uint64_t seq=0;
    const char msg[]="Project141 durable journal";
    assert(p141_journal_append(&j,7,msg,sizeof(msg),&seq)==0);
    assert(seq==1 && writes==4 && flushes==4);
    struct p141_journal recovered;
    assert(p141_journal_mount(&recovered,&dev,8,64)==0);
    assert(recovered.next_sequence==2 && recovered.next_sector==3);
    uint8_t *record=disk[10];
    assert(memcmp(record,P141_JOURNAL_RECORD_MAGIC,8)==0);
    assert(record[12]==sizeof(msg));
    assert(memcmp(record+32,msg,sizeof(msg))==0);
    assert(recovered.record_count==1u);
    struct p141_journal_record info;
    char recovered_payload[64]={0};
    assert(p141_journal_read(&recovered,0,&info,recovered_payload,sizeof(recovered_payload))==0);
    assert(info.type==7u && info.sequence==1u && info.payload_length==sizeof(msg));
    assert(memcmp(recovered_payload,msg,sizeof(msg))==0);
    assert(p141_journal_crc32(msg,sizeof(msg))!=0);
    disk[10][32] ^= 0x01u;
    assert(p141_journal_mount(&recovered,&dev,8,64)==-4);
    disk[10][32] ^= 0x01u;
    assert(p141_journal_mount(&recovered,&dev,8,64)==0);
    fail_write_lba=8; /* Fail the next superblock publication after record data flush. */
    assert(p141_journal_append(&recovered,8,msg,sizeof(msg),0)==-4);
    assert(p141_journal_mount(&recovered,&dev,8,64)==0);
    assert(recovered.record_count==1u && recovered.next_sector==3u);
    assert(p141_journal_append(&recovered,8,msg,sizeof(msg),0)==0);
    assert(recovered.record_count==2u);
    assert(p141_journal_append(&recovered,1,msg,P141_JOURNAL_MAX_PAYLOAD+1u,0)==-1);
    assert(p141_journal_mount(&recovered,&dev,120,16)==-1);
    return 0;
}
