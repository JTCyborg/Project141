#ifndef PROJECT141_VIRTIO_NET_H
#define PROJECT141_VIRTIO_NET_H

#include <stdint.h>
#include "pci.h"

struct virtio_net_info {
    uint16_t io_base;
    uint16_t rx_queue_size;
    uint16_t tx_queue_size;
    uint32_t host_features;
    uint8_t mac[6];
    uint8_t mac_available;
    uint8_t driver_present;
    uint8_t queues_ready;
};

int virtio_net_init(const struct pci_device_info *device,
                    uint64_t hhdm_offset);
const struct virtio_net_info *virtio_net_get_info(void);
int virtio_net_receive(uint8_t *buffer, uint16_t capacity);
int virtio_net_send(const uint8_t *frame, uint16_t length);

#endif
