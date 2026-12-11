#include "disk_inventory.h"

#include <assert.h>
#include <stdint.h>
#include <string.h>

static void write_le32(uint8_t *p, uint32_t value) {
    p[0] = (uint8_t)value;
    p[1] = (uint8_t)(value >> 8);
    p[2] = (uint8_t)(value >> 16);
    p[3] = (uint8_t)(value >> 24);
}

static void write_le64(uint8_t *p, uint64_t value) {
    write_le32(p, (uint32_t)value);
    write_le32(p + 4, (uint32_t)(value >> 32));
}

static void set_mbr_signature(uint8_t *sector) {
    sector[510] = 0x55u;
    sector[511] = 0xaau;
}

static void set_gpt_header(uint8_t *sector, uint64_t capacity) {
    memcpy(sector, "EFI PART", 8u);
    write_le32(sector + 12u, 92u);
    write_le64(sector + 24u, 1u);
    write_le64(sector + 32u, capacity - 1u);
    write_le64(sector + 40u, 34u);
    write_le64(sector + 48u, capacity - 34u);
    write_le64(sector + 72u, 2u);
    write_le32(sector + 80u, 128u);
    write_le32(sector + 84u, 128u);
}

int main(void) {
    uint8_t lba0[512] = {0};
    uint8_t lba1[512] = {0};
    struct disk_inventory info;
    const uint64_t capacity = 32768u;

    assert(disk_inventory_analyze(0, lba1, capacity, &info) == -1);
    assert(disk_inventory_analyze(lba0, lba1, 0u, &info) == -1);

    assert(disk_inventory_analyze(lba0, lba1, capacity, &info) == 0);
    assert(info.layout == DISK_LAYOUT_UNKNOWN);
    assert(info.mbr_partition_count == 0u);

    set_mbr_signature(lba0);
    assert(disk_inventory_analyze(lba0, lba1, capacity, &info) == 0);
    assert(info.layout == DISK_LAYOUT_NO_PARTITIONS);
    assert(info.mbr_signature_present == 1u);
    assert(info.mbr_partition_count == 0u);

    lba0[446u + 4u] = 0x0cu;
    write_le32(lba0 + 446u + 12u, 1000u);
    assert(disk_inventory_analyze(lba0, lba1, capacity, &info) == 0);
    assert(info.layout == DISK_LAYOUT_MBR_PARTITIONED);
    assert(info.mbr_partition_count == 1u);

    memset(lba0, 0, sizeof(lba0));
    set_mbr_signature(lba0);
    lba0[446u + 4u] = 0xeeu;
    write_le32(lba0 + 446u + 12u, capacity - 1u);
    set_gpt_header(lba1, capacity);
    assert(disk_inventory_analyze(lba0, lba1, capacity, &info) == 0);
    assert(info.layout == DISK_LAYOUT_GPT_PROTECTIVE_UNVERIFIED);
    assert(info.protective_mbr_present == 1u);
    assert(info.gpt_signature_present == 1u);
    assert(info.gpt_header_structural == 1u);

    write_le64(lba1 + 24u, 7u);
    assert(disk_inventory_analyze(lba0, lba1, capacity, &info) == 0);
    assert(info.gpt_header_structural == 0u);
    assert(info.layout == DISK_LAYOUT_GPT_PROTECTIVE_UNVERIFIED);

    memset(lba0, 0, sizeof(lba0));
    set_mbr_signature(lba0);
    memset(lba1, 0, sizeof(lba1));
    set_gpt_header(lba1, capacity);
    assert(disk_inventory_analyze(lba0, lba1, capacity, &info) == 0);
    assert(info.layout == DISK_LAYOUT_GPT_HEADER_UNVERIFIED);

    return 0;
}
