#ifndef PROJECT141_AHCI_BLOCK_H
#define PROJECT141_AHCI_BLOCK_H

#include <stdint.h>
#include "raw_journal.h"

struct p141_ahci_block_context { uint32_t port_number; };

/* Binds an identified AHCI SATA port to the journal block-device interface.
 * Binding performs no writes; writes occur only through explicit journal APIs. */
int p141_ahci_block_bind(struct p141_block_device *device,
                         struct p141_ahci_block_context *context,
                         uint32_t port_number);

#endif
