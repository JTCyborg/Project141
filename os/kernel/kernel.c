#include <stdint.h>
#include "limine.h"

#define SERIAL_PORT 0x3f8

static inline void outb(uint16_t port, uint8_t value) {
    __asm__ volatile ("outb %0, %1" : : "a"(value), "Nd"(port));
}

static inline uint8_t inb(uint16_t port) {
    uint8_t value;
    __asm__ volatile ("inb %1, %0" : "=a"(value) : "Nd"(port));
    return value;
}

static void serial_init(void) {
    outb(SERIAL_PORT + 1, 0x00);
    outb(SERIAL_PORT + 3, 0x80);
    outb(SERIAL_PORT + 0, 0x01);
    outb(SERIAL_PORT + 1, 0x00);
    outb(SERIAL_PORT + 3, 0x03);
    outb(SERIAL_PORT + 2, 0xc7);
    outb(SERIAL_PORT + 4, 0x0b);
}

static void serial_putc(char c) {
    for (uint32_t spin = 0; spin < 1000000; ++spin) {
        if ((inb(SERIAL_PORT + 5) & 0x20) != 0) {
            outb(SERIAL_PORT, (uint8_t)c);
            return;
        }
    }
}

static void serial_write(const char *s) {
    while (*s != '\0') {
        if (*s == '\n') serial_putc('\r');
        serial_putc(*s++);
    }
}

static void serial_hex(uint64_t value) {
    static const char digits[] = "0123456789ABCDEF";
    serial_write("0x");
    for (int shift = 60; shift >= 0; shift -= 4) {
        serial_putc(digits[(value >> shift) & 0xf]);
    }
}

__attribute__((used, section(".limine_requests_start")))
static volatile uint64_t requests_start_marker[4] = LIMINE_REQUESTS_START_MARKER;

__attribute__((used, section(".limine_requests")))
static volatile uint64_t base_revision[3] = LIMINE_BASE_REVISION(3);

__attribute__((used, section(".limine_requests")))
static volatile struct limine_bootloader_info_request bootloader_request = {
    .id = LIMINE_BOOTLOADER_INFO_REQUEST_ID,
    .revision = 0,
    .response = 0
};

__attribute__((used, section(".limine_requests")))
static volatile struct limine_firmware_type_request firmware_request = {
    .id = LIMINE_FIRMWARE_TYPE_REQUEST_ID,
    .revision = 0,
    .response = 0
};

__attribute__((used, section(".limine_requests")))
static volatile struct limine_memmap_request memmap_request = {
    .id = LIMINE_MEMMAP_REQUEST_ID,
    .revision = 0,
    .response = 0
};

__attribute__((used, section(".limine_requests_end")))
static volatile uint64_t requests_end_marker[2] = LIMINE_REQUESTS_END_MARKER;

__attribute__((noreturn))
void _start(void) {
    serial_init();
    serial_write("\nProject141 x86-64 kernel\n");

    if (!LIMINE_BASE_REVISION_SUPPORTED(base_revision)) {
        serial_write("ERROR: bootloader does not support requested Limine base revision\n");
        for (;;) __asm__ volatile ("cli; hlt");
    }

    if (bootloader_request.response != 0) {
        serial_write("Bootloader: ");
        serial_write(bootloader_request.response->name);
        serial_write(" ");
        serial_write(bootloader_request.response->version);
        serial_write("\n");
    }

    if (firmware_request.response != 0) {
        uint64_t type = firmware_request.response->firmware_type;
        serial_write("Firmware: ");
        if (type == LIMINE_FIRMWARE_TYPE_X86BIOS) {
            serial_write("Legacy BIOS\n");
        } else if (type == LIMINE_FIRMWARE_TYPE_EFI64) {
            serial_write("UEFI x64\n");
        } else {
            serial_write("Other/unknown (");
            serial_hex(type);
            serial_write(")\n");
        }
    } else {
        serial_write("Firmware: response unavailable\n");
    }

    if (memmap_request.response != 0) {
        serial_write("Memory map entries: ");
        serial_hex(memmap_request.response->entry_count);
        serial_write("\n");
        for (uint64_t i = 0; i < memmap_request.response->entry_count; ++i) {
            const struct limine_memmap_entry *entry =
                memmap_request.response->entries[i];
            serial_write("  base=");
            serial_hex(entry->base);
            serial_write(" length=");
            serial_hex(entry->length);
            serial_write(" type=");
            serial_hex(entry->type);
            serial_write("\n");
        }
    } else {
        serial_write("Memory map: response unavailable\n");
    }

    serial_write("PROJECT141_BOOT_OK\n");
    serial_write("Kernel milestone 1 complete; system halted safely.\n");

    for (;;) {
        __asm__ volatile ("cli; hlt");
    }
}
