#include "pci.h"

#define PCI_CONFIG_ADDRESS 0x0cf8
#define PCI_CONFIG_DATA    0x0cfc
#define PCI_VENDOR_INVALID 0xffff
#define PCI_CLASS_NETWORK  0x02
#define PCI_CLASS_STORAGE  0x01
#define PCI_SUBCLASS_SATA  0x06
#define PCI_PROGIF_AHCI    0x01
#define VIRTIO_VENDOR_ID   0x1af4
#define VIRTIO_BLOCK_TRANSITIONAL 0x1001
#define VIRTIO_BLOCK_MODERN       0x1042

static struct pci_scan_info scan_info;

static inline void outl(uint16_t port, uint32_t value) {
    __asm__ volatile ("outl %0, %1" : : "a"(value), "Nd"(port));
}

static inline uint32_t inl(uint16_t port) {
    uint32_t value;
    __asm__ volatile ("inl %1, %0" : "=a"(value) : "Nd"(port));
    return value;
}

uint32_t pci_read_config32(uint8_t bus, uint8_t device,
                           uint8_t function, uint8_t offset) {
    if (device >= 32 || function >= 8 || (offset & 3u) != 0) return 0xffffffffu;
    uint32_t address = 0x80000000u |
        ((uint32_t)bus << 16) |
        ((uint32_t)device << 11) |
        ((uint32_t)function << 8) |
        ((uint32_t)offset & 0xfcu);
    outl(PCI_CONFIG_ADDRESS, address);
    return inl(PCI_CONFIG_DATA);
}

static uint16_t config16(uint8_t bus, uint8_t device,
                         uint8_t function, uint8_t offset) {
    uint32_t value = pci_read_config32(bus, device, function, offset & 0xfcu);
    return (uint16_t)(value >> ((offset & 2u) * 8u));
}

static uint8_t config8(uint8_t bus, uint8_t device,
                       uint8_t function, uint8_t offset) {
    uint32_t value = pci_read_config32(bus, device, function, offset & 0xfcu);
    return (uint8_t)(value >> ((offset & 3u) * 8u));
}

static void record_function(uint8_t bus, uint8_t device, uint8_t function) {
    uint16_t vendor = config16(bus, device, function, 0x00);
    if (vendor == PCI_VENDOR_INVALID) return;

    uint16_t product = config16(bus, device, function, 0x02);
    uint8_t revision = config8(bus, device, function, 0x08);
    (void)revision;
    uint8_t programming_interface = config8(bus, device, function, 0x09);
    uint8_t subclass = config8(bus, device, function, 0x0a);
    uint8_t class_code = config8(bus, device, function, 0x0b);
    uint8_t header_type = config8(bus, device, function, 0x0e);

    ++scan_info.device_count;
    if (class_code == PCI_CLASS_STORAGE) {
        ++scan_info.storage_controller_count;
        if (vendor == VIRTIO_VENDOR_ID &&
            (product == VIRTIO_BLOCK_TRANSITIONAL ||
             product == VIRTIO_BLOCK_MODERN)) {
            ++scan_info.virtio_block_count;
            if (!scan_info.has_virtio_block) {
                scan_info.has_virtio_block = 1;
                scan_info.first_virtio_block = (struct pci_device_info) {
                    .bus = bus, .device = device, .function = function,
                    .vendor_id = vendor, .device_id = product,
                    .class_code = class_code, .subclass = subclass,
                    .programming_interface = programming_interface,
                    .header_type = header_type
                };
            }
        }
        if (subclass == PCI_SUBCLASS_SATA &&
            programming_interface == PCI_PROGIF_AHCI) {
            ++scan_info.ahci_controller_count;
            if (!scan_info.has_ahci_controller) {
                scan_info.has_ahci_controller = 1;
                scan_info.first_ahci_controller = (struct pci_device_info) {
                    .bus = bus, .device = device, .function = function,
                    .vendor_id = vendor, .device_id = product,
                    .class_code = class_code, .subclass = subclass,
                    .programming_interface = programming_interface,
                    .header_type = header_type
                };
            }
        }
    }

    if (class_code == PCI_CLASS_NETWORK) {
        ++scan_info.network_controller_count;
        if (vendor == VIRTIO_VENDOR_ID &&
            (product == 0x1000 || product == 0x1041)) {
            ++scan_info.virtio_network_count;
            if (!scan_info.has_virtio_network) {
                scan_info.has_virtio_network = 1;
                scan_info.first_virtio_network = (struct pci_device_info) {
                    .bus = bus, .device = device, .function = function,
                    .vendor_id = vendor, .device_id = product,
                    .class_code = class_code, .subclass = subclass,
                    .programming_interface = programming_interface,
                    .header_type = header_type
                };
            }
        }
    }
}

int pci_init(void) {
    scan_info = (struct pci_scan_info){0};

    /* PCI Configuration Mechanism #1. Scan all 256 bus numbers so PCIe
       bridges and firmware-assigned secondary buses are covered. */
    for (uint32_t bus = 0; bus < 256; ++bus) {
        for (uint32_t device = 0; device < 32; ++device) {
            uint16_t vendor0 = config16((uint8_t)bus, (uint8_t)device, 0, 0x00);
            if (vendor0 == PCI_VENDOR_INVALID) continue;

            record_function((uint8_t)bus, (uint8_t)device, 0);
            uint8_t header = config8((uint8_t)bus, (uint8_t)device, 0, 0x0e);
            if ((header & 0x80u) == 0) continue;

            for (uint32_t function = 1; function < 8; ++function) {
                if (config16((uint8_t)bus, (uint8_t)device,
                             (uint8_t)function, 0x00) != PCI_VENDOR_INVALID) {
                    record_function((uint8_t)bus, (uint8_t)device,
                                    (uint8_t)function);
                }
            }
        }
    }
    return 0;
}

const struct pci_scan_info *pci_get_scan_info(void) {
    return &scan_info;
}
