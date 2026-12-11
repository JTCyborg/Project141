#include "acpi.h"
#include "vmm.h"

#define ACPI_MAX_TABLE_BYTES (1024U * 1024U)
#define ACPI_RSDP_V1_SIZE 20U
#define ACPI_RSDP_V2_MIN_SIZE 36U

struct rsdp_v1 {
    char signature[8];
    uint8_t checksum;
    char oem_id[6];
    uint8_t revision;
    uint32_t rsdt_address;
} __attribute__((packed));

struct rsdp_v2 {
    struct rsdp_v1 first;
    uint32_t length;
    uint64_t xsdt_address;
    uint8_t extended_checksum;
    uint8_t reserved[3];
} __attribute__((packed));

struct acpi_sdt_header {
    char signature[4];
    uint32_t length;
    uint8_t revision;
    uint8_t checksum;
    char oem_id[6];
    char oem_table_id[8];
    uint32_t oem_revision;
    uint32_t creator_id;
    uint32_t creator_revision;
} __attribute__((packed));

struct acpi_madt {
    struct acpi_sdt_header header;
    uint32_t local_apic_address;
    uint32_t flags;
    uint8_t entries[];
} __attribute__((packed));

struct madt_entry_header {
    uint8_t type;
    uint8_t length;
} __attribute__((packed));

struct madt_local_apic {
    struct madt_entry_header header;
    uint8_t processor_uid;
    uint8_t apic_id;
    uint32_t flags;
} __attribute__((packed));

struct madt_io_apic {
    struct madt_entry_header header;
    uint8_t io_apic_id;
    uint8_t reserved;
    uint32_t address;
    uint32_t global_system_interrupt_base;
} __attribute__((packed));

struct madt_interrupt_override {
    struct madt_entry_header header;
    uint8_t bus;
    uint8_t source;
    uint32_t global_system_interrupt;
    uint16_t flags;
} __attribute__((packed));

struct madt_local_apic_override {
    struct madt_entry_header header;
    uint16_t reserved;
    uint64_t address;
} __attribute__((packed));

struct madt_x2apic {
    struct madt_entry_header header;
    uint16_t reserved;
    uint32_t x2apic_id;
    uint32_t flags;
    uint32_t processor_uid;
} __attribute__((packed));

static struct acpi_platform_info platform_info;

static int bytes_equal(const char *a, const char *b, uint32_t length) {
    for (uint32_t i = 0; i < length; ++i)
        if (a[i] != b[i]) return 0;
    return 1;
}

static int checksum_valid(const void *data, uint32_t length) {
    const uint8_t *bytes = (const uint8_t *)data;
    uint8_t sum = 0;
    for (uint32_t i = 0; i < length; ++i) sum = (uint8_t)(sum + bytes[i]);
    return sum == 0;
}

static const void *physical_pointer_range(uint64_t physical,
                                               uint32_t length) {
    if (physical == 0 || length == 0 ||
        physical > UINT64_MAX - (uint64_t)length) return 0;

    uint64_t first_page = physical & ~4095ULL;
    uint64_t last_byte = physical + length - 1ULL;
    uint64_t last_page = last_byte & ~4095ULL;
    for (uint64_t page = first_page;; page += 4096ULL) {
        if (vmm_map_physical(page) == 0) return 0;
        if (page == last_page) break;
        if (page > UINT64_MAX - 4096ULL) return 0;
    }
    return (const void *)(uintptr_t)vmm_map_physical(physical);
}

static const struct acpi_sdt_header *get_table(uint64_t physical) {
    const struct acpi_sdt_header *header =
        (const struct acpi_sdt_header *)physical_pointer_range(
            physical, sizeof(struct acpi_sdt_header));
    if (header == 0 || header->length < sizeof(*header) ||
        header->length > ACPI_MAX_TABLE_BYTES) return 0;

    header = (const struct acpi_sdt_header *)physical_pointer_range(
        physical, header->length);
    if (header == 0 || !checksum_valid(header, header->length)) return 0;
    return header;
}

static int parse_madt(const struct acpi_madt *madt) {
    if (madt->header.length < sizeof(*madt)) return 0;

    platform_info.local_apic_address = madt->local_apic_address;
    platform_info.has_legacy_pic = (uint8_t)((madt->flags & 1U) != 0);

    uint32_t offset = (uint32_t)sizeof(*madt);
    while (offset < madt->header.length) {
        uint32_t remaining = madt->header.length - offset;
        if (remaining < sizeof(struct madt_entry_header)) return 0;

        const struct madt_entry_header *entry =
            (const struct madt_entry_header *)((const uint8_t *)madt + offset);
        if (entry->length < sizeof(*entry) || entry->length > remaining)
            return 0;

        switch (entry->type) {
            case 0:
                if (entry->length < sizeof(struct madt_local_apic)) return 0;
                ++platform_info.processor_count;
                break;
            case 1:
                if (entry->length < sizeof(struct madt_io_apic)) return 0;
                ++platform_info.io_apic_count;
                break;
            case 2:
                if (entry->length < sizeof(struct madt_interrupt_override)) return 0;
                ++platform_info.interrupt_override_count;
                break;
            case 5:
                if (entry->length < sizeof(struct madt_local_apic_override)) return 0;
                platform_info.local_apic_address =
                    ((const struct madt_local_apic_override *)entry)->address;
                break;
            case 9:
                if (entry->length < sizeof(struct madt_x2apic)) return 0;
                ++platform_info.processor_count;
                break;
            default:
                break;
        }
        offset += entry->length;
    }

    platform_info.has_madt = 1;
    return 1;
}

static int scan_root_table(const struct acpi_sdt_header *root,
                           uint32_t entry_size) {
    if (root->length < sizeof(*root) ||
        ((root->length - sizeof(*root)) % entry_size) != 0) return 0;

    uint32_t count = (root->length - (uint32_t)sizeof(*root)) / entry_size;
    const uint8_t *entries = (const uint8_t *)root + sizeof(*root);
    for (uint32_t i = 0; i < count; ++i) {
        uint64_t address = 0;
        if (entry_size == 8) {
            const uint64_t *items = (const uint64_t *)entries;
            address = items[i];
        } else {
            const uint32_t *items = (const uint32_t *)entries;
            address = items[i];
        }
        if (address == 0) continue;

        const struct acpi_sdt_header *table = get_table(address);
        if (table == 0) continue;
        if (bytes_equal(table->signature, "APIC", 4)) {
            if (!parse_madt((const struct acpi_madt *)table)) return 0;
            return 1;
        }
    }
    return 1;
}

int acpi_init(uint64_t rsdp_physical_address, uint64_t hhdm_offset) {
    (void)hhdm_offset; /* ACPI pages are mapped explicitly through the VMM. */
    platform_info = (struct acpi_platform_info){0};

    if (rsdp_physical_address == 0) return -1;
    const struct rsdp_v1 *rsdp =
        (const struct rsdp_v1 *)physical_pointer_range(
            rsdp_physical_address, 4096U);
    if (rsdp == 0) return -1;
    if (!bytes_equal(rsdp->signature, "RSD PTR ", 8) ||
        !checksum_valid(rsdp, ACPI_RSDP_V1_SIZE)) return -1;

    uint64_t root_address = rsdp->rsdt_address;
    uint32_t entry_size = 4;
    if (rsdp->revision >= 2) {
        const struct rsdp_v2 *extended = (const struct rsdp_v2 *)rsdp;
        if (extended->length < ACPI_RSDP_V2_MIN_SIZE ||
            extended->length > 4096 ||
            !checksum_valid(extended, extended->length)) return -1;
        if (extended->xsdt_address != 0) {
            root_address = extended->xsdt_address;
            entry_size = 8;
        }
    }

    const struct acpi_sdt_header *root = get_table(root_address);
    if (root == 0) return -1;
    if ((entry_size == 8 && !bytes_equal(root->signature, "XSDT", 4)) ||
        (entry_size == 4 && !bytes_equal(root->signature, "RSDT", 4)))
        return -1;

    if (!scan_root_table(root, entry_size)) return -1;
    return 0;
}

const struct acpi_platform_info *acpi_get_platform_info(void) {
    return &platform_info;
}
