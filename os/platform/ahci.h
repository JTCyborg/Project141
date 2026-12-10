#ifndef PROJECT141_AHCI_H
#define PROJECT141_AHCI_H

#include <stdint.h>
#include "pci.h"

#define AHCI_MAX_PORTS 32u

struct ahci_port_info {
    uint8_t port_number;
    uint8_t present;
    uint8_t identified;
    uint8_t atapi;
    uint8_t flush_cache_supported;
    uint8_t flush_cache_ext_supported;
    uint32_t signature;
    uint64_t capacity_sectors;
    char model[41];
    char serial[21];
};

struct ahci_controller_info {
    uint64_t mmio_physical;
    uint32_t version;
    uint32_t implemented_ports;
    uint32_t detected_ports;
    uint32_t identified_ports;
    struct ahci_port_info ports[AHCI_MAX_PORTS];
};

int ahci_init(const struct pci_device_info *device, uint64_t hhdm_offset);
const struct ahci_controller_info *ahci_get_info(void);
int ahci_read_sector(uint32_t port_number, uint64_t lba, uint8_t *buffer);
int ahci_write_sector(uint32_t port_number, uint64_t lba, const uint8_t *buffer);
int ahci_flush_cache(uint32_t port_number);

#endif
