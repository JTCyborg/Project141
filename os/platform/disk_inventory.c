#include "disk_inventory.h"

static uint32_t read_le32(const uint8_t *p) {
    return (uint32_t)p[0] |
           ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) |
           ((uint32_t)p[3] << 24);
}

static uint64_t read_le64(const uint8_t *p) {
    return (uint64_t)read_le32(p) |
           ((uint64_t)read_le32(p + 4) << 32);
}

static int bytes_equal(const uint8_t *a, const char *b, uint32_t length) {
    for (uint32_t i = 0; i < length; ++i) {
        if (a[i] != (uint8_t)b[i]) return 0;
    }
    return 1;
}

int disk_inventory_analyze(const uint8_t sector0[DISK_INVENTORY_SECTOR_SIZE],
                           const uint8_t sector1[DISK_INVENTORY_SECTOR_SIZE],
                           uint64_t capacity_sectors,
                           struct disk_inventory *result) {
    if (sector0 == 0 || sector1 == 0 || result == 0 ||
        capacity_sectors == 0)
        return -1;

    uint8_t *out = (uint8_t *)result;
    for (uint32_t i = 0; i < sizeof(*result); ++i) out[i] = 0;
    result->capacity_sectors = capacity_sectors;

    result->mbr_signature_present =
        (uint8_t)(sector0[510] == 0x55u && sector0[511] == 0xaau);

    if (result->mbr_signature_present) {
        for (uint32_t i = 0; i < 4u; ++i) {
            const uint8_t *entry = sector0 + 446u + i * 16u;
            uint8_t type = entry[4];
            uint32_t sectors = read_le32(entry + 12u);
            if (type != 0u && sectors != 0u) {
                ++result->mbr_partition_count;
                if (type == 0xeeu)
                    result->protective_mbr_present = 1u;
            }
        }
    }

    result->gpt_signature_present =
        (uint8_t)bytes_equal(sector1, "EFI PART", 8u);

    if (result->gpt_signature_present) {
        result->gpt_header_size = read_le32(sector1 + 12u);
        result->gpt_current_lba = read_le64(sector1 + 24u);
        result->gpt_backup_lba = read_le64(sector1 + 32u);
        result->gpt_first_usable_lba = read_le64(sector1 + 40u);
        result->gpt_last_usable_lba = read_le64(sector1 + 48u);
        result->gpt_entries_lba = read_le64(sector1 + 72u);
        result->gpt_entry_count = read_le32(sector1 + 80u);
        result->gpt_entry_size = read_le32(sector1 + 84u);

        uint32_t header_size = result->gpt_header_size;
        uint64_t last_lba = capacity_sectors - 1u;
        uint64_t entry_bytes =
            (uint64_t)result->gpt_entry_count * result->gpt_entry_size;
        uint64_t entry_sectors =
            (entry_bytes + DISK_INVENTORY_SECTOR_SIZE - 1u) /
            DISK_INVENTORY_SECTOR_SIZE;
        uint32_t entries_valid =
            result->gpt_entry_count != 0u &&
            result->gpt_entry_size >= 128u &&
            (result->gpt_entry_size % 8u) == 0u &&
            entry_sectors != 0u;
        result->gpt_header_structural = (uint8_t)(
            header_size >= 92u &&
            header_size <= DISK_INVENTORY_SECTOR_SIZE &&
            result->gpt_current_lba == 1u &&
            result->gpt_backup_lba == last_lba &&
            result->gpt_first_usable_lba >= 2u &&
            result->gpt_first_usable_lba <= result->gpt_last_usable_lba &&
            result->gpt_last_usable_lba < result->gpt_backup_lba &&
            result->gpt_entries_lba >= 2u &&
            result->gpt_entries_lba <= result->gpt_first_usable_lba &&
            result->gpt_entries_lba < result->gpt_backup_lba &&
            entries_valid &&
            entry_sectors <= result->gpt_first_usable_lba -
                             result->gpt_entries_lba &&
            entry_sectors <= result->gpt_backup_lba -
                             result->gpt_entries_lba);
    }

    if (result->gpt_signature_present && result->protective_mbr_present) {
        result->layout = DISK_LAYOUT_GPT_PROTECTIVE_UNVERIFIED;
    } else if (result->gpt_signature_present && result->gpt_header_structural) {
        result->layout = DISK_LAYOUT_GPT_HEADER_UNVERIFIED;
    } else if (result->mbr_partition_count != 0u) {
        result->layout = DISK_LAYOUT_MBR_PARTITIONED;
    } else if (result->mbr_signature_present &&
               !result->gpt_signature_present) {
        result->layout = DISK_LAYOUT_NO_PARTITIONS;
    } else if (result->protective_mbr_present) {
        result->layout = DISK_LAYOUT_GPT_PROTECTIVE_UNVERIFIED;
    } else {
        result->layout = DISK_LAYOUT_UNKNOWN;
    }

    return 0;
}
