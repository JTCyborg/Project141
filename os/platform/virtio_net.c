#include "virtio_net.h"
#include "pmm.h"

#define PCI_CONFIG_ADDRESS 0x0cf8
#define PCI_CONFIG_DATA    0x0cfc
#define PCI_COMMAND_IO     0x0001u
#define PCI_COMMAND_MASTER 0x0004u
#define VIRTIO_VENDOR_ID   0x1af4u
#define VIRTIO_NET_DEVICE  0x1000u
#define VIRTIO_NET_F_MAC   (1u << 5)
#define VIRTIO_STATUS_ACK      0x01u
#define VIRTIO_STATUS_DRIVER   0x02u
#define VIRTIO_STATUS_DRIVER_OK 0x04u
#define VIRTIO_STATUS_FAILED   0x80u
#define VIRTIO_DMA_LIMIT       0x100000000ULL
#define VIRTIO_QUEUE_LIMIT     256u
#define VIRTIO_RX_BUFFER_SIZE  2048u
#define VIRTQ_DESC_F_WRITE     2u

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

static struct virtio_net_info net_info;
static struct virtqueue rx_queue;
static struct virtqueue tx_queue;
static uint64_t rx_buffer_physical[VIRTIO_QUEUE_LIMIT];
static uint64_t tx_buffer_physical[VIRTIO_QUEUE_LIMIT];
static uint16_t rx_last_used;
static uint16_t tx_last_used;
static uint16_t tx_next_descriptor;
static uint64_t hhdm_base;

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

static void memory_zero(volatile uint8_t *memory, uint64_t length) {
    for (uint64_t i = 0; i < length; ++i) memory[i] = 0;
}

static uint64_t align_up(uint64_t value, uint64_t alignment) {
    return (value + alignment - 1ULL) & ~(alignment - 1ULL);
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

static void set_failed(uint16_t io_base) {
    if (io_base != 0)
        outb((uint16_t)(io_base + 18u), VIRTIO_STATUS_FAILED);
}

static int queue_initialize(uint16_t io_base, uint16_t queue_index,
                            struct virtqueue *queue, int receive_queue) {
    outw((uint16_t)(io_base + 14u), queue_index);
    uint16_t queue_size = inw((uint16_t)(io_base + 12u));
    if (queue_size == 0 || queue_size > VIRTIO_QUEUE_LIMIT ||
        (queue_size & (uint16_t)(queue_size - 1u)) != 0) return -1;

    uint64_t descriptor_bytes = (uint64_t)queue_size * sizeof(struct virtq_desc);
    uint64_t available_offset = descriptor_bytes;
    uint64_t available_bytes = 4ULL + (uint64_t)queue_size * 2ULL + 2ULL;
    uint64_t used_offset = align_up(available_offset + available_bytes,
                                    PMM_PAGE_SIZE);
    uint64_t used_bytes = 4ULL +
        (uint64_t)queue_size * sizeof(struct virtq_used_element) + 2ULL;
    uint64_t total_bytes = used_offset + used_bytes;
    uint64_t page_count = (total_bytes + PMM_PAGE_SIZE - 1ULL) /
                          PMM_PAGE_SIZE;

    uint64_t physical = pmm_alloc_contiguous_pages(page_count,
                                                    VIRTIO_DMA_LIMIT);
    if (physical == 0 || (physical >> 12) > 0xffffffffULL) return -2;

    volatile uint8_t *memory =
        (volatile uint8_t *)(uintptr_t)(hhdm_base + physical);
    memory_zero(memory, page_count * PMM_PAGE_SIZE);

    queue->physical = physical;
    queue->size = queue_size;
    queue->descriptors = (struct virtq_desc *)(uintptr_t)memory;
    queue->available_flags =
        (volatile uint16_t *)(uintptr_t)(memory + available_offset);
    queue->available_index = queue->available_flags + 1;
    queue->available_ring = queue->available_flags + 2;
    queue->used_flags =
        (volatile uint16_t *)(uintptr_t)(memory + used_offset);
    queue->used_index = queue->used_flags + 1;
    queue->used_ring =
        (volatile struct virtq_used_element *)(uintptr_t)(queue->used_flags + 2);

    if (receive_queue) {
        for (uint16_t i = 0; i < queue_size; ++i) {
            uint64_t buffer = pmm_alloc_page_below(VIRTIO_DMA_LIMIT);
            if (buffer == 0) return -3;
            rx_buffer_physical[i] = buffer;
            queue->descriptors[i].address = buffer;
            queue->descriptors[i].length = VIRTIO_RX_BUFFER_SIZE;
            queue->descriptors[i].flags = VIRTQ_DESC_F_WRITE;
            queue->descriptors[i].next = 0;
            queue->available_ring[i] = i;
        }
        __asm__ volatile ("" : : : "memory");
        *queue->available_index = queue_size;
    } else {
        for (uint16_t i = 0; i < queue_size; ++i) {
            uint64_t buffer = pmm_alloc_page_below(VIRTIO_DMA_LIMIT);
            if (buffer == 0) return -4;
            tx_buffer_physical[i] = buffer;
            queue->descriptors[i].address = buffer;
            queue->descriptors[i].length = 0;
            queue->descriptors[i].flags = 0;
            queue->descriptors[i].next = 0;
        }
    }

    /* Legacy virtio uses a page-aligned queue PFN, not a 64-bit address. */
    outl((uint16_t)(io_base + 8u), (uint32_t)(physical >> 12));
    return 0;
}

int virtio_net_init(const struct pci_device_info *device,
                    uint64_t hhdm_offset) {
    net_info = (struct virtio_net_info){0};
    rx_queue = (struct virtqueue){0};
    tx_queue = (struct virtqueue){0};
    for (uint32_t i = 0; i < VIRTIO_QUEUE_LIMIT; ++i) {
        rx_buffer_physical[i] = 0;
        tx_buffer_physical[i] = 0;
    }
    rx_last_used = 0;
    tx_last_used = 0;
    tx_next_descriptor = 0;

    if (device == 0 || device->vendor_id != VIRTIO_VENDOR_ID ||
        device->device_id != VIRTIO_NET_DEVICE) return -1;
    if (hhdm_offset == 0) return -2;
    hhdm_base = hhdm_offset;

    /* QEMU transitional PCI function: legacy I/O BAR transport. */
    uint32_t bar0 = pci_read32(device, 0x10);
    if ((bar0 & 1u) == 0) return -3;
    uint32_t port = bar0 & ~3u;
    if (port == 0 || port > 0xffe0u) return -4;
    uint16_t io_base = (uint16_t)port;

    uint16_t command = (uint16_t)pci_read32(device, 0x04);
    command |= PCI_COMMAND_IO | PCI_COMMAND_MASTER;
    pci_write32(device, 0x04, command);
    net_info.io_base = io_base;

    outb((uint16_t)(io_base + 18u), 0);
    if (inb((uint16_t)(io_base + 18u)) != 0) {
        set_failed(io_base);
        return -5;
    }
    outb((uint16_t)(io_base + 18u), VIRTIO_STATUS_ACK);
    outb((uint16_t)(io_base + 18u),
         VIRTIO_STATUS_ACK | VIRTIO_STATUS_DRIVER);

    uint32_t host_features = inl(io_base);
    net_info.host_features = host_features;
    if ((host_features & VIRTIO_NET_F_MAC) == 0) {
        set_failed(io_base);
        return -6;
    }
    outl((uint16_t)(io_base + 4u), VIRTIO_NET_F_MAC);

    for (uint32_t i = 0; i < 6; ++i)
        net_info.mac[i] = inb((uint16_t)(io_base + 20u + i));
    net_info.mac_available = 1;

    int result = queue_initialize(io_base, 0, &rx_queue, 1);
    if (result != 0) {
        set_failed(io_base);
        return -10 + result;
    }
    result = queue_initialize(io_base, 1, &tx_queue, 0);
    if (result != 0) {
        set_failed(io_base);
        return -20 + result;
    }

    net_info.rx_queue_size = rx_queue.size;
    net_info.tx_queue_size = tx_queue.size;

    __asm__ volatile ("" : : : "memory");
    outb((uint16_t)(io_base + 18u),
         VIRTIO_STATUS_ACK | VIRTIO_STATUS_DRIVER |
         VIRTIO_STATUS_DRIVER_OK);
    /* Make the initially populated RX ring visible to the device. */
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    outw((uint16_t)(io_base + 16u), 0);

    net_info.driver_present = 1;
    net_info.queues_ready = 1;
    return 0;
}

const struct virtio_net_info *virtio_net_get_info(void) {
    return &net_info;
}


#define VIRTIO_NET_HEADER_SIZE 10u
#define VIRTIO_TX_TIMEOUT      10000000u

static void copy_to_volatile(volatile uint8_t *destination,
                             const uint8_t *source, uint32_t length) {
    for (uint32_t i = 0; i < length; ++i) destination[i] = source[i];
}

static void copy_from_volatile(uint8_t *destination,
                               const volatile uint8_t *source,
                               uint32_t length) {
    for (uint32_t i = 0; i < length; ++i) destination[i] = source[i];
}

/*
 * Return one Ethernet frame from the RX used ring.
 * The legacy virtio-net header is stripped before copying to the caller.
 * Returns frame length, 0 when no frame is ready, or a negative error.
 */
int virtio_net_receive(uint8_t *buffer, uint16_t capacity) {
    if (!net_info.queues_ready || buffer == 0 || capacity == 0) return -1;

    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    uint16_t device_used = *rx_queue.used_index;
    if (rx_last_used == device_used) return 0;

    volatile struct virtq_used_element *element =
        &rx_queue.used_ring[rx_last_used % rx_queue.size];
    uint32_t descriptor_id = element->id;
    uint32_t received_length = element->length;
    ++rx_last_used;

    if (descriptor_id >= rx_queue.size) return -2;

    uint32_t frame_length = received_length >= VIRTIO_NET_HEADER_SIZE
        ? received_length - VIRTIO_NET_HEADER_SIZE : 0;
    uint32_t copy_length = frame_length < capacity ? frame_length : capacity;

    if (copy_length != 0) {
        volatile uint8_t *source =
            (volatile uint8_t *)(uintptr_t)
                (hhdm_base + rx_buffer_physical[descriptor_id] +
                 VIRTIO_NET_HEADER_SIZE);
        copy_from_volatile(buffer, source, copy_length);
    }

    /* Recycle the descriptor even when the caller's buffer was too small. */
    rx_queue.descriptors[descriptor_id].length = VIRTIO_RX_BUFFER_SIZE;
    rx_queue.descriptors[descriptor_id].flags = VIRTQ_DESC_F_WRITE;
    uint16_t available = *rx_queue.available_index;
    rx_queue.available_ring[available % rx_queue.size] =
        (uint16_t)descriptor_id;
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    *rx_queue.available_index = (uint16_t)(available + 1u);
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    outw((uint16_t)(net_info.io_base + 16u), 0);

    if (frame_length == 0) return -3;
    if (frame_length > capacity) return -4;
    return (int)frame_length;
}

/*
 * Send one Ethernet frame using a synchronous legacy virtio TX submission.
 * The caller owns the source buffer; its contents are copied into DMA memory.
 */
int virtio_net_send(const uint8_t *frame, uint16_t length) {
    if (!net_info.queues_ready || frame == 0 ||
        length < 14u || length > 1514u) return -1;

    uint16_t descriptor_id = tx_next_descriptor;
    tx_next_descriptor = (uint16_t)((tx_next_descriptor + 1u) %
                                    tx_queue.size);

    volatile uint8_t *destination =
        (volatile uint8_t *)(uintptr_t)
            (hhdm_base + tx_buffer_physical[descriptor_id]);
    for (uint32_t i = 0; i < VIRTIO_NET_HEADER_SIZE; ++i)
        destination[i] = 0;
    copy_to_volatile(destination + VIRTIO_NET_HEADER_SIZE,
                     frame, length);

    tx_queue.descriptors[descriptor_id].address =
        tx_buffer_physical[descriptor_id];
    tx_queue.descriptors[descriptor_id].length =
        (uint32_t)VIRTIO_NET_HEADER_SIZE + length;
    tx_queue.descriptors[descriptor_id].flags = 0;
    tx_queue.descriptors[descriptor_id].next = 0;

    uint16_t available = *tx_queue.available_index;
    tx_queue.available_ring[available % tx_queue.size] = descriptor_id;
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    *tx_queue.available_index = (uint16_t)(available + 1u);
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    outw((uint16_t)(net_info.io_base + 16u), 1);

    for (uint32_t spin = 0; spin < VIRTIO_TX_TIMEOUT; ++spin) {
        __atomic_thread_fence(__ATOMIC_SEQ_CST);
        if (*tx_queue.used_index != tx_last_used) {
            volatile struct virtq_used_element *element =
                &tx_queue.used_ring[tx_last_used % tx_queue.size];
            uint32_t completed_id = element->id;
            ++tx_last_used;
            return completed_id == descriptor_id ? (int)length : -2;
        }
        __asm__ volatile ("pause");
    }
    return -3;
}
