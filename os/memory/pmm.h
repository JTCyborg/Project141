#ifndef PROJECT141_PMM_H
#define PROJECT141_PMM_H

#include <stdint.h>
#include "limine.h"

#define PMM_PAGE_SIZE 4096ULL
#define PMM_MAX_PHYS  0x1000000000ULL /* 64 GiB physical address ceiling */

int pmm_init(const struct limine_memmap_response *memory_map);
uint64_t pmm_alloc_page(void);
uint64_t pmm_alloc_page_below(uint64_t max_physical_exclusive);
uint64_t pmm_alloc_contiguous_pages(uint64_t count,
                                    uint64_t max_physical_exclusive);
int pmm_free_page(uint64_t physical_address);
uint64_t pmm_managed_pages(void);
uint64_t pmm_free_pages(void);

#endif
