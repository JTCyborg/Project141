#include "virtio_net.h"

#define PCI_CONFIG_ADDRESS 0x0cf8
#define PCI_CONFIG_DATA    0x0cfc
#define PCI_COMMAND_IO      0x0001u
#define PCI_COMMAND_MASTER  0x0004u
#define VIRTIO_VENDOR_ID    0x1af4u
#define VIRTIO_NET_DEVICE   0x1000u
#define VIRTIO_NET_F_MAC    (1u << 5)
#define VIRTIO_STATUS_ACK       0x01u
#define VIRTIO_STATUS_DRIVER    0x02u
#define VIRTIO_STATUS_FAILED   0x80u

static struct virtio_net_info net_info;

static inline void outb(uint16_t port, uint8_t value) {
    __asm__ volatile ("outb %0, %1" : : "a"(value), "Nd"(port));
}

static inline uint8_t inb(uint16_t port) {
    uint8_t value;
    __asm__ volatile ("inb %1, %0" : "=a"(value) : "Nd"(port));
    return value;
}

static inline void outw(uint16_t port, uint16_t value) {
    __asm__ volatile ("outw %0, %1" : : "a"(value), "Nd"(port));
}

static inline uint16_t inw(uint16_t port) {
    uint16_t value;
    __asm__ volatile ("inw %1, %0" : "=a"(value) : "Nd"(port));
    return value;
}

static inline void outl(uint16_t port, uint32_t value) {
    __asm__ volatile ("outl %0, %1" : : "a"(value), "Nd"(port));
}

static inline uint32_t inl(uint16_t port) {
    uint32_t value;
    __asm__ volatile ("inl %1, %0" : "=a"(value) : "Nd"(port));
    return value;
}

static uint32_t pci_read32(const struct pci_device_info *device,
                           uint8_t offset) {
    uint32_t address = 0x80000000u |
        ((uint32_t)device->bus << 16) |
        ((uint32_t)device->device << 11) |
        ((uint32_t)device->function << 8) |
        ((uint32_t)offset & 0xfcu);
    outl(PCI_CONFIG_ADDRESS, address);
    return inl(PCI_CONFIG_DATA);
}

static void pci_write32(const struct pci_device_info *device,
                        uint8_t offset, uint32_t value) {
    uint32_t address = 0x80000000u |
        ((uint32_t)device->bus << 16) |
        ((uint32_t)device->device << 11) |
        ((uint32_t)device->function << 8) |
        ((uint32_t)offset & 0xfcu);
    outl(PCI_CONFIG_ADDRESS, address);
    outl(PCI_CONFIG_DATA, value);
}

static void pci_write_command(const struct pci_device_info *device,
                              uint16_t command) {
    uint32_t value = pci_read32(device, 0x04);
    pci_write32(device, 0x04, (value & 0xffff0000u) | command);
}

static void set_failed(uint16_t io_base) {
    if (io_base != 0) outb((uint16_t)(io_base + 18u), VIRTIO_STATUS_FAILED);
}

int virtio_net_init(const struct pci_device_info *device) {
    net_info = (struct virtio_net_info){0};
    if (device == 0 || device->vendor_id != VIRTIO_VENDOR_ID ||
        device->device_id != VIRTIO_NET_DEVICE) return -1;

    /* QEMU's transitional 1af4:1000 device exposes the legacy I/O transport. */
    uint32_t bar0 = pci_read32(device, 0x10);
    if ((bar0 & 1u) == 0) return -2;

    uint32_t port = bar0 & ~3u;
    if (port == 0 || port > 0xffe0u) return -3;
    uint16_t io_base = (uint16_t)port;

    uint32_t command_status = pci_read32(device, 0x04);
    uint16_t command = (uint16_t)command_status;
    command |= PCI_COMMAND_IO | PCI_COMMAND_MASTER;
    pci_write_command(device, command);

    net_info.io_base = io_base;

    /* Reset, then acknowledge the device and announce this driver. */
    outb((uint16_t)(io_base + 18u), 0);
    if (inb((uint16_t)(io_base + 18u)) != 0) {
        set_failed(io_base);
        return -4;
    }
    outb((uint16_t)(io_base + 18u), VIRTIO_STATUS_ACK);
    outb((uint16_t)(io_base + 18u),
         VIRTIO_STATUS_ACK | VIRTIO_STATUS_DRIVER);

    uint32_t host_features = inl(io_base);
    net_info.host_features = host_features;
    if ((host_features & VIRTIO_NET_F_MAC) == 0) {
        set_failed(io_base);
        return -5;
    }

    /* Negotiate only the stable MAC-address feature; no checksum or offloads. */
    outl((uint16_t)(io_base + 4u), VIRTIO_NET_F_MAC);
    uint32_t accepted = inl((uint16_t)(io_base + 4u));
    if ((accepted & VIRTIO_NET_F_MAC) == 0) {
        set_failed(io_base);
        return -6;
    }

    for (uint32_t i = 0; i < 6; ++i)
        net_info.mac[i] = inb((uint16_t)(io_base + 20u + i));

    net_info.mac_available = 1;
    net_info.driver_present = 1;
    return 0;
}

const struct virtio_net_info *virtio_net_get_info(void) {
    return &net_info;
}
