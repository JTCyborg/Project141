#ifndef PROJECT141_RAW_JOURNAL_H
#define PROJECT141_RAW_JOURNAL_H

#include <stdint.h>

#define P141_JOURNAL_SECTOR_SIZE 512u
#define P141_JOURNAL_VERSION 1u
#define P141_JOURNAL_MAGIC "P141JNL1"
#define P141_JOURNAL_RECORD_MAGIC "P141REC1"
#define P141_JOURNAL_MAX_PAYLOAD (P141_JOURNAL_SECTOR_SIZE - 32u)

typedef int (*p141_sector_read_fn)(void *context, uint64_t lba, uint8_t *sector);
typedef int (*p141_sector_write_fn)(void *context, uint64_t lba, const uint8_t *sector);
typedef int (*p141_sector_flush_fn)(void *context);

struct p141_block_device {
    void *context;
    p141_sector_read_fn read;
    p141_sector_write_fn write;
    p141_sector_flush_fn flush;
    uint64_t capacity_sectors;
};

struct p141_journal {
    struct p141_block_device device;
    uint64_t start_lba;
    uint64_t sector_count;
    uint64_t generation;
    uint64_t next_sequence;
    uint64_t next_sector;
    uint64_t record_count;
    uint32_t active_superblock;
    uint8_t mounted;
};

/* Mount is read-only. It never initializes or modifies an unknown region. */
int p141_journal_mount(struct p141_journal *journal,
                       const struct p141_block_device *device,
                       uint64_t start_lba, uint64_t sector_count);

/* Explicitly initializes exactly the supplied extent; caller must have
 * obtained authorization and verified that the extent is disposable. */
int p141_journal_format(struct p141_journal *journal,
                        const struct p141_block_device *device,
                        uint64_t start_lba, uint64_t sector_count);

/* Appends one sector-bounded record; payload is copied into journal. */
int p141_journal_append(struct p141_journal *journal,
                        uint32_t type, const void *payload,
                        uint32_t payload_length, uint64_t *sequence_out);

struct p141_journal_record { uint32_t type; uint32_t payload_length; uint64_t sequence; };
int p141_journal_read(struct p141_journal *journal, uint64_t index,
                      struct p141_journal_record *record,
                      void *payload, uint32_t payload_capacity);

uint32_t p141_journal_crc32(const void *data, uint32_t length);

#endif
