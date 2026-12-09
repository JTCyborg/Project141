#include "heap.h"
#include "pmm.h"
#include "vmm.h"

#define HEAP_ALIGNMENT 16ULL
#define HEAP_INITIAL_PAGES 16ULL
#define HEAP_GROWTH_PAGES 16ULL
#define HEAP_MAGIC 0x5031343148454150ULL

struct heap_block {
    uint64_t size;
    uint64_t magic;
    struct heap_block *previous;
    struct heap_block *next;
    uint64_t is_free;
};

#define HEAP_HEADER_SIZE \
    ((sizeof(struct heap_block) + HEAP_ALIGNMENT - 1ULL) & ~(HEAP_ALIGNMENT - 1ULL))

static uint64_t heap_base;
static uint64_t heap_end;
static struct heap_block *heap_first;
static struct heap_block *heap_last;
static int heap_ready;

static uint64_t align_up(uint64_t value, uint64_t alignment) {
    if (value > UINT64_MAX - (alignment - 1ULL)) return 0;
    return (value + alignment - 1ULL) & ~(alignment - 1ULL);
}

static int heap_grow(uint64_t minimum_payload) {
    if (!heap_ready || minimum_payload > UINT64_MAX - HEAP_HEADER_SIZE)
        return 0;

    uint64_t required = minimum_payload + HEAP_HEADER_SIZE;
    uint64_t growth = HEAP_GROWTH_PAGES * VMM_PAGE_SIZE;
    if (growth < required) growth = required;
    growth = align_up(growth, VMM_PAGE_SIZE);
    if (growth == 0 || heap_end < heap_base ||
        heap_end - heap_base > HEAP_MAX_BYTES ||
        growth > HEAP_MAX_BYTES - (heap_end - heap_base)) return 0;

    uint64_t mapped = 0;
    for (; mapped < growth; mapped += VMM_PAGE_SIZE) {
        uint64_t physical = pmm_alloc_page();
        if (physical == 0 ||
            !vmm_map_page(heap_end + mapped, physical, VMM_PAGE_WRITABLE)) {
            if (physical != 0) (void)pmm_free_page(physical);
            for (uint64_t rollback = 0; rollback < mapped;
                 rollback += VMM_PAGE_SIZE) {
                uint64_t old_physical = 0;
                if (vmm_unmap_page(heap_end + rollback, &old_physical))
                    (void)pmm_free_page(old_physical);
            }
            return 0;
        }
        volatile uint8_t *page =
            (volatile uint8_t *)(uintptr_t)(heap_end + mapped);
        for (uint64_t i = 0; i < VMM_PAGE_SIZE; ++i) page[i] = 0;
    }

    if (heap_last != 0 && heap_last->is_free) {
        heap_last->size += growth;
    } else {
        struct heap_block *block = (struct heap_block *)(uintptr_t)heap_end;
        block->size = growth - HEAP_HEADER_SIZE;
        block->magic = HEAP_MAGIC;
        block->previous = heap_last;
        block->next = 0;
        block->is_free = 1;
        if (heap_last != 0) heap_last->next = block;
        else heap_first = block;
        heap_last = block;
    }
    heap_end += growth;
    return 1;
}

int heap_init(void) {
    if (heap_ready || vmm_virtual_base() == 0) return -1;

    heap_base = vmm_virtual_base() + 0x100000ULL;
    heap_end = heap_base;
    heap_first = 0;
    heap_last = 0;
    heap_ready = 1;

    if (!heap_grow(HEAP_INITIAL_PAGES * VMM_PAGE_SIZE - HEAP_HEADER_SIZE)) {
        heap_ready = 0;
        return -1;
    }
    return 0;
}

void *kmalloc(uint64_t size) {
    if (!heap_ready || size == 0) return 0;
    uint64_t wanted = align_up(size, HEAP_ALIGNMENT);
    if (wanted == 0) return 0;

    for (;;) {
        struct heap_block *block = heap_first;
        while (block != 0) {
            if (block->magic != HEAP_MAGIC) return 0;
            if (block->is_free && block->size >= wanted) break;
            block = block->next;
        }

        if (block == 0) {
            if (!heap_grow(wanted)) return 0;
            continue;
        }

        uint64_t remainder = block->size - wanted;
        if (remainder >= HEAP_HEADER_SIZE + HEAP_ALIGNMENT) {
            struct heap_block *split =
                (struct heap_block *)((uint8_t *)block +
                                      HEAP_HEADER_SIZE + wanted);
            split->size = remainder - HEAP_HEADER_SIZE;
            split->magic = HEAP_MAGIC;
            split->previous = block;
            split->next = block->next;
            split->is_free = 1;
            if (split->next != 0) split->next->previous = split;
            else heap_last = split;
            block->next = split;
            block->size = wanted;
        }

        block->is_free = 0;
        return (uint8_t *)block + HEAP_HEADER_SIZE;
    }
}

static void merge_with_next(struct heap_block *block) {
    struct heap_block *next = block->next;
    if (next == 0 || !next->is_free) return;

    block->size += HEAP_HEADER_SIZE + next->size;
    block->next = next->next;
    if (block->next != 0) block->next->previous = block;
    else heap_last = block;
    next->magic = 0;
    next->previous = 0;
    next->next = 0;
}

int kfree(void *pointer) {
    if (!heap_ready || pointer == 0) return 0;

    uint64_t address = (uint64_t)(uintptr_t)pointer;
    if ((address & (HEAP_ALIGNMENT - 1ULL)) != 0 ||
        address < heap_base + HEAP_HEADER_SIZE ||
        address >= heap_end) return 0;

    struct heap_block *block =
        (struct heap_block *)(uintptr_t)(address - HEAP_HEADER_SIZE);
    if (block->magic != HEAP_MAGIC || block->is_free == 1) return 0;
    if (block->is_free != 0) return 0;

    block->is_free = 1;
    merge_with_next(block);
    if (block->previous != 0 && block->previous->is_free) {
        block = block->previous;
        merge_with_next(block);
    }
    return 1;
}

uint64_t heap_total_bytes(void) {
    return heap_ready ? heap_end - heap_base : 0;
}

uint64_t heap_free_bytes(void) {
    uint64_t total = 0;
    if (!heap_ready) return 0;
    for (struct heap_block *block = heap_first; block != 0;
         block = block->next) {
        if (block->magic != HEAP_MAGIC) return 0;
        if (block->is_free) total += block->size;
    }
    return total;
}
