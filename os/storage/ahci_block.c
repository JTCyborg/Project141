#include "ahci_block.h"
#include "../platform/ahci.h"

static int ahci_read(void *opaque, uint64_t lba, uint8_t *sector) {
    const struct p141_ahci_block_context *context =
        (const struct p141_ahci_block_context *)opaque;
    return ahci_read_sector(context->port_number,lba,sector);
}
static int ahci_write(void *opaque, uint64_t lba, const uint8_t *sector) {
    const struct p141_ahci_block_context *context =
        (const struct p141_ahci_block_context *)opaque;
    return ahci_write_sector(context->port_number,lba,sector);
}
static int ahci_flush(void *opaque) {
    const struct p141_ahci_block_context *context =
        (const struct p141_ahci_block_context *)opaque;
    return ahci_flush_cache(context->port_number);
}

int p141_ahci_block_bind(struct p141_block_device *device,
                         struct p141_ahci_block_context *context,
                         uint32_t port_number) {
    if (!device || !context || port_number>=AHCI_MAX_PORTS) return -1;
    const struct ahci_controller_info *controller=ahci_get_info();
    if (!controller || !controller->ports[port_number].identified ||
        controller->ports[port_number].atapi ||
        controller->ports[port_number].capacity_sectors==0) return -2;
    context->port_number=port_number;
    device->context=context;
    device->read=ahci_read;
    device->write=ahci_write;
    device->flush=ahci_flush;
    device->capacity_sectors=controller->ports[port_number].capacity_sectors;
    return 0;
}
