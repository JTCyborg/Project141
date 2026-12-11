#include "pmm.h"

#define PMM_PAGE_COUNT (PMM_MAX_PHYS / PMM_PAGE_SIZE)
#define PMM_STATE_BYTES (PMM_PAGE_COUNT / 4ULL)

enum page_state {
    PAGE_RESERVED = 0,
    PAGE_FREE = 1,
    PAGE_ALLOCATED = 2
};

/* Two bits per 4 KiB frame: reserved, free or allocated. */
static uint8_t page_states[PMM_STATE_BYTES];
static uint64_t managed_page_count;
static uint64_t free_page_count;
static uint64_t allocation_hint;

static uint8_t page_state_get(uint64_t page) {
    uint64_t byte_index = page >> 2;
    uint32_t shift = (uint32_t)((page & 3ULL) * 2ULL);
    return (uint8_t)((page_states[byte_index] >> shift) & 3U);
}

static void page_state_set(uint64_t page, uint8_t state) {
    uint64_t byte_index = page >> 2;
    uint32_t shift = (uint32_t)((page & 3ULL) * 2ULL);
    uint8_t mask = (uint8_t)(3U << shift);
    page_states[byte_index] =
        (uint8_t)((page_states[byte_index] & (uint8_t)~mask) |
                  (uint8_t)((state & 3U) << shift));
}

int pmm_init(const struct limine_memmap_response *memory_map) {
    if (memory_map == 0 || memory_map->entries == 0 ||
        memory_map->entry_count == 0) return -1;

    for (uint64_t i = 0; i < PMM_STATE_BYTES; ++i)
        page_states[i] = 0;

    managed_page_count = 0;
    free_page_count = 0;
    allocation_hint = 0;

    for (uint64_t i = 0; i < memory_map->entry_count; ++i) {
        const struct limine_memmap_entry *entry = memory_map->entries[i];
        if (entry == 0 || entry->type != LIMINE_MEMMAP_USABLE ||
            entry->length == 0 ||
            entry->base > UINT64_MAX - entry->length ||
            entry->base > UINT64_MAX - (PMM_PAGE_SIZE - 1ULL)) {
            continue;
        }

        uint64_t start = (entry->base + PMM_PAGE_SIZE - 1ULL) &
                         ~(PMM_PAGE_SIZE - 1ULL);
        uint64_t end = entry->base + entry->length;
        end &= ~(PMM_PAGE_SIZE - 1ULL);

        /* Keep the first MiB unavailable for firmware and legacy structures. */
        if (start < 0x100000ULL) start = 0x100000ULL;
        if (end > PMM_MAX_PHYS) end = PMM_MAX_PHYS;
        if (start >= end) continue;

        for (uint64_t address = start; address < end;
             address += PMM_PAGE_SIZE) {
            uint64_t page = address / PMM_PAGE_SIZE;
            if (page_state_get(page) == PAGE_RESERVED) {
                page_state_set(page, PAGE_FREE);
                ++managed_page_count;
                ++free_page_count;
            }
        }
    }

    return free_page_count != 0 ? 0 : -1;
}

uint64_t pmm_alloc_page(void) {
    for (uint64_t scanned = 0; scanned < PMM_PAGE_COUNT; ++scanned) {
        uint64_t page = allocation_hint + scanned;
        if (page >= PMM_PAGE_COUNT) page -= PMM_PAGE_COUNT;

        if (page_state_get(page) == PAGE_FREE) {
            page_state_set(page, PAGE_ALLOCATED);
            --free_page_count;
            allocation_hint = page + 1ULL;
            if (allocation_hint >= PMM_PAGE_COUNT) allocation_hint = 0;
            return page * PMM_PAGE_SIZE;
        }
    }
    return 0;
}

int pmm_free_page(uint64_t physical_address) {
    if ((physical_address & (PMM_PAGE_SIZE - 1ULL)) != 0 ||
        physical_address >= PMM_MAX_PHYS) return 0;

    uint64_t page = physical_address / PMM_PAGE_SIZE;
    if (page_state_get(page) != PAGE_ALLOCATED) return 0;

    page_state_set(page, PAGE_FREE);
    ++free_page_count;
    if (page < allocation_hint) allocation_hint = page;
    return 1;
}

uint64_t pmm_alloc_contiguous_pages(uint64_t count,
                                    uint64_t max_physical_exclusive) {
    if (count == 0 || max_physical_exclusive < PMM_PAGE_SIZE) return 0;

    uint64_t limit = max_physical_exclusive / PMM_PAGE_SIZE;
    if (limit > PMM_PAGE_COUNT) limit = PMM_PAGE_COUNT;
    if (count > limit) return 0;

    uint64_t start_hint = allocation_hint < limit ? allocation_hint : 0;
    for (uint32_t pass = 0; pass < 2; ++pass) {
        uint64_t begin = pass == 0 ? start_hint : 0;
        uint64_t end = pass == 0 ? limit : start_hint;
        if (end < count || begin > end - count) continue;

        uint64_t page = begin;
        while (page <= end - count) {
            uint64_t run = 0;
            while (run < count &&
                   page_state_get(page + run) == PAGE_FREE) ++run;
            if (run == count) {
                for (uint64_t i = 0; i < count; ++i)
                    page_state_set(page + i, PAGE_ALLOCATED);
                free_page_count -= count;
                allocation_hint = page + count;
                if (allocation_hint >= PMM_PAGE_COUNT) allocation_hint = 0;
                return page * PMM_PAGE_SIZE;
            }
            page += run + 1;
        }
    }
    return 0;
}

uint64_t pmm_alloc_page_below(uint64_t max_physical_exclusive) {
    return pmm_alloc_contiguous_pages(1, max_physical_exclusive);
}

uint64_t pmm_managed_pages(void) {
    return managed_page_count;
}

uint64_t pmm_free_pages(void) {
    return free_page_count;
}
