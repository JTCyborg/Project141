#ifndef PROJECT141_ACPI_H
#define PROJECT141_ACPI_H

#include <stdint.h>

struct acpi_platform_info {
    uint64_t local_apic_address;
    uint32_t processor_count;
    uint32_t io_apic_count;
    uint32_t interrupt_override_count;
    uint8_t has_madt;
    uint8_t has_legacy_pic;
};

int acpi_init(uint64_t rsdp_physical_address, uint64_t hhdm_offset);
const struct acpi_platform_info *acpi_get_platform_info(void);

#endif
