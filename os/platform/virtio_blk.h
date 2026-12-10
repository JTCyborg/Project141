#ifndef PROJECT141_VIRTIO_BLK_H
#define PROJECT141_VIRTIO_BLK_H

#include <stdint.h>
#include "pci.h"

struct virtio_blk_info {
    uint16_t io_base;
    uint16_t queue_size;
    uint64_t capacity_sectors;
    uint8_t driver_present;
    uint8_t queue_ready;
};

int virtio_blk_init(const struct pci_device_info *device,
                    uint64_t hhdm_offset);
const struct virtio_blk_info *virtio_blk_get_info(void);
int virtio_blk_read_sector(uint64_t lba, uint8_t *buffer);

#endif
