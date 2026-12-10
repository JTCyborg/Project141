#ifndef PROJECT141_VMM_H
#define PROJECT141_VMM_H

#include <stdint.h>

#define VMM_PAGE_SIZE 4096ULL
#define VMM_PAGE_WRITABLE 0x002ULL

int vmm_init(uint64_t hhdm_offset);
uint64_t vmm_virtual_base(void);
int vmm_map_page(uint64_t virtual_address, uint64_t physical_address,
                 uint64_t flags);
int vmm_unmap_page(uint64_t virtual_address, uint64_t *physical_address);
int vmm_translate(uint64_t virtual_address, uint64_t *physical_address);
uint64_t vmm_map_physical(uint64_t physical_address);
uint64_t vmm_map_mmio(uint64_t physical_address);

#endif
