#include "virtio_blk.h"
#include "pmm.h"

#define PCI_CONFIG_ADDRESS 0x0cf8
#define PCI_CONFIG_DATA    0x0cfc
#define PCI_COMMAND_IO     0x0001u
#define PCI_COMMAND_MASTER 0x0004u
#define VIRTIO_VENDOR_ID   0x1af4u
#define VIRTIO_BLK_LEGACY  0x1001u
#define VIRTIO_STATUS_ACK      0x01u
#define VIRTIO_STATUS_DRIVER   0x02u
#define VIRTIO_STATUS_DRIVER_OK 0x04u
#define VIRTIO_STATUS_FAILED   0x80u
#define VIRTIO_DMA_LIMIT       0x100000000ULL
#define VIRTQ_DESC_F_NEXT      1u
#define VIRTQ_DESC_F_WRITE     2u
#define VIRTIO_BLK_SECTOR_SIZE 512u
#define VIRTIO_BLK_T_IN        0u
#define VIRTIO_BLK_S_OK         0u
#define VIRTIO_BLK_TIMEOUT      20000000u

struct virtq_desc {
    uint64_t address;
    uint32_t length;
    uint16_t flags;
    uint16_t next;
} __attribute__((packed));

struct virtq_used_element {
    uint32_t id;
    uint32_t length;
} __attribute__((packed));

struct virtio_blk_request {
    uint32_t type;
    uint32_t reserved;
    uint64_t sector;
} __attribute__((packed));

struct virtqueue {
    uint64_t physical;
    uint16_t size;
    struct virtq_desc *descriptors;
    volatile uint16_t *available_flags;
    volatile uint16_t *available_index;
    volatile uint16_t *available_ring;
    volatile uint16_t *used_flags;
    volatile uint16_t *used_index;
    volatile struct virtq_used_element *used_ring;
};

static struct virtio_blk_info block_info;
static struct virtqueue request_queue;
static uint64_t request_page_physical;
static uint64_t hhdm_base;
static uint16_t last_used_index;

static inline void outb(uint16_t port, uint8_t value) {
    __asm__ volatile ("outb %0, %1" : : "a"(value), "Nd"(port));
}
static inline uint8_t inb(uint16_t port) {
    uint8_t value;
    __asm__ volatile ("inb %1, %0" : "=a"(value) : "Nd"(port));
    return value;
}
static inline void outw(uint16_t port, uint16_t value) {
    __asm__ volatile ("outw %0, %1" : : "a"(value), "Nd"(port));
}
static inline uint16_t inw(uint16_t port) {
    uint16_t value;
    __asm__ volatile ("inw %1, %0" : "=a"(value) : "Nd"(port));
    return value;
}
static inline void outl(uint16_t port, uint32_t value) {
    __asm__ volatile ("outl %0, %1" : : "a"(value), "Nd"(port));
}
static inline uint32_t inl(uint16_t port) {
    uint32_t value;
    __asm__ volatile ("inl %1, %0" : "=a"(value) : "Nd"(port));
    return value;
}

static uint32_t pci_read32(const struct pci_device_info *device,
                           uint8_t offset) {
    uint32_t address = 0x80000000u |
        ((uint32_t)device->bus << 16) |
        ((uint32_t)device->device << 11) |
        ((uint32_t)device->function << 8) |
        ((uint32_t)offset & 0xfcu);
    outl(PCI_CONFIG_ADDRESS, address);
    return inl(PCI_CONFIG_DATA);
}
static void pci_write32(const struct pci_device_info *device,
                        uint8_t offset, uint32_t value) {
    uint32_t address = 0x80000000u |
        ((uint32_t)device->bus << 16) |
        ((uint32_t)device->device << 11) |
        ((uint32_t)device->function << 8) |
        ((uint32_t)offset & 0xfcu);
    outl(PCI_CONFIG_ADDRESS, address);
    outl(PCI_CONFIG_DATA, value);
}
static void zero_volatile(volatile uint8_t *p, uint64_t n) {
    for (uint64_t i = 0; i < n; ++i) p[i] = 0;
}
static uint64_t align_up(uint64_t value, uint64_t alignment) {
    return (value + alignment - 1ULL) & ~(alignment - 1ULL);
}
static void fail_device(uint16_t io_base) {
    if (io_base != 0) outb((uint16_t)(io_base + 18u), VIRTIO_STATUS_FAILED);
}

int virtio_blk_init(const struct pci_device_info *device,
                    uint64_t hhdm_offset) {
    block_info = (struct virtio_blk_info){0};
    request_queue = (struct virtqueue){0};
    request_page_physical = 0;
    last_used_index = 0;
    if (device == 0 || device->vendor_id != VIRTIO_VENDOR_ID ||
        device->device_id != VIRTIO_BLK_LEGACY) return -1;
    if (hhdm_offset == 0) return -2;
    hhdm_base = hhdm_offset;

    uint32_t bar0 = pci_read32(device, 0x10);
    if ((bar0 & 1u) == 0) return -3;
    uint32_t port = bar0 & ~3u;
    if (port == 0 || port > 0xffe0u) return -4;
    uint16_t io_base = (uint16_t)port;

    uint16_t command = (uint16_t)pci_read32(device, 0x04);
    command |= PCI_COMMAND_IO | PCI_COMMAND_MASTER;
    pci_write32(device, 0x04, command);
    block_info.io_base = io_base;

    outb((uint16_t)(io_base + 18u), 0);
    if (inb((uint16_t)(io_base + 18u)) != 0) return -5;
    outb((uint16_t)(io_base + 18u), VIRTIO_STATUS_ACK);
    outb((uint16_t)(io_base + 18u),
         VIRTIO_STATUS_ACK | VIRTIO_STATUS_DRIVER);
    /* No optional features are negotiated: the driver uses only the
       baseline 512-byte sector read request and legacy queue transport. */
    outl((uint16_t)(io_base + 4u), 0);

    uint16_t queue_size = inw((uint16_t)(io_base + 12u));
    if (queue_size < 3u || (queue_size & (queue_size - 1u)) != 0) {
        fail_device(io_base);
        return -6;
    }
    uint64_t desc_bytes = (uint64_t)queue_size * sizeof(struct virtq_desc);
    uint64_t avail_offset = desc_bytes;
    uint64_t avail_bytes = 4ULL + (uint64_t)queue_size * 2ULL + 2ULL;
    uint64_t used_offset = align_up(avail_offset + avail_bytes, PMM_PAGE_SIZE);
    uint64_t used_bytes = 4ULL +
        (uint64_t)queue_size * sizeof(struct virtq_used_element) + 2ULL;
    uint64_t total = used_offset + used_bytes;
    uint64_t pages = (total + PMM_PAGE_SIZE - 1ULL) / PMM_PAGE_SIZE;
    uint64_t queue_phys = pmm_alloc_contiguous_pages(pages, VIRTIO_DMA_LIMIT);
    request_page_physical = pmm_alloc_page_below(VIRTIO_DMA_LIMIT);
    if (queue_phys == 0 || request_page_physical == 0 ||
        (queue_phys >> 12) > 0xffffffffULL) {
        fail_device(io_base);
        return -7;
    }

    volatile uint8_t *queue_mem =
        (volatile uint8_t *)(uintptr_t)(hhdm_base + queue_phys);
    zero_volatile(queue_mem, pages * PMM_PAGE_SIZE);
    request_queue.physical = queue_phys;
    request_queue.size = queue_size;
    request_queue.descriptors = (struct virtq_desc *)(uintptr_t)queue_mem;
    request_queue.available_flags =
        (volatile uint16_t *)(uintptr_t)(queue_mem + avail_offset);
    request_queue.available_index = request_queue.available_flags + 1;
    request_queue.available_ring = request_queue.available_flags + 2;
    request_queue.used_flags =
        (volatile uint16_t *)(uintptr_t)(queue_mem + used_offset);
    request_queue.used_index = request_queue.used_flags + 1;
    request_queue.used_ring =
        (volatile struct virtq_used_element *)(uintptr_t)
            (request_queue.used_flags + 2);

    volatile uint8_t *request_mem =
        (volatile uint8_t *)(uintptr_t)(hhdm_base + request_page_physical);
    zero_volatile(request_mem, PMM_PAGE_SIZE);
    /* Three descriptors: request header, writable sector data, status byte. */
    request_queue.descriptors[0] = (struct virtq_desc) {
        .address = request_page_physical,
        .length = sizeof(struct virtio_blk_request),
        .flags = VIRTQ_DESC_F_NEXT,
        .next = 1
    };
    request_queue.descriptors[1] = (struct virtq_desc) {
        .address = request_page_physical + 16u,
        .length = VIRTIO_BLK_SECTOR_SIZE,
        .flags = VIRTQ_DESC_F_NEXT | VIRTQ_DESC_F_WRITE,
        .next = 2
    };
    request_queue.descriptors[2] = (struct virtq_desc) {
        .address = request_page_physical + 16u +
                   VIRTIO_BLK_SECTOR_SIZE,
        .length = 1,
        .flags = VIRTQ_DESC_F_WRITE,
        .next = 0
    };

    outw((uint16_t)(io_base + 14u), 0);
    outl((uint16_t)(io_base + 8u), (uint32_t)(queue_phys >> 12));
    block_info.queue_size = queue_size;
    block_info.capacity_sectors =
        (uint64_t)inl((uint16_t)(io_base + 20u)) |
        ((uint64_t)inl((uint16_t)(io_base + 24u)) << 32);
    if (block_info.capacity_sectors == 0) {
        fail_device(io_base);
        return -8;
    }

    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    outb((uint16_t)(io_base + 18u),
         VIRTIO_STATUS_ACK | VIRTIO_STATUS_DRIVER |
         VIRTIO_STATUS_DRIVER_OK);
    block_info.driver_present = 1;
    block_info.queue_ready = 1;
    return 0;
}

const struct virtio_blk_info *virtio_blk_get_info(void) {
    return &block_info;
}

int virtio_blk_read_sector(uint64_t lba, uint8_t *buffer) {
    if (!block_info.queue_ready || buffer == 0) return -1;
    if (lba >= block_info.capacity_sectors) return -2;

    volatile uint8_t *request_mem =
        (volatile uint8_t *)(uintptr_t)(hhdm_base + request_page_physical);
    struct virtio_blk_request *header =
        (struct virtio_blk_request *)(uintptr_t)request_mem;
    header->type = VIRTIO_BLK_T_IN;
    header->reserved = 0;
    header->sector = lba;
    request_mem[16u + VIRTIO_BLK_SECTOR_SIZE] = 0xffu;

    uint16_t available = *request_queue.available_index;
    request_queue.available_ring[available % request_queue.size] = 0;
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    *request_queue.available_index = (uint16_t)(available + 1u);
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    outw((uint16_t)(block_info.io_base + 16u), 0);

    uint16_t observed = last_used_index;
    for (uint32_t spin = 0; spin < VIRTIO_BLK_TIMEOUT; ++spin) {
        __atomic_thread_fence(__ATOMIC_SEQ_CST);
        observed = *request_queue.used_index;
        if (observed != last_used_index) break;
        __asm__ volatile ("pause");
    }
    if (observed == last_used_index) return -3;

    volatile struct virtq_used_element *used =
        &request_queue.used_ring[last_used_index % request_queue.size];
    ++last_used_index;
    if (used->id != 0) return -4;
    if (request_mem[16u + VIRTIO_BLK_SECTOR_SIZE] != VIRTIO_BLK_S_OK)
        return -5;

    volatile uint8_t *source = request_mem + 16u;
    for (uint32_t i = 0; i < VIRTIO_BLK_SECTOR_SIZE; ++i)
        buffer[i] = source[i];
    return 0;
}
