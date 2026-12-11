#include "vmm.h"
#include "pmm.h"

#define PAGE_PRESENT 0x001ULL
#define PAGE_WRITABLE 0x002ULL
#define PAGE_HUGE 0x080ULL
#define PAGE_ADDRESS_MASK 0x000ffffffffff000ULL
#define PAGE_INDEX_MASK 0x1ffULL
#define PAGE_OFFSET_MASK 0xfffULL

static uint64_t *current_pml4;
static uint64_t hhdm_base;
static uint16_t vmm_pml4_slot;
static uint64_t vmm_base;
static int vmm_ready;

static int is_canonical(uint64_t address) {
    uint64_t upper = address >> 48;
    return (address & (1ULL << 47)) ? upper == 0xffffULL : upper == 0;
}

static uint64_t *physical_to_hhdm(uint64_t physical_address) {
    if (physical_address > UINT64_MAX - hhdm_base) return 0;
    return (uint64_t *)(uintptr_t)(hhdm_base + physical_address);
}

static uint64_t read_cr3(void) {
    uint64_t value;
    __asm__ volatile ("mov %%cr3, %0" : "=r"(value));
    return value;
}

static void invalidate_page(uint64_t virtual_address) {
    __asm__ volatile ("invlpg (%0)" : : "r"((void *)(uintptr_t)virtual_address)
                      : "memory");
}

static uint64_t allocate_table(void) {
    uint64_t physical = pmm_alloc_page();
    if (physical == 0) return 0;

    uint64_t *table = physical_to_hhdm(physical);
    if (table == 0) {
        (void)pmm_free_page(physical);
        return 0;
    }

    for (uint32_t i = 0; i < 512; ++i) table[i] = 0;
    return physical;
}

int vmm_init(uint64_t hhdm_offset) {
    if (vmm_ready || !is_canonical(hhdm_offset)) return -1;

    hhdm_base = hhdm_offset;
    uint64_t root_physical = read_cr3() & PAGE_ADDRESS_MASK;
    current_pml4 = physical_to_hhdm(root_physical);
    if (current_pml4 == 0) return -1;

    /* Find an unused canonical high-half PML4 slot without disturbing Limine. */
    int found = 0;
    for (int slot = 510; slot >= 256; --slot) {
        if ((current_pml4[slot] & PAGE_PRESENT) == 0) {
            vmm_pml4_slot = (uint16_t)slot;
            vmm_base = 0xffff000000000000ULL |
                       ((uint64_t)(uint16_t)slot << 39);
            found = 1;
            break;
        }
    }
    if (!found) return -1;

    vmm_ready = 1;
    return 0;
}

uint64_t vmm_virtual_base(void) {
    return vmm_ready ? vmm_base : 0;
}

static int get_page_table(uint64_t *parent, uint64_t index,
                          int create, uint64_t **result) {
    uint64_t entry = parent[index];
    if ((entry & PAGE_PRESENT) == 0) {
        if (!create) return 0;
        uint64_t new_table = allocate_table();
        if (new_table == 0) return 0;
        parent[index] = new_table | PAGE_PRESENT | PAGE_WRITABLE;
        entry = parent[index];
    }
    if ((entry & PAGE_HUGE) != 0) return 0;

    uint64_t *table = physical_to_hhdm(entry & PAGE_ADDRESS_MASK);
    if (table == 0) return 0;
    *result = table;
    return 1;
}

int vmm_map_page(uint64_t virtual_address, uint64_t physical_address,
                 uint64_t flags) {
    if (!vmm_ready || !is_canonical(virtual_address) ||
        (virtual_address & PAGE_OFFSET_MASK) != 0 ||
        (physical_address & PAGE_OFFSET_MASK) != 0 ||
        physical_address >= PMM_MAX_PHYS ||
        ((virtual_address >> 39) & PAGE_INDEX_MASK) != vmm_pml4_slot ||
        (flags & ~VMM_PAGE_WRITABLE) != 0) return 0;

    uint64_t *pdpt;
    uint64_t *pd;
    uint64_t *pt;
    uint64_t pml4_index = (virtual_address >> 39) & PAGE_INDEX_MASK;
    uint64_t pdpt_index = (virtual_address >> 30) & PAGE_INDEX_MASK;
    uint64_t pd_index = (virtual_address >> 21) & PAGE_INDEX_MASK;
    uint64_t pt_index = (virtual_address >> 12) & PAGE_INDEX_MASK;

    if (!get_page_table(current_pml4, pml4_index, 1, &pdpt) ||
        !get_page_table(pdpt, pdpt_index, 1, &pd) ||
        !get_page_table(pd, pd_index, 1, &pt) ||
        (pt[pt_index] & PAGE_PRESENT) != 0) return 0;

    pt[pt_index] = physical_address | PAGE_PRESENT | (flags & PAGE_WRITABLE);
    invalidate_page(virtual_address);
    return 1;
}

int vmm_unmap_page(uint64_t virtual_address, uint64_t *physical_address) {
    if (!vmm_ready || !is_canonical(virtual_address) ||
        (virtual_address & PAGE_OFFSET_MASK) != 0 ||
        ((virtual_address >> 39) & PAGE_INDEX_MASK) != vmm_pml4_slot) return 0;

    uint64_t *pdpt;
    uint64_t *pd;
    uint64_t *pt;
    uint64_t pml4_index = (virtual_address >> 39) & PAGE_INDEX_MASK;
    uint64_t pdpt_index = (virtual_address >> 30) & PAGE_INDEX_MASK;
    uint64_t pd_index = (virtual_address >> 21) & PAGE_INDEX_MASK;
    uint64_t pt_index = (virtual_address >> 12) & PAGE_INDEX_MASK;

    if (!get_page_table(current_pml4, pml4_index, 0, &pdpt) ||
        !get_page_table(pdpt, pdpt_index, 0, &pd) ||
        !get_page_table(pd, pd_index, 0, &pt) ||
        (pt[pt_index] & PAGE_PRESENT) == 0) return 0;

    uint64_t old_entry = pt[pt_index];
    pt[pt_index] = 0;
    invalidate_page(virtual_address);
    if (physical_address != 0)
        *physical_address = old_entry & PAGE_ADDRESS_MASK;
    return 1;
}

/*
 * Map firmware-owned physical memory (for example ACPI tables below 1 MiB)
 * into a dedicated part of the VMM window. The Limine HHDM is not guaranteed
 * to include reserved firmware ranges.
 */
uint64_t vmm_map_physical(uint64_t physical_address) {
    if (!vmm_ready || physical_address >= PMM_MAX_PHYS) return 0;

    uint64_t page_physical = physical_address & ~PAGE_OFFSET_MASK;
    uint64_t page_offset = physical_address & PAGE_OFFSET_MASK;
    uint64_t virtual_page = vmm_base + 0x10000000ULL + page_physical;
    uint64_t existing_physical = 0;

    if (vmm_translate(virtual_page, &existing_physical)) {
        if (existing_physical != page_physical) return 0;
    } else if (!vmm_map_page(virtual_page, page_physical, 0)) {
        return 0;
    }

    return virtual_page + page_offset;
}

/*
 * Map device MMIO into a separate writable window. Firmware table mappings
 * remain read-only through vmm_map_physical().
 */
uint64_t vmm_map_mmio(uint64_t physical_address) {
    if (!vmm_ready || physical_address >= PMM_MAX_PHYS) return 0;

    uint64_t page_physical = physical_address & ~PAGE_OFFSET_MASK;
    uint64_t page_offset = physical_address & PAGE_OFFSET_MASK;
    uint64_t virtual_page = vmm_base + 0x20000000ULL + page_physical;
    uint64_t existing_physical = 0;

    if (vmm_translate(virtual_page, &existing_physical)) {
        if (existing_physical != page_physical) return 0;
    } else if (!vmm_map_page(virtual_page, page_physical,
                             VMM_PAGE_WRITABLE)) {
        return 0;
    }

    return virtual_page + page_offset;
}

int vmm_translate(uint64_t virtual_address, uint64_t *physical_address) {
    if (!vmm_ready || physical_address == 0 ||
        !is_canonical(virtual_address) ||
        ((virtual_address >> 39) & PAGE_INDEX_MASK) != vmm_pml4_slot) return 0;

    uint64_t *pdpt;
    uint64_t *pd;
    uint64_t *pt;
    uint64_t pml4_index = (virtual_address >> 39) & PAGE_INDEX_MASK;
    uint64_t pdpt_index = (virtual_address >> 30) & PAGE_INDEX_MASK;
    uint64_t pd_index = (virtual_address >> 21) & PAGE_INDEX_MASK;
    uint64_t pt_index = (virtual_address >> 12) & PAGE_INDEX_MASK;

    if (!get_page_table(current_pml4, pml4_index, 0, &pdpt) ||
        !get_page_table(pdpt, pdpt_index, 0, &pd) ||
        !get_page_table(pd, pd_index, 0, &pt) ||
        (pt[pt_index] & PAGE_PRESENT) == 0) return 0;

    *physical_address = (pt[pt_index] & PAGE_ADDRESS_MASK) |
                        (virtual_address & PAGE_OFFSET_MASK);
    return 1;
}
