#ifndef PROJECT141_VIRTIO_NET_H
#define PROJECT141_VIRTIO_NET_H

#include <stdint.h>
#include "pci.h"

struct virtio_net_info {
    uint16_t io_base;
    uint32_t host_features;
    uint8_t mac[6];
    uint8_t mac_available;
    uint8_t driver_present;
};

int virtio_net_init(const struct pci_device_info *device);
const struct virtio_net_info *virtio_net_get_info(void);

#endif
