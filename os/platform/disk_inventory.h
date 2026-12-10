#ifndef PROJECT141_DISK_INVENTORY_H
#define PROJECT141_DISK_INVENTORY_H

#include <stdint.h>

#define DISK_INVENTORY_SECTOR_SIZE 512u

enum disk_layout_kind {
    DISK_LAYOUT_UNKNOWN = 0,
    DISK_LAYOUT_NO_PARTITIONS = 1,
    DISK_LAYOUT_MBR_PARTITIONED = 2,
    DISK_LAYOUT_GPT_HEADER_UNVERIFIED = 3,
    DISK_LAYOUT_GPT_PROTECTIVE_UNVERIFIED = 4
};

struct disk_inventory {
    enum disk_layout_kind layout;
    uint64_t capacity_sectors;
    uint64_t gpt_current_lba;
    uint64_t gpt_backup_lba;
    uint64_t gpt_first_usable_lba;
    uint64_t gpt_last_usable_lba;
    uint64_t gpt_entries_lba;
    uint32_t mbr_partition_count;
    uint32_t gpt_header_size;
    uint32_t gpt_entry_count;
    uint32_t gpt_entry_size;
    uint8_t mbr_signature_present;
    uint8_t protective_mbr_present;
    uint8_t gpt_signature_present;
    uint8_t gpt_header_structural;
};

/*
 * Classifies only the standard MBR/GPT metadata in LBA 0 and LBA 1.
 * It never treats unrecognized sectors as free space and performs no I/O.
 * GPT structural checks do not verify header or partition-array CRCs.
 */
int disk_inventory_analyze(const uint8_t sector0[DISK_INVENTORY_SECTOR_SIZE],
                           const uint8_t sector1[DISK_INVENTORY_SECTOR_SIZE],
                           uint64_t capacity_sectors,
                           struct disk_inventory *result);

#endif
