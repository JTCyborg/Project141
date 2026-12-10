#ifndef PROJECT141_PCI_H
#define PROJECT141_PCI_H

#include <stdint.h>

struct pci_device_info {
    uint8_t bus;
    uint8_t device;
    uint8_t function;
    uint16_t vendor_id;
    uint16_t device_id;
    uint8_t class_code;
    uint8_t subclass;
    uint8_t programming_interface;
    uint8_t header_type;
};

struct pci_scan_info {
    uint32_t device_count;
    uint32_t network_controller_count;
    uint32_t storage_controller_count;
    uint32_t virtio_network_count;
    uint32_t virtio_block_count;
    uint32_t ahci_controller_count;
    uint8_t has_virtio_network;
    uint8_t has_virtio_block;
    uint8_t has_ahci_controller;
    struct pci_device_info first_virtio_network;
    struct pci_device_info first_virtio_block;
    struct pci_device_info first_ahci_controller;
};

int pci_init(void);
const struct pci_scan_info *pci_get_scan_info(void);
uint32_t pci_read_config32(uint8_t bus, uint8_t device,
                           uint8_t function, uint8_t offset);

#endif
