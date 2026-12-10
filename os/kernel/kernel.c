#include <stdint.h>
#include "limine.h"
#include "pmm.h"
#include "vmm.h"
#include "heap.h"
#include "acpi.h"
#include "pci.h"
#include "virtio_net.h"
#include "virtio_blk.h"
#include "ahci.h"
#include "ahci_block.h"
#include "raw_journal.h"
#include "audit_journal.h"
#include "disk_inventory.h"
#include "arp.h"
#include "ipv4.h"
#include "udp.h"
#include "dns.h"
#include "tcp.h"
#include "agent.h"
#include "workspace.h"
#include "executor.h"
#include "audit.h"
#include "provider.h"

#define SERIAL_PORT 0x3f8

static inline __attribute__((always_inline)) void outb(uint16_t port, uint8_t value) {
    __asm__ volatile ("outb %0, %1" : : "a"(value), "Nd"(port));
}

static inline __attribute__((always_inline)) uint8_t inb(uint16_t port) {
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

static void serial_u32(uint32_t value) {
    char digits[10];
    uint32_t used = 0;
    if (value == 0u) { serial_putc('0'); return; }
    while (value != 0u && used < sizeof(digits)) {
        digits[used++] = (char)('0' + (value % 10u));
        value /= 10u;
    }
    while (used != 0u) serial_putc(digits[--used]);
}

static void fb_agent_refresh(void);
static uint32_t ai_selected_step_index;
static void network_ai_tcp_connect(void);
static void ollama_start_selected_model(void);
static void ollama_model_menu_redraw(void);
static void ollama_model_confirm(const char *input_method);
static void ai_provider_menu_redraw(void);
static void ai_provider_confirm(const char *input_method);
static void ai_connections_init(void);
static uint8_t ai_connection_field_count(void);
static const char *ai_connection_field_name(uint8_t field);
static void ai_connection_value_redraw(void);
static int ai_connection_value_apply(void);
static void fb_plan_step_render(uint32_t index, const char *status,
                                const char *id, const char *kind);

static void serial_agent_progress(const char *event) {
    uint32_t total=agent_plan_count();
    uint32_t done=agent_plan_count_state(AGENT_STEP_SUCCEEDED);
    uint32_t failed=agent_plan_count_state(AGENT_STEP_FAILED);
    uint32_t blocked=agent_plan_count_state(AGENT_STEP_BLOCKED);
    uint32_t running=agent_plan_count_state(AGENT_STEP_CLAIMED);
    uint32_t pending=agent_plan_count_state(AGENT_STEP_READY);
    uint32_t remaining=total-done-failed-blocked;
    serial_write("[AGENT] "); serial_write(event);
    serial_write(" | done="); serial_u32(done); serial_write("/"); serial_u32(total);
    serial_write(" | failed="); serial_u32(failed);
    serial_write(" | blocked="); serial_u32(blocked);
    serial_write(" | running="); serial_u32(running);
    serial_write(" | pending="); serial_u32(pending);
    serial_write(" | remaining="); serial_u32(remaining);
    serial_write("\n");
    fb_agent_refresh();
}

static void serial_agent_step(uint32_t index,const char *status,
                              const char *id,const char *kind,
                              const char *description) {
    fb_plan_step_render(index, status, id, kind);
    serial_write("[AGENT] STEP "); serial_u32(index+1u);
    serial_write("/"); serial_u32(agent_plan_count());
    serial_write(" "); serial_write(status);
    serial_write(" id="); serial_write(id);
    serial_write(" kind="); serial_write(kind);
    serial_write("\n");
    if(description && description[0]) {
        serial_write("        "); serial_write(description); serial_write("\n");
    }
}

static void serial_disk_inventory(const char *bus, uint32_t port,
                                   const struct disk_inventory *inventory) {
    serial_write("DISK_INVENTORY bus=");
    serial_write(bus);
    serial_write(" port=");
    serial_hex(port);
    serial_write(" layout=");
    switch (inventory->layout) {
        case DISK_LAYOUT_NO_PARTITIONS:
            serial_write("no-partition-table-signature");
            break;
        case DISK_LAYOUT_MBR_PARTITIONED:
            serial_write("mbr");
            break;
        case DISK_LAYOUT_GPT_HEADER_UNVERIFIED:
            serial_write("gpt-header-unverified");
            break;
        case DISK_LAYOUT_GPT_PROTECTIVE_UNVERIFIED:
            serial_write("gpt-protective-unverified");
            break;
        default:
            serial_write("unknown");
            break;
    }
    serial_write(" capacity_sectors=");
    serial_hex(inventory->capacity_sectors);
    serial_write(" mbr_entries=");
    serial_hex(inventory->mbr_partition_count);
    serial_write(" gpt_signature=");
    serial_hex(inventory->gpt_signature_present);
    serial_write(" gpt_structural=");
    serial_hex(inventory->gpt_header_structural);
    serial_write("\n");
}

#if defined(P141_ENABLE_STORAGE_JOURNAL_TEST)
static void run_storage_journal_test(uint32_t port_number) {
    struct p141_block_device device;
    struct p141_ahci_block_context context;
    struct p141_journal journal;
    if (p141_ahci_block_bind(&device,&context,port_number)!=0) {
        serial_write("P141_JOURNAL_BIND_FAILED\n");
        return;
    }
    int mount_result=p141_journal_mount(&journal,&device,16u,256u);
    if (mount_result==-2) {
        if (p141_journal_format(&journal,&device,16u,256u)!=0) {
            serial_write("P141_JOURNAL_FORMAT_FAILED\n");
            return;
        }
        serial_write("P141_JOURNAL_FORMAT_OK start_lba=0x10 sectors=0x100\n");
        if (p141_audit_journal_commit_pending(&journal)!=0) {
            serial_write("P141_JOURNAL_INITIAL_COMMIT_FAILED\n");
            return;
        }
        serial_write("P141_JOURNAL_INITIAL_COMMIT_OK records=");
        serial_hex(journal.record_count);
        serial_write("\n");
        return;
    }
    if (mount_result!=0) {
        serial_write("P141_JOURNAL_MOUNT_FAILED code=");
        serial_hex((uint64_t)(uint32_t)(-mount_result));
        serial_write("\n");
        return;
    }
    if (p141_audit_journal_restore(&journal)!=0) {
        serial_write("P141_JOURNAL_RESTORE_FAILED\n");
        return;
    }
    serial_write("P141_JOURNAL_RECOVERY_OK records=");
    serial_hex(audit_count());
    serial_write(" generation=");
    serial_hex(journal.generation);
    serial_write("\n");
    if (audit_append(0u,AUDIT_EVENT_TASK_IDENTITY,"boot",
                     "journal-recovery",AUDIT_STATUS_SUCCESS,0,0,0u)!=AUDIT_OK ||
        p141_audit_journal_commit_pending(&journal)!=0) {
        serial_write("P141_JOURNAL_RECOVERY_COMMIT_FAILED\n");
        return;
    }
    serial_write("P141_JOURNAL_RECOVERY_COMMIT_OK records=");
    serial_hex(journal.record_count);
    serial_write("\n");
}
#endif

static void serial_hex_byte(uint8_t value) {
    static const char digits[] = "0123456789ABCDEF";
    serial_putc(digits[(value >> 4) & 0x0fu]);
    serial_putc(digits[value & 0x0fu]);
}

/* Store only excerpts explicitly marked as exact source matches by the gateway. */
static uint32_t audit_record_source_excerpts(const char *summary,
                                             const char *task_id) {
    static const char marker[] = "[SOURCE_EXCERPT; EXACT_MATCH]";
    uint32_t recorded = 0u;
    const char *line = summary;

    while (*line != '\0') {
        const char *line_end = line;
        const char *match = 0;
        const char *scan;
        char subject[AUDIT_SUBJECT_CAPACITY];
        uint8_t content[AUDIT_CONTENT_CAPACITY];
        uint32_t subject_length;
        uint32_t content_length;
        uint32_t marker_length = (uint32_t)(sizeof(marker) - 1u);

        while (*line_end != '\0' && *line_end != '\n')
            ++line_end;
        for (scan = line;
             scan <= line_end &&
             (uint32_t)(line_end - scan) >= marker_length; ++scan) {
            uint32_t index;
            for (index = 0u; index < marker_length; ++index) {
                if (scan[index] != marker[index])
                    break;
            }
            if (index == marker_length) {
                match = scan;
                break;
            }
        }

        if (match != 0) {
            subject_length = (uint32_t)(match - line);
            while (subject_length != 0u &&
                   (line[subject_length - 1u] == ' ' ||
                    line[subject_length - 1u] == '\t'))
                --subject_length;
            if (subject_length >= AUDIT_SUBJECT_CAPACITY)
                subject_length = AUDIT_SUBJECT_CAPACITY - 1u;
            for (uint32_t index = 0u; index < subject_length; ++index)
                subject[index] = line[index];
            subject[subject_length] = '\0';

            scan = match + marker_length;
            while (scan < line_end && (*scan == ' ' || *scan == '\t'))
                ++scan;
            content_length = 0u;
            while ((uint32_t)(line_end - scan) > content_length &&
                   content_length < AUDIT_CONTENT_CAPACITY) {
                content[content_length] = (uint8_t)scan[content_length];
                ++content_length;
            }

            if (subject_length != 0u && content_length != 0u &&
                audit_append(0u, AUDIT_EVENT_SOURCE_FINDING, task_id,
                             subject, AUDIT_STATUS_SUCCESS, 0,
                             content, content_length) == AUDIT_OK) {
                ++recorded;
            }
        }
        line = (*line_end == '\n') ? line_end + 1 : line_end;
    }
    return recorded;
}

/* Interrupt descriptor table: CPU exceptions plus remapped legacy PIC IRQ0/IRQ1. */
struct idt_gate {
    uint16_t offset_low;
    uint16_t selector;
    uint8_t ist;
    uint8_t attributes;
    uint16_t offset_middle;
    uint32_t offset_high;
    uint32_t reserved;
} __attribute__((packed));

struct idt_pointer {
    uint16_t limit;
    uint64_t base;
} __attribute__((packed));

struct interrupt_frame {
    uint64_t instruction_pointer;
    uint64_t code_segment;
    uint64_t flags;
};

static struct idt_gate idt[256] __attribute__((aligned(16)));
static uint8_t cursor_visible = 1;
static volatile uint64_t timer_ticks;
static uint64_t cursor_last_blink_tick;
static volatile uint8_t keyboard_queue[128];
static volatile uint8_t keyboard_head;
static volatile uint8_t keyboard_tail;
static uint8_t network_rx_buffer[2048];
static uint32_t network_rx_packets;

/* IRQ handlers deliberately make no function calls. */
__attribute__((interrupt))
static void irq0_handler(struct interrupt_frame *frame) {
    (void)frame;
    ++timer_ticks;
    outb(0x20, 0x20); /* PIC master EOI */
}

__attribute__((interrupt))
static void irq1_handler(struct interrupt_frame *frame) {
    (void)frame;
    uint8_t scan = inb(0x60);
    uint8_t next = (uint8_t)((keyboard_head + 1u) & 127u);
    if (next != keyboard_tail) {
        keyboard_queue[keyboard_head] = scan;
        keyboard_head = next;
    }
    outb(0x20, 0x20); /* PIC master EOI */
}

static void io_wait(void) {
    outb(0x80, 0);
}

static void pic_remap_and_unmask(void) {
    outb(0x21, 0xff);
    outb(0xa1, 0xff);
    outb(0x20, 0x11); io_wait();
    outb(0xa0, 0x11); io_wait();
    outb(0x21, 0x20); io_wait();
    outb(0xa1, 0x28); io_wait();
    outb(0x21, 0x04); io_wait();
    outb(0xa1, 0x02); io_wait();
    outb(0x21, 0x01); io_wait();
    outb(0xa1, 0x01); io_wait();
    outb(0x21, 0xfc); /* unmask only IRQ0 and IRQ1 */
    outb(0xa1, 0xff);
}

static void pit_init_100hz(void) {
    const uint16_t divisor = 11932;
    outb(0x43, 0x36);
    outb(0x40, (uint8_t)(divisor & 0xff));
    outb(0x40, (uint8_t)(divisor >> 8));
}

static uint64_t read_cr2(void) {
    uint64_t value;
    __asm__ volatile ("mov %%cr2, %0" : "=r"(value));
    return value;
}

static uint16_t read_code_segment(void) {
    uint16_t selector;
    __asm__ volatile ("mov %%cs, %0" : "=r"(selector));
    return selector;
}

static void idt_set_gate(uint8_t vector, void (*handler)(void)) {
    uint64_t address = (uint64_t)handler;
    idt[vector].offset_low = (uint16_t)address;
    idt[vector].selector = read_code_segment();
    idt[vector].ist = 0;
    idt[vector].attributes = 0x8e; /* present, ring 0, 64-bit interrupt gate */
    idt[vector].offset_middle = (uint16_t)(address >> 16);
    idt[vector].offset_high = (uint32_t)(address >> 32);
    idt[vector].reserved = 0;
}

__attribute__((no_caller_saved_registers))
static void exception_report(uint64_t vector, uint64_t error,
                             const struct interrupt_frame *frame) {
    __asm__ volatile ("cli");
    serial_write("\nFATAL CPU EXCEPTION vector=");
    serial_hex(vector);
    serial_write(" error=");
    serial_hex(error);
    serial_write(" rip=");
    serial_hex(frame->instruction_pointer);
    serial_write(" cs=");
    serial_hex(frame->code_segment);
    if (vector == 14) {
        serial_write(" cr2=");
        serial_hex(read_cr2());
    }
    serial_write(" rflags=");
    serial_hex(frame->flags);
    serial_write("\nCPU HALTED\n");
    for (;;) __asm__ volatile ("cli; hlt");
}

#define DEFINE_EXCEPTION_NOERR(n) \
    __attribute__((interrupt)) \
    static void exception_##n(struct interrupt_frame *frame) { \
        exception_report((n), 0, frame); \
    }

#define DEFINE_EXCEPTION_ERROR(n) \
    __attribute__((interrupt)) \
    static void exception_##n(struct interrupt_frame *frame, uint64_t error) { \
        exception_report((n), error, frame); \
    }

DEFINE_EXCEPTION_NOERR(0)
DEFINE_EXCEPTION_NOERR(1)
DEFINE_EXCEPTION_NOERR(2)
DEFINE_EXCEPTION_NOERR(3)
DEFINE_EXCEPTION_NOERR(4)
DEFINE_EXCEPTION_NOERR(5)
DEFINE_EXCEPTION_NOERR(6)
DEFINE_EXCEPTION_NOERR(7)
DEFINE_EXCEPTION_ERROR(8)
DEFINE_EXCEPTION_NOERR(9)
DEFINE_EXCEPTION_ERROR(10)
DEFINE_EXCEPTION_ERROR(11)
DEFINE_EXCEPTION_ERROR(12)
DEFINE_EXCEPTION_ERROR(13)
DEFINE_EXCEPTION_ERROR(14)
DEFINE_EXCEPTION_NOERR(15)
DEFINE_EXCEPTION_NOERR(16)
DEFINE_EXCEPTION_ERROR(17)
DEFINE_EXCEPTION_NOERR(18)
DEFINE_EXCEPTION_NOERR(19)
DEFINE_EXCEPTION_NOERR(20)
DEFINE_EXCEPTION_ERROR(21)
DEFINE_EXCEPTION_NOERR(22)
DEFINE_EXCEPTION_NOERR(23)
DEFINE_EXCEPTION_NOERR(24)
DEFINE_EXCEPTION_NOERR(25)
DEFINE_EXCEPTION_NOERR(26)
DEFINE_EXCEPTION_NOERR(27)
DEFINE_EXCEPTION_NOERR(28)
DEFINE_EXCEPTION_ERROR(29)
DEFINE_EXCEPTION_ERROR(30)
DEFINE_EXCEPTION_NOERR(31)

static void idt_init(void) {
    static void (*const handlers[32])(void) = {
        (void (*)(void))exception_0,  (void (*)(void))exception_1,
        (void (*)(void))exception_2,  (void (*)(void))exception_3,
        (void (*)(void))exception_4,  (void (*)(void))exception_5,
        (void (*)(void))exception_6,  (void (*)(void))exception_7,
        (void (*)(void))exception_8,  (void (*)(void))exception_9,
        (void (*)(void))exception_10, (void (*)(void))exception_11,
        (void (*)(void))exception_12, (void (*)(void))exception_13,
        (void (*)(void))exception_14, (void (*)(void))exception_15,
        (void (*)(void))exception_16, (void (*)(void))exception_17,
        (void (*)(void))exception_18, (void (*)(void))exception_19,
        (void (*)(void))exception_20, (void (*)(void))exception_21,
        (void (*)(void))exception_22, (void (*)(void))exception_23,
        (void (*)(void))exception_24, (void (*)(void))exception_25,
        (void (*)(void))exception_26, (void (*)(void))exception_27,
        (void (*)(void))exception_28, (void (*)(void))exception_29,
        (void (*)(void))exception_30, (void (*)(void))exception_31
    };

    for (uint32_t i = 0; i < 32; ++i)
        idt_set_gate((uint8_t)i, handlers[i]);
    idt_set_gate(32, (void (*)(void))irq0_handler);
    idt_set_gate(33, (void (*)(void))irq1_handler);

    struct idt_pointer pointer = {
        .limit = (uint16_t)(sizeof(idt) - 1),
        .base = (uint64_t)idt
    };
    __asm__ volatile ("lidt %0" : : "m"(pointer));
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

__attribute__((used, section(".limine_requests")))
static volatile struct limine_hhdm_request hhdm_request = {
    .id = LIMINE_HHDM_REQUEST_ID,
    .revision = 0,
    .response = 0
};

__attribute__((used, section(".limine_requests")))
static volatile struct limine_rsdp_request rsdp_request = {
    .id = LIMINE_RSDP_REQUEST_ID,
    .revision = 0,
    .response = 0
};

__attribute__((used, section(".limine_requests")))
static volatile struct limine_module_request workspace_module_request = {
    .id = LIMINE_MODULE_REQUEST_ID,
    .revision = 0,
    .response = 0,
    .internal_module_count = 0,
    .internal_modules = 0
};

__attribute__((used, section(".limine_requests")))
static volatile struct limine_framebuffer_request framebuffer_request = {
    .id = LIMINE_FRAMEBUFFER_REQUEST_ID,
    .revision = 0,
    .response = 0
};

__attribute__((used, section(".limine_requests_end")))
static volatile uint64_t requests_end_marker[2] = LIMINE_REQUESTS_END_MARKER;

/* A compact 5x7 uppercase bitmap font. Each byte describes one vertical column. */
static const char font_chars[] =
    "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789:.-/_+()[]?";
static const uint8_t font_columns[][5] = {
    {0x7e,0x11,0x11,0x11,0x7e}, {0x7f,0x49,0x49,0x49,0x36},
    {0x3e,0x41,0x41,0x41,0x22}, {0x7f,0x41,0x41,0x22,0x1c},
    {0x7f,0x49,0x49,0x49,0x41}, {0x7f,0x09,0x09,0x09,0x01},
    {0x3e,0x41,0x49,0x49,0x7a}, {0x7f,0x08,0x08,0x08,0x7f},
    {0x00,0x41,0x7f,0x41,0x00}, {0x20,0x40,0x41,0x3f,0x01},
    {0x7f,0x08,0x14,0x22,0x41}, {0x7f,0x40,0x40,0x40,0x40},
    {0x7f,0x02,0x0c,0x02,0x7f}, {0x7f,0x04,0x08,0x10,0x7f},
    {0x3e,0x41,0x41,0x41,0x3e}, {0x7f,0x09,0x09,0x09,0x06},
    {0x3e,0x41,0x51,0x21,0x5e}, {0x7f,0x09,0x19,0x29,0x46},
    {0x46,0x49,0x49,0x49,0x31}, {0x01,0x01,0x7f,0x01,0x01},
    {0x3f,0x40,0x40,0x40,0x3f}, {0x1f,0x20,0x40,0x20,0x1f},
    {0x3f,0x40,0x38,0x40,0x3f}, {0x63,0x14,0x08,0x14,0x63},
    {0x07,0x08,0x70,0x08,0x07}, {0x61,0x51,0x49,0x45,0x43},
    {0x3e,0x51,0x49,0x45,0x3e}, {0x00,0x42,0x7f,0x40,0x00},
    {0x42,0x61,0x51,0x49,0x46}, {0x21,0x41,0x45,0x4b,0x31},
    {0x18,0x14,0x12,0x7f,0x10}, {0x27,0x45,0x45,0x45,0x39},
    {0x3c,0x4a,0x49,0x49,0x30}, {0x01,0x71,0x09,0x05,0x03},
    {0x36,0x49,0x49,0x49,0x36}, {0x06,0x49,0x49,0x29,0x1e},
    {0x00,0x36,0x36,0x00,0x00}, {0x00,0x60,0x60,0x00,0x00},
    {0x08,0x08,0x08,0x08,0x08}, {0x00,0x60,0x18,0x06,0x00},
    {0x00,0x41,0x22,0x14,0x08}, {0x08,0x14,0x22,0x41,0x00},
    {0x08,0x1c,0x2a,0x08,0x08}, {0x00,0x3e,0x41,0x00,0x00},
    {0x00,0x41,0x3e,0x00,0x00}, {0x08,0x08,0x08,0x08,0x08},
    {0x7f,0x41,0x41,0x41,0x7f}
};

struct framebuffer_console {
    volatile uint32_t *pixels;
    uint64_t width;
    uint64_t height;
    uint64_t pitch_pixels;
    uint32_t scale;
    uint32_t foreground;
    uint32_t background;
};

static struct framebuffer_console fb;
static int framebuffer_active = 0;
static char command_line[128];
static uint32_t command_length;
static char ai_provider_id[16] = "NONE";
static uint8_t ai_provider_selection_active;
static uint32_t ai_provider_selected_index;
static uint8_t ollama_server_ip[4] = {192, 168, 1, 133};
static uint16_t ollama_server_port = 11434;
static char ollama_models[8][96];
static uint32_t ollama_model_count;
static uint32_t ollama_selected_model;
static uint8_t ollama_models_loaded;
static uint8_t ollama_model_selection_active;
static uint8_t keyboard_extended_prefix;
static uint8_t keyboard_shift_active;
static struct p141_ai_connection ai_connections[P141_AI_PROVIDER_COUNT];
static uint8_t ai_connections_initialized;
static uint8_t ai_connection_edit_mode;
static uint8_t ai_connection_value_mode;
static uint8_t ai_connection_edit_field;

static uint32_t rgb(uint8_t red, uint8_t green, uint8_t blue);
static void fb_fill(uint64_t x, uint64_t y, uint64_t width, uint64_t height, uint32_t color);
static void fb_text(uint64_t x, uint64_t y, const char *text, uint32_t color);
static const char keymap[128] = {
    [0x02]='1',[0x03]='2',[0x04]='3',[0x05]='4',[0x06]='5',
    [0x07]='6',[0x08]='7',[0x09]='8',[0x0a]='9',[0x0b]='0',
    [0x0c]='-',[0x0d]='=',[0x10]='q',[0x11]='w',[0x12]='e',[0x13]='r',
    [0x14]='t',[0x15]='y',[0x16]='u',[0x17]='i',[0x18]='o',
    [0x19]='p',[0x1a]='[',[0x1b]=']',[0x1e]='a',[0x1f]='s',
    [0x20]='d',[0x21]='f',[0x22]='g',[0x23]='h',[0x24]='j',
    [0x25]='k',[0x26]='l',[0x27]=';',[0x2c]='z',[0x2d]='x',
    [0x2e]='c',[0x2f]='v',[0x30]='b',[0x31]='n',[0x32]='m',
    [0x33]=',',[0x34]='.',[0x35]='/',[0x39]=' '
};

static char keyboard_translate(uint8_t scan) {
    char value = scan < sizeof(keymap) ? keymap[scan] : 0;
    if (!keyboard_shift_active || value == 0) return value;
    if (value >= 'a' && value <= 'z') return (char)(value - 'a' + 'A');
    switch (scan) {
        case 0x0c: return '_';
        case 0x0d: return '+';
        case 0x1a: return '{';
        case 0x1b: return '}';
        case 0x27: return ':';
        case 0x33: return '<';
        case 0x34: return '>';
        case 0x35: return '?';
        default: return value;
    }
}
static uint32_t console_prompt_y(void) {
    return (uint32_t)(fb.height - 82 * fb.scale);
}

static uint64_t console_cursor_x(void) {
    return (96 + command_length * 6) * fb.scale;
}

static void console_draw_cursor(void) {
    if (!framebuffer_active) return;
    uint64_t x = console_cursor_x();
    uint64_t y = console_prompt_y();
    fb_fill(x, y, 6 * fb.scale, 8 * fb.scale, fb.background);
    if (cursor_visible) {
        fb_fill(x, y + 7 * fb.scale, 5 * fb.scale, fb.scale,
                rgb(95, 210, 160));
    }
}

static void console_draw_prompt(void) {
    if (!framebuffer_active) return;
    uint64_t y = console_prompt_y();
    fb_fill(0, y - 5 * fb.scale, fb.width, 25 * fb.scale, fb.background);
    fb_text(24 * fb.scale, y, "PROJECT141>", rgb(95, 210, 160));
    fb_text(96 * fb.scale, y, command_line, fb.foreground);
    console_draw_cursor();
}

/* The 100 Hz PIT IRQ drives the console cursor at a 2 Hz blink rate. */
static void cursor_blink_poll(void) {
    uint64_t now = timer_ticks;
    if (now - cursor_last_blink_tick >= 50) {
        cursor_last_blink_tick = now;
        cursor_visible = !cursor_visible;
        console_draw_cursor();
    }
}

static void console_message(const char *message) {
    uint64_t y = fb.height - 54 * fb.scale;
    fb_fill(0, y - 4 * fb.scale, fb.width, 18 * fb.scale, fb.background);
    fb_text(24 * fb.scale, y, message, rgb(170, 205, 238));
}

/* Persistent boot/network progress visible in the QEMU framebuffer. */
static void fb_progress(uint32_t row, const char *message, uint32_t color) {
    if (!framebuffer_active) return;
    /* Compact rows keep all plan steps visible on high-resolution displays. */
    uint64_t y = (300u + (uint64_t)row * 14u) * fb.scale;
    if (y + 10u * fb.scale >= fb.height - 100u * fb.scale) return;
    fb_fill(24u * fb.scale, y - 3u * fb.scale,
            fb.width - 48u * fb.scale, 14u * fb.scale, fb.background);
    char visible[256];
    uint64_t max_chars = (fb.width - 48u * fb.scale) / (6u * fb.scale);
    if (max_chars >= sizeof(visible)) max_chars = sizeof(visible) - 1u;
    uint64_t count = 0;
    while (message[count] != 0 && count < max_chars) {
        visible[count] = message[count];
        ++count;
    }
    visible[count] = 0;
    fb_text(24u * fb.scale, y, visible, color);
}

static void fb_append_text(char *out, uint32_t capacity, uint32_t *used,
                           const char *value) {
    while (*value != 0 && *used + 1u < capacity) out[(*used)++] = *value++;
    out[*used] = 0;
}

static void fb_append_u32(char *out, uint32_t capacity, uint32_t *used,
                          uint32_t value) {
    char digits[10];
    uint32_t count = 0;
    do { digits[count++] = (char)('0' + value % 10u); value /= 10u; }
    while (value != 0u && count < sizeof(digits));
    while (count != 0u && *used + 1u < capacity) out[(*used)++] = digits[--count];
    out[*used] = 0;
}

static void fb_plan_step_render(uint32_t index, const char *status,
                                const char *id, const char *kind) {
    if (!framebuffer_active || index >= AGENT_PLAN_MAX_STEPS) return;
    char line[112];
    uint32_t used = 0;
    line[0] = 0;
    fb_append_u32(line, sizeof(line), &used, index + 1u);
    fb_append_text(line, sizeof(line), &used, "  [");
    uint32_t color = rgb(135, 165, 198);
    if (status[0] == 'D') { fb_append_text(line, sizeof(line), &used, "DONE"); color = rgb(95, 210, 160); }
    else if (status[0] == 'R') { fb_append_text(line, sizeof(line), &used, "RUNNING"); color = rgb(235, 190, 90); }
    else if (status[0] == 'B') { fb_append_text(line, sizeof(line), &used, "BLOCKED"); color = rgb(240, 110, 110); }
    else if (status[0] == 'F') { fb_append_text(line, sizeof(line), &used, "FAILED"); color = rgb(240, 110, 110); }
    else { fb_append_text(line, sizeof(line), &used, "WAITING"); }
    fb_append_text(line, sizeof(line), &used, "] ");
    fb_append_text(line, sizeof(line), &used, kind);
    fb_append_text(line, sizeof(line), &used, " - ");
    fb_append_text(line, sizeof(line), &used, id);
    fb_progress(7u + index, line, color);
}

static uint32_t fb_text_wrap(uint64_t x, uint64_t y,
                             const char *text, uint64_t max_width,
                             uint32_t max_lines, uint32_t color) {
    if (!text || max_width < 6u * fb.scale || max_lines == 0u) return 0u;
    uint64_t max_chars = max_width / (6u * fb.scale);
    if (max_chars >= 160u) max_chars = 159u;
    if (max_chars == 0u) return 0u;
    uint32_t lines = 0u;
    const char *cursor = text;
    while (*cursor && lines < max_lines) {
        char line[160];
        uint32_t count = 0u;
        uint32_t last_space = 0u;
        while (cursor[count] && count < max_chars) {
            line[count] = cursor[count];
            if (line[count] == ' ') last_space = count;
            ++count;
        }
        if (cursor[count] && last_space != 0u) count = last_space;
        if (count == 0u) break;
        line[count] = 0;
        fb_text(x, y + (uint64_t)lines * 12u * fb.scale, line, color);
        cursor += count;
        while (*cursor == ' ') ++cursor;
        ++lines;
    }
    return lines;
}

static void fb_agent_refresh(void) {
    if (!framebuffer_active) return;
    uint32_t total = agent_plan_count();
    uint32_t done = agent_plan_count_state(AGENT_STEP_SUCCEEDED);
    uint32_t failed = agent_plan_count_state(AGENT_STEP_FAILED);
    uint32_t blocked = agent_plan_count_state(AGENT_STEP_BLOCKED);
    uint32_t running = agent_plan_count_state(AGENT_STEP_CLAIMED);
    uint32_t pending = agent_plan_count_state(AGENT_STEP_READY);
    uint32_t remaining = total - done - failed - blocked;

    /* Keep boot/network rows above the agent workspace; redraw the complete
     * agent area from the authoritative queue on every state transition. */
    const uint64_t top = 378u * fb.scale;
    const uint64_t bottom = fb.height > 82u * fb.scale ?
                            fb.height - 82u * fb.scale : fb.height;
    if (bottom <= top) {
        for (uint32_t i = 0; i < total && i < AGENT_PLAN_MAX_STEPS; ++i) {
            const struct agent_plan_step *step = agent_plan_get(i);
            if (!step) continue;
            const char *status = step->state == AGENT_STEP_CLAIMED ? "RUNNING" :
                step->state == AGENT_STEP_SUCCEEDED ? "DONE" :
                step->state == AGENT_STEP_FAILED ? "FAILED" :
                step->state == AGENT_STEP_BLOCKED ? "BLOCKED" : "WAITING";
            fb_plan_step_render(i, status, step->id, step->kind);
        }
        return;
    }
    fb_fill(0, top, fb.width, bottom - top, fb.background);

    const uint64_t margin = 24u * fb.scale;
    const uint64_t left_x = margin;
    const uint64_t left_width = fb.width * 43u / 100u;
    const uint64_t right_x = fb.width * 47u / 100u;
    const uint64_t right_width = fb.width > right_x + margin ?
                                 fb.width - right_x - margin : 0u;
    const uint64_t heading_y = top + 8u * fb.scale;
    fb_text(left_x, heading_y, "TASK QUEUE", rgb(170, 205, 238));
    fb_text(right_x, heading_y, "SELECTED TASK / EXECUTION DETAILS",
            rgb(170, 205, 238));

    const uint64_t list_top = top + 30u * fb.scale;
    uint64_t list_height = bottom > list_top + 8u * fb.scale ?
                           bottom - list_top - 8u * fb.scale : 0u;
    uint64_t row_height = total ? list_height / total : 28u * fb.scale;
    if (row_height > 42u * fb.scale) row_height = 42u * fb.scale;
    if (row_height < 18u * fb.scale) row_height = 18u * fb.scale;

    for (uint32_t i = 0; i < total && i < AGENT_PLAN_MAX_STEPS; ++i) {
        const struct agent_plan_step *step = agent_plan_get(i);
        if (!step) continue;
        const uint64_t y = list_top + (uint64_t)i * row_height;
        if (y + 10u * fb.scale >= bottom) break;
        const char *status = "WAITING";
        uint32_t color = rgb(135, 165, 198);
        if (step->state == AGENT_STEP_CLAIMED) {
            status = "RUNNING"; color = rgb(235, 190, 90);
        } else if (step->state == AGENT_STEP_SUCCEEDED) {
            status = "DONE"; color = rgb(95, 210, 160);
        } else if (step->state == AGENT_STEP_FAILED) {
            status = "FAILED"; color = rgb(240, 110, 110);
        } else if (step->state == AGENT_STEP_BLOCKED) {
            status = "BLOCKED"; color = rgb(240, 110, 110);
        }
        char line[128];
        uint32_t used = 0u;
        line[0] = 0;
        fb_append_u32(line, sizeof(line), &used, i + 1u);
        fb_append_text(line, sizeof(line), &used, ". ");
        fb_append_text(line, sizeof(line), &used, status);
        fb_append_text(line, sizeof(line), &used, "  ");
        fb_append_text(line, sizeof(line), &used, step->kind);
        fb_append_text(line, sizeof(line), &used, "  ");
        fb_append_text(line, sizeof(line), &used, step->id);
        fb_text(left_x, y, line, color);
        if (row_height >= 30u * fb.scale)
            fb_text_wrap(left_x + 12u * fb.scale,
                         y + 12u * fb.scale, step->description,
                         left_width - 12u * fb.scale, 2u,
                         rgb(175, 190, 208));
    }

    const struct agent_plan_step *current = agent_plan_get(ai_selected_step_index);
    uint64_t detail_y = list_top;
    if (current && right_width > 0u) {
        char line[160];
        uint32_t used = 0u;
        line[0] = 0;
        fb_append_text(line, sizeof(line), &used, "TASK: ");
        fb_append_text(line, sizeof(line), &used, current->id);
        fb_append_text(line, sizeof(line), &used, "    TYPE: ");
        fb_append_text(line, sizeof(line), &used, current->kind);
        fb_text(right_x, detail_y, line, rgb(95, 210, 160));
        detail_y += 20u * fb.scale;

        const char *state = "WAITING - NOT STARTED";
        uint32_t state_color = rgb(135, 165, 198);
        if (current->state == AGENT_STEP_CLAIMED) {
            state = "RUNNING - WAITING FOR MODEL RESPONSE";
            state_color = rgb(235, 190, 90);
        } else if (current->state == AGENT_STEP_SUCCEEDED) {
            state = "COMPLETED - RESULT STORED IN RAM WORKSPACE";
            state_color = rgb(95, 210, 160);
        } else if (current->state == AGENT_STEP_FAILED) {
            state = "FAILED - SEE TASK RESULT / SERIAL LOG";
            state_color = rgb(240, 110, 110);
        } else if (current->state == AGENT_STEP_BLOCKED) {
            state = "BLOCKED - REQUIRED NATIVE RUNNER MISSING";
            state_color = rgb(240, 110, 110);
        }
        fb_text_wrap(right_x, detail_y, state, right_width, 2u, state_color);
        detail_y += 30u * fb.scale;
        fb_text(right_x, detail_y, "OBJECTIVE", rgb(170, 205, 238));
        detail_y += 14u * fb.scale;
        uint32_t wrapped = fb_text_wrap(right_x, detail_y,
            current->description, right_width, 5u, rgb(220, 230, 242));
        detail_y += ((uint64_t)wrapped + 1u) * 12u * fb.scale;
        if (current->state == AGENT_STEP_SUCCEEDED)
            fb_text_wrap(right_x, detail_y,
                "RESULT: saved in os/agent/results/step-01.md",
                right_width, 2u, rgb(95, 210, 160));
        else if (current->state == AGENT_STEP_BLOCKED)
            fb_text_wrap(right_x, detail_y,
                "NEXT REQUIREMENT: implement a native build/test runner",
                right_width, 2u, rgb(240, 150, 120));
        else if (current->state == AGENT_STEP_CLAIMED)
            fb_text_wrap(right_x, detail_y,
                "CURRENT ACTION: request sent directly to Ollama over TCP",
                right_width, 2u, rgb(235, 190, 90));
        else
            fb_text_wrap(right_x, detail_y,
                "RESULT: not started; waiting for earlier tasks",
                right_width, 2u, rgb(135, 165, 198));
    } else {
        fb_text(right_x, detail_y, "No task selected", rgb(135, 165, 198));
        fb_text(right_x, detail_y + 18u * fb.scale,
                "Waiting for the initial plan from Ollama",
                rgb(135, 165, 198));
    }

    char summary[192];
    uint32_t used = 0u;
    summary[0] = 0;
    fb_append_text(summary, sizeof(summary), &used, "PROGRESS  DONE ");
    fb_append_u32(summary, sizeof(summary), &used, done);
    fb_append_text(summary, sizeof(summary), &used, "/");
    fb_append_u32(summary, sizeof(summary), &used, total);
    fb_append_text(summary, sizeof(summary), &used, "    RUNNING ");
    fb_append_u32(summary, sizeof(summary), &used, running);
    fb_append_text(summary, sizeof(summary), &used, "    WAITING ");
    fb_append_u32(summary, sizeof(summary), &used, pending);
    fb_append_text(summary, sizeof(summary), &used, "    BLOCKED ");
    fb_append_u32(summary, sizeof(summary), &used, blocked);
    fb_append_text(summary, sizeof(summary), &used, "    FAILED ");
    fb_append_u32(summary, sizeof(summary), &used, failed);
    fb_append_text(summary, sizeof(summary), &used, "    REMAINING ");
    fb_append_u32(summary, sizeof(summary), &used, remaining);
    fb_text(margin, bottom + 8u * fb.scale, summary, rgb(170, 205, 238));
}

static void fb_progress_init(void) {
    const uint32_t label = rgb(135, 165, 198);
    fb_progress(0, "NETWORK: WAITING FOR DHCP", label);
    fb_progress(1, "OLLAMA: WAITING FOR CONNECTION", label);
    fb_progress(2, "OLLAMA MODEL CATALOG: WAITING", label);
    fb_progress(3, "MODEL SELECT: ARROWS + ENTER OR DIGIT 1-8", label);
    fb_progress(6, "NATIVE AGENT - STEP / STATUS / TYPE / ID", label);
    fb_progress(19, "CURRENT TASK DETAILS", label);
    fb_progress(20, "TASK: NOT SELECTED", label);
    fb_progress(21, "OBJECTIVE: WAITING", label);
    fb_progress(22, "EXECUTION MODE: NOT STARTED", label);
    fb_progress(23, "RESULT: WAITING", label);
    fb_progress(24, "DETAIL: WAITING", label);
    fb_progress(25, "PLAN: 0 DONE / 0 TOTAL / 0 LEFT", label);
}

static int command_equals(const char *a, const char *b) {
    while (*a && *b) {
        char ca = *a++, cb = *b++;
        if (ca >= 'a' && ca <= 'z') ca = (char)(ca - 'a' + 'A');
        if (cb >= 'a' && cb <= 'z') cb = (char)(cb - 'a' + 'A');
        if (ca != cb) return 0;
    }
    return *a == 0 && *b == 0;
}

static void console_audit_dump(void) {
    struct audit_record record;
    serial_write("AI_AUDIT_DUMP_BEGIN count=");
    serial_hex(audit_count());
    serial_write("\n");
    for (uint32_t index = 0u; index < audit_count(); ++index) {
        if (audit_read(index, &record) != AUDIT_OK) {
            serial_write("AI_AUDIT_DUMP_READ_FAILED index=");
            serial_hex(index);
            serial_write("\n");
            break;
        }
        serial_write("AI_AUDIT_RECORD sequence=");
        serial_hex(record.sequence);
        serial_write(" event=");
        serial_hex((uint32_t)record.event_type);
        serial_write(" status=");
        serial_hex((uint32_t)record.status);
        serial_write(" timestamp=");
        serial_hex(record.timestamp);
        serial_write(" exit=");
        serial_hex((uint32_t)record.exit_code);
        serial_write(" task=");
        serial_write(record.task_id);
        serial_write(" subject=");
        serial_write(record.subject);
        serial_write(" content_length=");
        serial_hex(record.content_length);
        serial_write(" content_hash=");
        serial_hex(record.content_hash);
        serial_write(" content=");
        for (uint32_t byte = 0u; byte < record.content_length; ++byte) {
            serial_hex_byte(record.content[byte]);
        }
        serial_write("\n");
    }
    serial_write("AI_AUDIT_DUMP_END\n");
}

static void console_execute(void) {
    command_line[command_length] = 0;
    if (command_equals(command_line, "HELP")) {
        console_message("HELP INFO AUDIT CLEAR AI CONNECTIONS AI PROVIDER MODEL [NUMBER]");
    } else if (command_equals(command_line, "AUDIT")) {
        console_audit_dump();
        console_message("AUDIT DUMP SENT TO COM1");
    } else if (command_equals(command_line, "INFO")) {
        console_message("X86-64 KERNEL / LIMINE / FRAMEBUFFER + COM1");
    } else if (command_equals(command_line, "AI CONNECTIONS") ||
               command_equals(command_line, "AI PROVIDERS")) {
        ai_connections_init();
        ai_provider_selection_active = 1u;
        ai_provider_selected_index = 0u;
        ai_connection_edit_mode = 0u;
        ai_connection_value_mode = 0u;
        ai_provider_menu_redraw();
        serial_write("AI_CONNECTIONS_SCREEN_OPEN\n");
    } else if (command_equals(command_line, "AI MODELS")) {
        if (ollama_models_loaded) {
            ollama_model_selection_active = 1u;
            ollama_model_menu_redraw();
            serial_write("AI_MODEL_SCREEN_OPEN provider=OLLAMA\n");
        } else {
            console_message("MODEL CATALOG NOT LOADED - SELECT OLLAMA FIRST");
        }
    } else if (command_equals(command_line, "AI PROVIDER")) {
        char status[48] = "AI PROVIDER: ";
        uint32_t status_length = 13;
        for (uint32_t i = 0; ai_provider_id[i] != 0 &&
             status_length + 1u < sizeof(status); ++i)
            status[status_length++] = ai_provider_id[i];
        status[status_length] = 0;
        console_message(status);
    } else if (command_equals(command_line, "AI PROVIDER DEFAULT")) {
        const char selected[] = "DEFAULT";
        for (uint32_t i = 0; i < sizeof(ai_provider_id); ++i) ai_provider_id[i] = 0;
        for (uint32_t i = 0; i < sizeof(selected); ++i) ai_provider_id[i] = selected[i];
        console_message("AI PROVIDER SET: DEFAULT");
        serial_write("AI_PROVIDER_SELECTED id=DEFAULT\n");
    } else if (command_equals(command_line, "AI PROVIDER OPENAI")) {
        const char selected[] = "OPENAI";
        for (uint32_t i = 0; i < sizeof(ai_provider_id); ++i) ai_provider_id[i] = 0;
        for (uint32_t i = 0; i < sizeof(selected); ++i) ai_provider_id[i] = selected[i];
        console_message("AI PROVIDER SET: OPENAI");
        serial_write("AI_PROVIDER_SELECTED id=OPENAI\n");
    } else if (command_equals(command_line, "AI PROVIDER ANTHROPIC")) {
        const char selected[] = "ANTHROPIC";
        for (uint32_t i = 0; i < sizeof(ai_provider_id); ++i) ai_provider_id[i] = 0;
        for (uint32_t i = 0; i < sizeof(selected); ++i) ai_provider_id[i] = selected[i];
        console_message("AI PROVIDER SET: ANTHROPIC");
        serial_write("AI_PROVIDER_SELECTED id=ANTHROPIC\n");
    } else if (command_equals(command_line, "AI PROVIDER GEMINI")) {
        const char selected[] = "GEMINI";
        for (uint32_t i = 0; i < sizeof(ai_provider_id); ++i) ai_provider_id[i] = 0;
        for (uint32_t i = 0; i < sizeof(selected); ++i) ai_provider_id[i] = selected[i];
        console_message("AI PROVIDER SET: GEMINI");
        serial_write("AI_PROVIDER_SELECTED id=GEMINI\n");
    } else if (command_equals(command_line, "MODEL")) {
        uint32_t index = 0, p = 5;
        while (command_line[p] == ' ') ++p;
        while (command_line[p] >= '0' && command_line[p] <= '9')
            index = index * 10u + (uint32_t)(command_line[p++] - '0');
        while (command_line[p] == ' ') ++p;
        if (!ollama_models_loaded) console_message("OLLAMA MODEL LIST NOT LOADED");
        else if (command_line[p] != 0 || index == 0 || index > ollama_model_count)
            console_message("USE MODEL 1..8");
        else {
            ollama_selected_model = index - 1u;
            ollama_model_confirm("command");
        }
    } else if (command_equals(command_line, "CLEAR")) {
        fb_fill(0, fb.height - 112 * fb.scale, fb.width,
                84 * fb.scale, fb.background);
        console_message("CONSOLE CLEARED");
    } else if (command_length == 0) {
        console_message("");
    } else {
        console_message("UNKNOWN COMMAND - TYPE HELP");
    }
    command_length = 0;
    command_line[0] = 0;
    console_draw_prompt();
}

static void keyboard_process_scancode(uint8_t scan) {
    if (scan == 0x2a || scan == 0x36) {
        keyboard_shift_active = 1u;
        return;
    }
    if (scan == 0xaa || scan == 0xb6) {
        keyboard_shift_active = 0u;
        return;
    }
    if (scan == 0xe0) {
        keyboard_extended_prefix = 1u;
        return;
    }
    if (keyboard_extended_prefix) {
        keyboard_extended_prefix = 0u;
        if ((scan & 0x80u) != 0u) return;
        if (ai_provider_selection_active) {
            if (ai_connection_value_mode) return;
            if (ai_connection_edit_mode) {
                uint8_t count = ai_connection_field_count();
                if (scan == 0x48 && ai_connection_edit_field > 0u)
                    --ai_connection_edit_field;
                else if (scan == 0x50 && ai_connection_edit_field + 1u < count)
                    ++ai_connection_edit_field;
                else if (scan == 0x1c) {
                    ai_connection_value_mode = 1u;
                    command_length = 0u;
                    command_line[0] = 0;
                    ai_connection_value_redraw();
                    return;
                }
            } else {
                if (scan == 0x48 && ai_provider_selected_index > 0u)
                    --ai_provider_selected_index;
                else if (scan == 0x50 &&
                         ai_provider_selected_index + 1u < P141_AI_PROVIDER_COUNT)
                    ++ai_provider_selected_index;
                else if (scan == 0x1c)
                    ai_provider_confirm("arrows-enter");
            }
            ai_provider_menu_redraw();
            return;
        }
        if (!ollama_model_selection_active) return;
        if (scan == 0x48 && ollama_selected_model != 0u) {
            --ollama_selected_model;
            ollama_model_menu_redraw();
        } else if (scan == 0x50 &&
                   ollama_selected_model + 1u < ollama_model_count) {
            ++ollama_selected_model;
            ollama_model_menu_redraw();
        } else if (scan == 0x1c) {
            ollama_model_confirm("arrows-enter");
        }
        return;
    }
    if ((scan & 0x80u) != 0u) return;

    if (ai_provider_selection_active && ai_connection_value_mode) {
        if (scan == 0x01) {
            ai_connection_value_mode = 0u;
            command_length = 0u;
            command_line[0] = 0;
            ai_provider_menu_redraw();
            return;
        }
        if (scan == 0x0e) {
            if (command_length != 0u) command_line[--command_length] = 0;
            ai_connection_value_redraw();
            return;
        }
        if (scan == 0x1c) {
            if (!ai_connection_value_apply()) {
                fb_progress(5, "INVALID VALUE - CORRECT IT OR PRESS ESC",
                            rgb(240, 110, 110));
                return;
            }
            ai_connection_value_mode = 0u;
            command_length = 0u;
            command_line[0] = 0;
            ai_provider_menu_redraw();
            return;
        }
        char value = keyboard_translate(scan);
        if (value != 0 && command_length + 1u < sizeof(command_line)) {
            command_line[command_length++] = value;
            command_line[command_length] = 0;
            ai_connection_value_redraw();
        }
        return;
    }

    if (ai_provider_selection_active) {
        if (scan == 0x01) {
            if (ai_connection_edit_mode) {
                ai_connection_edit_mode = 0u;
                ai_provider_menu_redraw();
            } else {
                ai_provider_selection_active = 0u;
                console_message("AI CONNECTIONS CLOSED");
                console_draw_prompt();
            }
            return;
        }
        if (ai_connection_edit_mode) {
            if (scan == 0x1c) {
                ai_connection_value_mode = 1u;
                command_length = 0u;
                command_line[0] = 0;
                ai_connection_value_redraw();
            }
            return;
        }
        if (scan == 0x12) {
            ai_connection_edit_mode = 1u;
            ai_connection_edit_field = 0u;
            ai_provider_menu_redraw();
        } else if (scan >= 0x02 && scan <= 0x07) {
            ai_provider_selected_index = (uint32_t)(scan - 0x02u);
            ai_provider_menu_redraw();
        } else if (scan == 0x1c) {
            ai_provider_confirm("enter");
        }
        return;
    }

    if (scan == 0x01 && ollama_model_selection_active) {
        ollama_model_selection_active = 0u;
        console_message("AI MODEL LIST CLOSED");
        console_draw_prompt();
        return;
    }
    if (ollama_model_selection_active) {
        if (scan >= 0x02 && scan <= 0x09) {
            uint32_t index = (uint32_t)(scan - 0x02u);
            if (index < ollama_model_count) {
                ollama_selected_model = index;
                ollama_model_confirm("digit");
            }
        } else if (scan == 0x1c) {
            ollama_model_confirm("enter");
        }
        return;
    }
    if (scan == 0x1c) {
        console_execute();
        return;
    }
    if (scan == 0x0e) {
        if (command_length != 0u) command_line[--command_length] = 0;
        console_draw_prompt();
        return;
    }
    char typed = keyboard_translate(scan);
    if (typed != 0 && command_length + 1u < sizeof(command_line)) {
        command_line[command_length++] = typed;
        command_line[command_length] = 0;
        console_draw_prompt();
    }
}
static void write_be16(uint8_t *p, uint16_t value) {
    p[0] = (uint8_t)(value >> 8);
    p[1] = (uint8_t)value;
}

static uint16_t ipv4_header_checksum(const uint8_t *header) {
    uint32_t sum = 0;
    for (uint32_t i = 0; i < 20; i += 2)
        sum += ((uint32_t)header[i] << 8) | header[i + 1];
    while (sum >> 16) sum = (sum & 0xffffu) + (sum >> 16);
    return (uint16_t)~sum;
}

/* Broadcast a DHCPDISCOVER to make QEMU user networking return a DHCPOFFER. */
static void network_dhcp_start(void) {
    const struct virtio_net_info *net = virtio_net_get_info();
    if (net == 0 || !net->queues_ready) return;

    uint8_t frame[320];
    volatile uint8_t *frame_bytes = frame;
    for (uint32_t i = 0; i < sizeof(frame); ++i) frame_bytes[i] = 0;
    for (uint32_t i = 0; i < 6; ++i) {
        frame[i] = 0xff;
        frame[6 + i] = net->mac[i];
    }
    write_be16(&frame[12], 0x0800);

    uint8_t *ip = &frame[14];
    uint8_t *udp = ip + 20;
    uint8_t *bootp = udp + 8;
    const uint16_t dhcp_length = 250;
    const uint16_t udp_length = (uint16_t)(8 + dhcp_length);
    const uint16_t ip_length = (uint16_t)(20 + udp_length);

    ip[0] = 0x45;
    write_be16(&ip[2], ip_length);
    write_be16(&ip[4], 0x0141);
    write_be16(&ip[6], 0x4000);
    ip[8] = 64;
    ip[9] = 17;
    ip[16] = 0xff; ip[17] = 0xff; ip[18] = 0xff; ip[19] = 0xff;
    write_be16(&ip[10], ipv4_header_checksum(ip));

    write_be16(&udp[0], 68);
    write_be16(&udp[2], 67);
    write_be16(&udp[4], udp_length);
    /* A zero UDP checksum is valid for IPv4. */

    bootp[0] = 1;       /* BOOTREQUEST */
    bootp[1] = 1;       /* Ethernet */
    bootp[2] = 6;       /* MAC length */
    bootp[4] = 0x14; bootp[5] = 0x10;
    bootp[6] = 0x00; bootp[7] = 0x01; /* transaction ID */
    bootp[10] = 0x80; bootp[11] = 0x00; /* broadcast reply */
    for (uint32_t i = 0; i < 6; ++i) bootp[28 + i] = net->mac[i];
    bootp[236] = 99; bootp[237] = 130;
    bootp[238] = 83; bootp[239] = 99; /* DHCP magic cookie */

    uint8_t *option = bootp + 240;
    option[0] = 53; option[1] = 1; option[2] = 1; /* DHCPDISCOVER */
    option[3] = 55; option[4] = 4;
    option[5] = 1; option[6] = 3; option[7] = 6; option[8] = 51;
    option[9] = 255;

    int result = virtio_net_send(frame, (uint16_t)(14 + ip_length));
    fb_progress(0, "NETWORK: REQUESTING DHCP ADDRESS", rgb(235, 190, 90));
    serial_write("DHCP_DISCOVER_TX result=");
    serial_hex((uint64_t)(uint32_t)result);
    serial_write("\n");
}

struct network_ipv4_config {
    uint8_t address[4];
    uint8_t netmask[4];
    uint8_t gateway[4];
    uint8_t dns[4];
    uint32_t lease_seconds;
    uint8_t configured;
};

static struct network_ipv4_config network_config;
static uint8_t dhcp_request_sent;
static uint8_t router_mac[6];
static uint8_t router_mac_ready;
static uint8_t dns_next_hop[4];
static uint8_t dns_next_hop_mac[6];
static uint8_t dns_next_hop_mac_ready;
static uint8_t dns_query_sent;
static uint8_t dns_resolved_address[4];
static uint8_t dns_name_resolved;
static uint8_t ai_tcp_syn_sent;
static uint8_t ai_tcp_connected;
static uint8_t ai_http_health_reported;
static uint8_t ai_session_request_started;
static uint8_t ai_session_created;
static uint8_t ai_plan_requested;
static uint8_t ai_plan_received;
static uint8_t ai_task_requested;
static uint8_t ai_task_received;
static uint8_t ai_iteration_requested;
static uint8_t ai_iteration_received;
static char ai_iteration_summary[4096];
static uint32_t ai_iteration_file_count;
struct ai_iteration_proposal_file {
    char path[AGENT_WORKSPACE_MAX_PATH];
    char content[AGENT_WORKSPACE_MAX_FILE_SIZE + 1u];
    uint32_t size;
};
static struct ai_iteration_proposal_file ai_iteration_files[5];
static uint8_t ai_iteration_request[60000];

static char ai_task_id[32];
static char ai_task_kind[32];
static char ai_task_objective[512];
static char ai_task_context[1024];
static char ai_task_risk[16];
static char ai_task_execution_mode[32];
static char ai_session_id[64];
static char ai_session_token[96];
static char ai_plan_summary[2048];
struct ai_plan_step {
    char id[32];
    char kind[32];
    char description[512];
};
static struct ai_plan_step ai_plan_steps[12];
static uint32_t ai_plan_step_count;
static uint8_t ai_tcp_stage;
static uint16_t ai_tcp_local_port = 49152;
static uint32_t ai_tcp_local_sequence = 0x14100010u;
static uint32_t ai_tcp_remote_sequence;
/* Keep the complete HTTP response, including larger model-generated plans. */
static char ai_http_response[65536];
static uint32_t ai_http_response_length;
static char ai_http_entity[65536];
static uint8_t ai_ollama_chat_request[4096];
static char ai_ollama_chat_content[8192];

static int network_ip_equal(const uint8_t *a, const uint8_t *b) {
    for (uint32_t i = 0; i < 4; ++i)
        if (a[i] != b[i]) return 0;
    return 1;
}

static void serial_ipv4(const uint8_t *ip) {
    for (uint32_t i = 0; i < 4; ++i) {
        if (i != 0) serial_putc('.');
        serial_hex(ip[i]);
    }
}

static void network_dhcp_request(const uint8_t *requested_ip,
                                 const uint8_t *server_id) {
    const struct virtio_net_info *net = virtio_net_get_info();
    if (net == 0 || !net->queues_ready || dhcp_request_sent) return;

    uint8_t frame[320];
    volatile uint8_t *frame_bytes = frame;
    for (uint32_t i = 0; i < sizeof(frame); ++i) frame_bytes[i] = 0;
    for (uint32_t i = 0; i < 6; ++i) {
        frame[i] = 0xff;
        frame[6 + i] = net->mac[i];
    }
    write_be16(&frame[12], 0x0800);

    uint8_t *ip = &frame[14];
    uint8_t *udp = ip + 20;
    uint8_t *bootp = udp + 8;
    const uint16_t dhcp_length = 262;
    const uint16_t udp_length = (uint16_t)(8 + dhcp_length);
    const uint16_t ip_length = (uint16_t)(20 + udp_length);

    ip[0] = 0x45;
    write_be16(&ip[2], ip_length);
    write_be16(&ip[4], 0x0142);
    write_be16(&ip[6], 0x4000);
    ip[8] = 64;
    ip[9] = 17;
    ip[16] = 0xff; ip[17] = 0xff; ip[18] = 0xff; ip[19] = 0xff;
    write_be16(&ip[10], ipv4_header_checksum(ip));

    write_be16(&udp[0], 68);
    write_be16(&udp[2], 67);
    write_be16(&udp[4], udp_length);

    bootp[0] = 1;
    bootp[1] = 1;
    bootp[2] = 6;
    bootp[4] = 0x14; bootp[5] = 0x10;
    bootp[6] = 0x00; bootp[7] = 0x01;
    bootp[10] = 0x80; bootp[11] = 0x00;
    for (uint32_t i = 0; i < 6; ++i) bootp[28 + i] = net->mac[i];
    bootp[236] = 99; bootp[237] = 130;
    bootp[238] = 83; bootp[239] = 99;

    uint8_t *option = bootp + 240;
    option[0] = 53; option[1] = 1; option[2] = 3; /* DHCPREQUEST */
    option[3] = 50; option[4] = 4;
    for (uint32_t i = 0; i < 4; ++i) option[5 + i] = requested_ip[i];
    option[9] = 54; option[10] = 4;
    for (uint32_t i = 0; i < 4; ++i) option[11 + i] = server_id[i];
    option[15] = 55; option[16] = 4;
    option[17] = 1; option[18] = 3; option[19] = 6; option[20] = 51;
    option[21] = 255;

    int result = virtio_net_send(frame, (uint16_t)(14 + ip_length));
    serial_write("DHCP_REQUEST_TX result=");
    serial_hex((uint64_t)(uint32_t)result);
    serial_write("\n");
    if (result > 0) dhcp_request_sent = 1;
}

/* Validate DHCP replies and complete the Discover/Offer/Request/ACK exchange. */
static void network_dhcp_process(const uint8_t *frame, uint32_t length) {
    if (length < 14 + 20 + 8 + 240) return;
    if (frame[12] != 0x08 || frame[13] != 0x00) return;

    const uint8_t *ip = frame + 14;
    if ((ip[0] >> 4) != 4 || ip[9] != 17) return;
    uint32_t ihl = (uint32_t)(ip[0] & 0x0f) * 4;
    if (ihl < 20 || length < 14 + ihl + 8 + 240) return;
    uint16_t ip_total = (uint16_t)(((uint16_t)ip[2] << 8) | ip[3]);
    if (ip_total < ihl + 8 + 240 || ip_total > length - 14) return;
    if ((((uint16_t)ip[6] << 8) | ip[7]) & 0x1fff) return;

    const uint8_t *udp = ip + ihl;
    uint16_t src_port = (uint16_t)(((uint16_t)udp[0] << 8) | udp[1]);
    uint16_t dst_port = (uint16_t)(((uint16_t)udp[2] << 8) | udp[3]);
    uint16_t udp_length = (uint16_t)(((uint16_t)udp[4] << 8) | udp[5]);
    if (src_port != 67 || dst_port != 68 ||
        udp_length < 8 + 240 || udp_length > ip_total - ihl) return;

    const uint8_t *bootp = udp + 8;
    if (bootp[0] != 2 || bootp[1] != 1 || bootp[2] != 6 ||
        bootp[4] != 0x14 || bootp[5] != 0x10 ||
        bootp[6] != 0x00 || bootp[7] != 0x01 ||
        bootp[236] != 99 || bootp[237] != 130 ||
        bootp[238] != 83 || bootp[239] != 99) return;

    uint8_t message_type = 0;
    uint8_t server_id[4] = {0, 0, 0, 0};
    uint8_t netmask[4] = {0, 0, 0, 0};
    uint8_t gateway[4] = {0, 0, 0, 0};
    uint8_t dns[4] = {0, 0, 0, 0};
    uint32_t lease_seconds = 0;
    uint32_t option_pos = 240;
    uint32_t bootp_length = udp_length - 8;
    while (option_pos < bootp_length) {
        uint8_t code = bootp[option_pos++];
        if (code == 0) continue;
        if (code == 255) break;
        if (option_pos >= bootp_length) return;
        uint8_t option_length = bootp[option_pos++];
        if (option_length > bootp_length - option_pos) return;
        const uint8_t *value = &bootp[option_pos];
        if (code == 53 && option_length == 1) {
            message_type = value[0];
        } else if (code == 54 && option_length == 4) {
            for (uint32_t i = 0; i < 4; ++i) server_id[i] = value[i];
        } else if (code == 1 && option_length == 4) {
            for (uint32_t i = 0; i < 4; ++i) netmask[i] = value[i];
        } else if (code == 3 && option_length >= 4) {
            for (uint32_t i = 0; i < 4; ++i) gateway[i] = value[i];
        } else if (code == 6 && option_length >= 4) {
            for (uint32_t i = 0; i < 4; ++i) dns[i] = value[i];
        } else if (code == 51 && option_length == 4) {
            lease_seconds = ((uint32_t)value[0] << 24) |
                            ((uint32_t)value[1] << 16) |
                            ((uint32_t)value[2] << 8) | value[3];
        }
        option_pos += option_length;
    }

    if (message_type == 2 && !dhcp_request_sent) { /* DHCPOFFER */
        serial_write("DHCP_OFFER_RX address=");
        serial_ipv4(&bootp[16]);
        serial_write(" server=");
        serial_ipv4(server_id);
        serial_write("\n");
        network_dhcp_request(&bootp[16], server_id);
    } else if (message_type == 5 && dhcp_request_sent) { /* DHCPACK */
        for (uint32_t i = 0; i < 4; ++i) {
            network_config.address[i] = bootp[16 + i];
            network_config.netmask[i] = netmask[i];
            network_config.gateway[i] = gateway[i];
            network_config.dns[i] = dns[i];
        }
        network_config.lease_seconds = lease_seconds;
        network_config.configured = 1;
        fb_progress(0, "NETWORK: DHCP CONFIGURED", rgb(95, 210, 160));
        serial_write("DHCP_ACK_RX address=");
        serial_ipv4(network_config.address);
        serial_write(" mask=");
        serial_ipv4(network_config.netmask);
        serial_write(" gateway=");
        serial_ipv4(network_config.gateway);
        serial_write(" dns=");
        serial_ipv4(network_config.dns);
        serial_write(" lease=");
        serial_hex(network_config.lease_seconds);
        serial_write("\n");
        if ((network_config.gateway[0] | network_config.gateway[1] |
             network_config.gateway[2] | network_config.gateway[3]) != 0) {
            int arp_result = network_arp_request(network_config.address,
                                                 network_config.gateway);
            serial_write("ARP_GATEWAY_REQUEST_TX result=");
            serial_hex((uint64_t)(uint32_t)arp_result);
            serial_write("\n");
        }
        if ((network_config.dns[0] | network_config.dns[1] |
             network_config.dns[2] | network_config.dns[3]) != 0) {
            uint8_t same_subnet = 1;
            for (uint32_t i = 0; i < 4; ++i) {
                if ((network_config.dns[i] & network_config.netmask[i]) !=
                    (network_config.address[i] & network_config.netmask[i]))
                    same_subnet = 0;
            }
            const uint8_t *next_hop = same_subnet ?
                network_config.dns : network_config.gateway;
            for (uint32_t i = 0; i < 4; ++i) dns_next_hop[i] = next_hop[i];
            if (network_ip_equal(dns_next_hop, network_config.gateway)) {
                /* Gateway ARP is already in flight; reuse its resolution. */
            } else {
                int dns_arp = network_arp_request(network_config.address,
                                                  dns_next_hop);
                serial_write("ARP_DNS_NEXT_HOP_REQUEST_TX result=");
                serial_hex((uint64_t)(uint32_t)dns_arp);
                serial_write("\n");
            }
        }
    } else if (message_type == 6) {
        serial_write("DHCP_NAK_RX\n");
        dhcp_request_sent = 0;
    }
}


static uint16_t network_checksum(const uint8_t *data, uint32_t length) {
    uint32_t sum = 0;
    for (uint32_t i = 0; i + 1 < length; i += 2)
        sum += ((uint32_t)data[i] << 8) | data[i + 1];
    if (length & 1u) sum += (uint32_t)data[length - 1] << 8;
    while (sum >> 16) sum = (sum & 0xffffu) + (sum >> 16);
    return (uint16_t)~sum;
}

static void network_icmp_ping_router(void) {
    uint8_t packet[16];
    volatile uint8_t *clear = packet;
    for (uint32_t i = 0; i < sizeof(packet); ++i) clear[i] = 0;
    packet[0] = 8;
    packet[4] = 0x01; packet[5] = 0x41;
    packet[6] = 0; packet[7] = 1;
    packet[8] = 'P'; packet[9] = '1';
    packet[10] = '4'; packet[11] = '1';
    uint16_t sum = network_checksum(packet, sizeof(packet));
    packet[2] = (uint8_t)(sum >> 8);
    packet[3] = (uint8_t)sum;
    int result = network_ipv4_send(router_mac, network_config.address,
                                   network_config.gateway, 1, packet,
                                   sizeof(packet), 0x0141);
    serial_write("ICMP_ECHO_REQUEST_TX result=");
    serial_hex((uint64_t)(uint32_t)result);
    serial_write("\n");
}


static int network_text_contains(const char *text, uint32_t length,
                                  const char *needle) {
    uint16_t needle_length = 0;
    while (needle[needle_length] != 0) ++needle_length;
    if (needle_length == 0 || needle_length > length) return 0;
    for (uint32_t i = 0; i <= length - needle_length; ++i) {
        uint16_t j = 0;
        while (j < needle_length && text[i + j] == needle[j]) ++j;
        if (j == needle_length) return 1;
    }
    return 0;
}

/* Extract an HTTP entity body, decoding Transfer-Encoding: chunked when present. */
static int network_http_extract_body(const char *response, uint32_t length,
                                     char *out, uint32_t capacity,
                                     uint32_t *out_length) {
    if (!response || !out || !out_length || capacity == 0) return 0;
    uint32_t header_end = 0;
    for (uint32_t i = 0; i + 3u < length; ++i) {
        if (response[i] == '\r' && response[i + 1u] == '\n' &&
            response[i + 2u] == '\r' && response[i + 3u] == '\n') {
            header_end = i + 4u;
            break;
        }
    }
    if (!header_end) return 0;

    int chunked = 0;
    static const char transfer_encoding[] = "Transfer-Encoding: chunked";
    for (uint32_t i = 0; i + sizeof(transfer_encoding) - 1u <= header_end; ++i) {
        uint32_t j = 0;
        while (j < sizeof(transfer_encoding) - 1u &&
               response[i + j] == transfer_encoding[j]) ++j;
        if (j == sizeof(transfer_encoding) - 1u) {
            chunked = 1;
            break;
        }
    }

    uint32_t written = 0;
    uint32_t pos = header_end;
    if (chunked) {
        for (;;) {
            uint32_t chunk_size = 0;
            uint8_t digits = 0;
            while (pos < length && response[pos] != '\r') {
                char ch = response[pos++];
                uint8_t value;
                if (ch >= '0' && ch <= '9') value = (uint8_t)(ch - '0');
                else if (ch >= 'a' && ch <= 'f') value = (uint8_t)(ch - 'a' + 10);
                else if (ch >= 'A' && ch <= 'F') value = (uint8_t)(ch - 'A' + 10);
                else if (ch == ';') {
                    while (pos < length && response[pos] != '\r') ++pos;
                    break;
                } else return 0;
                if (chunk_size > (0xFFFFFFFFu - value) / 16u) return 0;
                chunk_size = chunk_size * 16u + value;
                digits = 1;
            }
            if (!digits || pos + 1u >= length ||
                response[pos] != '\r' || response[pos + 1u] != '\n')
                return 0;
            pos += 2u;
            if (chunk_size == 0) {
                /* Trailers are optional; the terminating empty line completes the body. */
                while (pos + 1u < length) {
                    if (response[pos] == '\r' && response[pos + 1u] == '\n') {
                        out[written] = 0;
                        *out_length = written;
                        return 1;
                    }
                    uint32_t line_end = pos;
                    while (line_end + 1u < length &&
                           !(response[line_end] == '\r' &&
                             response[line_end + 1u] == '\n')) ++line_end;
                    if (line_end + 1u >= length) return 0;
                    pos = line_end + 2u;
                }
                return 0;
            }
            if (chunk_size > length - pos || chunk_size > capacity - 1u - written)
                return 0;
            for (uint32_t i = 0; i < chunk_size; ++i)
                out[written + i] = response[pos + i];
            written += chunk_size;
            pos += chunk_size;
            if (pos + 1u >= length || response[pos] != '\r' ||
                response[pos + 1u] != '\n') return 0;
            pos += 2u;
        }
    }

    static const char content_length_header[] = "Content-Length:";
    uint32_t value_pos = 0;
    for (uint32_t i = 0; i + sizeof(content_length_header) - 1u <= header_end; ++i) {
        uint32_t j = 0;
        while (j < sizeof(content_length_header) - 1u &&
               response[i + j] == content_length_header[j]) ++j;
        if (j == sizeof(content_length_header) - 1u) {
            value_pos = i + j;
            break;
        }
    }
    if (!value_pos) return 0;
    while (value_pos < header_end &&
           (response[value_pos] == ' ' || response[value_pos] == '\t')) ++value_pos;
    uint32_t body_length = 0;
    uint8_t digits = 0;
    while (value_pos < header_end && response[value_pos] >= '0' &&
           response[value_pos] <= '9') {
        uint32_t digit = (uint32_t)(response[value_pos++] - '0');
        if (body_length > (0xFFFFFFFFu - digit) / 10u) return 0;
        body_length = body_length * 10u + digit;
        digits = 1;
    }
    if (!digits || body_length > length - header_end || body_length >= capacity)
        return 0;
    for (uint32_t i = 0; i < body_length; ++i)
        out[i] = response[header_end + i];
    out[body_length] = 0;
    *out_length = body_length;
    return 1;
}

/* Parse Content-Length and wait for the complete HTTP entity body. */
static int network_http_response_complete(const char *response,
                                          uint32_t length) {
    uint32_t header_end = 0;
    for (uint32_t i = 0; i + 3u < length; ++i) {
        if (response[i] == '\r' && response[i + 1u] == '\n' &&
            response[i + 2u] == '\r' && response[i + 3u] == '\n') {
            header_end = i + 4u;
            break;
        }
    }
    if (header_end == 0) return 0;

    static const char header_name[] = "Content-Length:";
    uint32_t value_pos = 0;
    for (uint32_t i = 0; i + sizeof(header_name) - 1u <= header_end; ++i) {
        uint32_t j = 0;
        while (j < sizeof(header_name) - 1u &&
               response[i + j] == header_name[j]) ++j;
        if (j == sizeof(header_name) - 1u) {
            value_pos = i + j;
            break;
        }
    }
    if (value_pos == 0) return 0;
    while (value_pos < header_end &&
           (response[value_pos] == ' ' || response[value_pos] == '\t'))
        ++value_pos;
    uint32_t body_length = 0;
    uint8_t digits = 0;
    while (value_pos < header_end && response[value_pos] >= '0' &&
           response[value_pos] <= '9') {
        body_length = body_length * 10u +
                      (uint32_t)(response[value_pos] - '0');
        ++value_pos;
        digits = 1;
        if (body_length > sizeof(ai_http_response)) return 0;
    }
    return digits && length >= header_end + body_length;
}


static void network_json_skip_space(const char *json, uint32_t length,
                                      uint32_t *position) {
    while (*position < length &&
           (json[*position] == ' ' || json[*position] == '\t' ||
            json[*position] == '\r' || json[*position] == '\n'))
        ++*position;
}

/* Return the exclusive end of a JSON object or array, respecting quoted text. */
static uint32_t network_json_compound_end(const char *json, uint32_t length,
                                          uint32_t start) {
    if (start >= length || (json[start] != '{' && json[start] != '['))
        return 0;
    char stack[32];
    uint32_t depth = 0;
    uint8_t in_string = 0, escaped = 0;
    for (uint32_t i = start; i < length; ++i) {
        char ch = json[i];
        if (in_string) {
            if (escaped) escaped = 0;
            else if (ch == '\\') escaped = 1;
            else if (ch == '"') in_string = 0;
            continue;
        }
        if (ch == '"') { in_string = 1; continue; }
        if (ch == '{' || ch == '[') {
            if (depth >= sizeof(stack)) return 0;
            stack[depth++] = ch;
        } else if (ch == '}' || ch == ']') {
            if (depth == 0) return 0;
            char expected = ch == '}' ? '{' : '[';
            if (stack[depth - 1u] != expected) return 0;
            if (--depth == 0) return i + 1u;
        }
    }
    return 0;
}

static int network_json_find_array(const char *json, uint32_t length,
                                   const char *key, uint32_t *array_start,
                                   uint32_t *array_end) {
    uint16_t key_length = 0;
    while (key[key_length] != 0) ++key_length;
    for (uint32_t i = 0; i + key_length + 1u < length; ++i) {
        if (json[i] != '"') continue;
        uint16_t j = 0;
        while (j < key_length && json[i + 1u + j] == key[j]) ++j;
        if (j != key_length || json[i + key_length + 1u] != '"') continue;
        uint32_t p = i + key_length + 2u;
        network_json_skip_space(json, length, &p);
        if (p >= length || json[p++] != ':') continue;
        network_json_skip_space(json, length, &p);
        if (p >= length || json[p] != '[') continue;
        uint32_t finish = network_json_compound_end(json, length, p);
        if (finish == 0) return 0;
        *array_start = p;
        *array_end = finish;
        return 1;
    }
    return 0;
}

static uint8_t network_json_string_error;

static int network_json_get_string(const char *json, uint32_t length,
                                   const char *key, char *out,
                                   uint16_t capacity) {
    network_json_string_error = 1u;
    uint16_t key_length = 0;
    while (key[key_length] != 0) ++key_length;
    if (key_length == 0 || capacity < 2) return 0;
    for (uint32_t i = 0; i + key_length + 1u < length; ++i) {
        if (json[i] != '"') continue;
        uint16_t j = 0;
        while (j < key_length && json[i + 1u + j] == key[j]) ++j;
        if (j != key_length || json[i + key_length + 1u] != '"') continue;
        uint32_t p = i + key_length + 2u;
        network_json_skip_space(json, length, &p);
        if (p >= length || json[p++] != ':') continue;
        network_json_skip_space(json, length, &p);
        if (p >= length || json[p++] != '"') continue;
        uint16_t n = 0;
        while (p < length && json[p] != '"') {
            uint8_t value = (uint8_t)json[p++];
            if (value == '\\') {
                if (p >= length) return 0;
                char escaped = json[p++];
                if (escaped == '"' || escaped == '\\' || escaped == '/')
                    value = (uint8_t)escaped;
                else if (escaped == 'n') value = '\n';
                else if (escaped == 'r') value = '\r';
                else if (escaped == 't') value = '\t';
                else if (escaped == 'b') value = '\b';
                else if (escaped == 'f') value = '\f';
                else if (escaped == 'u') {
                    if (p + 4u > length) return 0;
                    uint16_t code = 0;
                    for (uint32_t k = 0; k < 4; ++k) {
                        char h = json[p++];
                        uint8_t digit;
                        if (h >= '0' && h <= '9') digit = (uint8_t)(h - '0');
                        else if (h >= 'a' && h <= 'f') digit = (uint8_t)(h - 'a' + 10);
                        else if (h >= 'A' && h <= 'F') digit = (uint8_t)(h - 'A' + 10);
                        else return 0;
                        code = (uint16_t)((code << 4) | digit);
                    }
                    value = code <= 0x7fu ? (uint8_t)code : (uint8_t)'?';
                } else return 0;
            } else if (value < 0x20u) return 0;
            if (n + 1u >= capacity) {
                network_json_string_error = 2u;
                return 0;
            }
            out[n++] = (char)value;
        }
        if (p >= length || json[p] != '"' || n == 0) return 0;
        out[n] = 0;
        return 1;
    }
    return 0;
}

/* Parse bounded, top-level step objects from the plan's steps array. */
static int network_json_parse_plan_steps(const char *json, uint32_t length,
                                         struct ai_plan_step *steps,
                                         uint32_t capacity) {
    uint32_t array_start = 0, array_end = 0;
    if (!network_json_find_array(json, length, "steps",
                                 &array_start, &array_end)) return -1;
    uint32_t p = array_start + 1u, count = 0;
    while (p + 1u < array_end) {
        network_json_skip_space(json, array_end, &p);
        if (p >= array_end - 1u || json[p] == ']') break;
        if (json[p] == ',') { ++p; continue; }
        if (json[p] != '{' || count >= capacity) return -1;
        uint32_t object_end = network_json_compound_end(json, array_end, p);
        if (object_end == 0 || object_end <= p) return -1;
        struct ai_plan_step *step = &steps[count];
        for (uint32_t k = 0; k < sizeof(*step); ++k)
            ((char *)step)[k] = 0;
        uint32_t object_length = object_end - p;
        if (!network_json_get_string(&json[p], object_length, "id",
                                     step->id, sizeof(step->id)) ||
            !network_json_get_string(&json[p], object_length, "kind",
                                     step->kind, sizeof(step->kind)) ||
            !network_json_get_string(&json[p], object_length, "description",
                                     step->description,
                                     sizeof(step->description)))
            return -1;
        ++count;
        p = object_end;
    }
    return (int)count;
}

static uint16_t network_append_text(char *out, uint16_t pos,
                                    const char *value) {
    while (*value != 0) out[pos++] = *value++;
    return pos;
}

static uint16_t network_append_decimal(char *out, uint16_t pos,
                                       uint16_t value) {
    char digits[5];
    uint16_t count = 0;
    do {
        digits[count++] = (char)('0' + (value % 10u));
        value = (uint16_t)(value / 10u);
    } while (value != 0 && count < sizeof(digits));
    while (count != 0) out[pos++] = digits[--count];
    return pos;
}

static uint16_t network_ai_build_plan_request(uint8_t *out,
                                               uint16_t capacity) {
    static const char goal[] =
        "Continue Project141: implement the native boot-time AI agent that "
        "uses the existing x86-64 kernel, VirtIO network, and Project141 "
        "gateway to autonomously develop, build, and test the operating "
        "system. Return a dependency-ordered, immediately actionable first "
        "implementation plan grounded in the supplied hardware inventory. "
        "Do not perform physical-disk writes.";
    char body[768];
    uint16_t body_length = 0;
    body_length = network_append_text(body, body_length,
        "{\"session_id\":\"");
    body_length = network_append_text(body, body_length, ai_session_id);
    body_length = network_append_text(body, body_length,
        "\",\"session_token\":\"");
    body_length = network_append_text(body, body_length, ai_session_token);
    body_length = network_append_text(body, body_length,
        "\",\"provider_id\":\"");
    body_length = network_append_text(body, body_length, ai_provider_id);
    body_length = network_append_text(body, body_length,
        "\",\"goal\":\"");
    body_length = network_append_text(body, body_length, goal);
    body_length = network_append_text(body, body_length, "\"}");
    if ((uint32_t)body_length + 256u >= capacity) return 0;

    uint16_t pos = 0;
    pos = network_append_text((char *)out, pos,
        "POST /v1/agent/plan HTTP/1.1\r\n"
        "Host: 10.0.2.2:8787\r\n"
        "Content-Type: application/json\r\n"
        "Content-Length: ");
    pos = network_append_decimal((char *)out, pos, body_length);
    pos = network_append_text((char *)out, pos,
        "\r\nConnection: close\r\n\r\n");
    for (uint16_t i = 0; i < body_length; ++i) out[pos++] = (uint8_t)body[i];
    return pos;
}



static int network_text_equal(const char *a, const char *b) {
    while (*a != 0 && *b != 0) {
        if (*a++ != *b++) return 0;
    }
    return *a == 0 && *b == 0;
}

static uint16_t network_append_json_string(char *out, uint16_t pos,
                                               uint16_t capacity,
                                               const char *value) {
    if (pos >= capacity) return 0;
    out[pos++] = '"';
    while (*value != 0) {
        uint8_t ch = (uint8_t)*value++;
        if (ch == '"' || ch == '\\') {
            if ((uint32_t)pos + 2u >= capacity) return 0;
            out[pos++] = '\\'; out[pos++] = (char)ch;
        } else if (ch < 0x20u) {
            if ((uint32_t)pos + 6u >= capacity) return 0;
            static const char hex[] = "0123456789abcdef";
            out[pos++] = '\\'; out[pos++] = 'u';
            out[pos++] = '0'; out[pos++] = '0';
            out[pos++] = hex[ch >> 4]; out[pos++] = hex[ch & 15u];
        } else {
            if ((uint32_t)pos + 2u >= capacity) return 0;
            out[pos++] = (char)ch;
        }
    }
    if (pos >= capacity) return 0;
    out[pos++] = '"';
    return pos;
}

static uint16_t network_ai_build_iteration_request(uint8_t *out,
                                                    uint16_t capacity) {
    if (!ai_task_received || ai_session_id[0] == 0 ||
        ai_session_token[0] == 0 || capacity < 1024u) return 0;
    uint16_t body_start = 256u, n = body_start;
    n = network_append_text((char *)out, n, "{\"session_id\":");
    n = network_append_json_string((char *)out, n, capacity, ai_session_id);
    if (!n) return 0;
    n = network_append_text((char *)out, n, ",\"session_token\":");
    n = network_append_json_string((char *)out, n, capacity, ai_session_token);
    if (!n) return 0;
    n = network_append_text((char *)out, n, ",\"provider_id\":");
    n = network_append_json_string((char *)out, n, capacity, ai_provider_id);
    if (!n) return 0;
    n = network_append_text((char *)out, n, ",\"goal\":");
    char goal[4096]; uint16_t g = 0;
    g = network_append_text(goal, g, ai_task_objective);
    g = network_append_text(goal, g, "\n\n");
    g = network_append_text(goal, g, ai_task_context);
    if (g + 1u >= sizeof(goal)) return 0;
    goal[g] = 0;
    n = network_append_json_string((char *)out, n, capacity, goal);
    if (!n) return 0;
    n = network_append_text((char *)out, n, ",\"task_kind\":");
    n = network_append_json_string((char *)out, n, capacity, ai_task_kind);
    if (!n) return 0;
    n = network_append_text((char *)out, n, ",\"workspace_manifest\":[");
    if (!n) return 0;
    for (uint32_t i = 0; i < agent_workspace_count(); ++i) {
        const struct agent_workspace_file *file = agent_workspace_get(i);
        if (!file || file->size > AGENT_WORKSPACE_MAX_FILE_SIZE) return 0;
        if (i) { if (n + 1u >= capacity) return 0; out[n++] = ','; }
        n = network_append_text((char *)out, n, "{\"path\":");
        n = network_append_json_string((char *)out, n, capacity, file->path);
        if (!n) return 0;
        n = network_append_text((char *)out, n, ",\"content\":");
        if (!n) return 0;
        n = network_append_json_string((char *)out, n, capacity, file->content);
        if (!n) return 0;
        n = network_append_text((char *)out, n, "}");
        if (!n) return 0;
    }
    n = network_append_text((char *)out, n, "]}");
    if (!n || n <= body_start) return 0;
    uint16_t body_length = (uint16_t)(n - body_start);
    char header[256]; uint16_t h = 0;
    h = network_append_text(header, h,
        "POST /v1/agent/iteration HTTP/1.1\r\n"
        "Host: 10.0.2.2:8787\r\nContent-Type: application/json\r\n"
        "Content-Length: ");
    h = network_append_decimal(header, h, body_length);
    h = network_append_text(header, h, "\r\nConnection: close\r\n\r\n");
    if ((uint32_t)h + body_length > capacity) return 0;
    /* Destination starts before source; copy forward to handle overlap. */
    for (uint32_t i = 0; i < body_length; ++i)
        out[h + i] = out[body_start + i];
    for (uint32_t i = 0; i < h; ++i) out[i] = (uint8_t)header[i];
    return (uint16_t)(h + body_length);
}


static uint16_t network_ai_build_task_request(uint8_t *out,
                                               uint16_t capacity) {
    if (!ai_plan_received || ai_selected_step_index >= ai_plan_step_count ||
        ai_session_id[0] == 0 || ai_session_token[0] == 0) return 0;
    char body[768];
    uint16_t n = 0;
    n = network_append_text(body, n, "{\"session_id\":");
    n = network_append_json_string(body, n, sizeof(body), ai_session_id);
    if (n == 0) return 0;
    n = network_append_text(body, n, ",\"session_token\":");
    n = network_append_json_string(body, n, sizeof(body), ai_session_token);
    if (n == 0) return 0;
    n = network_append_text(body, n, ",\"provider_id\":");
    n = network_append_json_string(body, n, sizeof(body), ai_provider_id);
    if (n == 0) return 0;
    n = network_append_text(body, n, ",\"step\":{\"id\":");
    n = network_append_json_string(body, n, sizeof(body), ai_plan_steps[ai_selected_step_index].id);
    if (n == 0) return 0;
    n = network_append_text(body, n, ",\"kind\":");
    n = network_append_json_string(body, n, sizeof(body), ai_plan_steps[ai_selected_step_index].kind);
    if (n == 0) return 0;
    n = network_append_text(body, n, ",\"description\":");
    n = network_append_json_string(body, n, sizeof(body), ai_plan_steps[ai_selected_step_index].description);
    if (n == 0) return 0;
    n = network_append_text(body, n, "}}");
    if (n == 0 || (uint32_t)n + 256u >= capacity) return 0;
    uint16_t pos = 0;
    pos = network_append_text((char *)out, pos,
        "POST /v1/agent/task HTTP/1.1\r\nHost: 10.0.2.2:8787\r\n"
        "Content-Type: application/json\r\nContent-Length: ");
    pos = network_append_decimal((char *)out, pos, n);
    pos = network_append_text((char *)out, pos, "\r\nConnection: close\r\n\r\n");
    if ((uint32_t)pos + n > capacity) return 0;
    for (uint16_t i = 0; i < n; ++i) out[pos++] = (uint8_t)body[i];
    return pos;
}

static int ollama_parse_model_list(void) {
    uint32_t body = 0;
    for (uint32_t i = 0; i + 3u < ai_http_response_length; ++i)
        if (ai_http_response[i] == '\r' && ai_http_response[i+1u] == '\n' &&
            ai_http_response[i+2u] == '\r' && ai_http_response[i+3u] == '\n') {
            body = i + 4u; break;
        }
    if (!body) return 0;
    uint32_t start = 0, finish = 0;
    if (!network_json_find_array(ai_http_response + body,
        ai_http_response_length - body, "models", &start, &finish)) return 0;
    ollama_model_count = 0;
    uint32_t p = start + 1u;
    while (p + 1u < finish && ollama_model_count < 8u) {
        network_json_skip_space(ai_http_response + body,
            ai_http_response_length - body, &p);
        if (p >= finish - 1u) break;
        if (ai_http_response[body + p] == ',') { ++p; continue; }
        if (ai_http_response[body + p] != '{') return 0;
        uint32_t end = network_json_compound_end(ai_http_response + body,
            ai_http_response_length - body, p);
        if (!end || end > finish) return 0;
        char name[96];
        if (network_json_get_string(ai_http_response + body + p, end - p,
                                    "name", name, sizeof(name))) {
            uint32_t n = 0;
            while (name[n] && n + 1u < sizeof(ollama_models[0])) {
                ollama_models[ollama_model_count][n] = name[n]; ++n;
            }
            ollama_models[ollama_model_count][n] = 0;
            ++ollama_model_count;
        }
        p = end;
    }
    return ollama_model_count != 0;
}

static const char *ai_provider_names[6] = {
    "OLLAMA - LOCAL SERVER",
    "GEMINI - AI STUDIO FREE TIER",
    "GROQ - FREE DEVELOPER TIER",
    "OPENROUTER - FREE MODELS",
    "OPENAI - API",
    "ANTHROPIC - API"
};

static void ai_connections_init(void) {
    if (ai_connections_initialized) return;
    for (uint32_t i = 0u; i < P141_AI_PROVIDER_COUNT; ++i)
        p141_ai_connection_init(&ai_connections[i],
                               (enum p141_ai_provider_id)i);
    ai_connections_initialized = 1u;
}

static const char *ai_connection_field_name(uint8_t field) {
    static const char *names[] = {"HOST / IP", "PORT", "MODEL ID", "API KEY"};
    return field < 4u ? names[field] : "UNKNOWN";
}

static uint8_t ai_connection_field_count(void) {
    const struct p141_ai_provider_definition *definition =
        p141_ai_provider_get((enum p141_ai_provider_id)ai_provider_selected_index);
    return definition && definition->auth != P141_AI_AUTH_NONE ? 4u : 3u;
}

static int ai_parse_ipv4(const char *text, uint8_t out[4]) {
    uint32_t part = 0u, digits = 0u, octet = 0u;
    if (!text || !out) return 0;
    for (;;) {
        char c = *text++;
        if (c >= '0' && c <= '9') {
            part = part * 10u + (uint32_t)(c - '0');
            if (part > 255u || ++digits > 3u) return 0;
        } else if (c == '.' || c == 0) {
            if (digits == 0u || octet >= 4u) return 0;
            out[octet++] = (uint8_t)part;
            part = 0u;
            digits = 0u;
            if (c == 0) break;
        } else return 0;
    }
    return octet == 4u;
}

static void ai_connection_value_redraw(void) {
    if (!framebuffer_active) return;
    if (fb.height > 300u * fb.scale)
        fb_fill(0, 300u * fb.scale, fb.width,
                fb.height - 300u * fb.scale, fb.background);
    fb_progress(1, "EDIT AI CONNECTION PROFILE - RUNTIME ONLY",
                rgb(235, 190, 90));
    fb_progress(2, "TYPE VALUE; ENTER APPLY; ESC CANCEL",
                rgb(170, 205, 238));
    char line[160];
    uint32_t n = 0u;
    line[0] = 0;
    fb_append_text(line, sizeof(line), &n,
                   ai_connection_field_name(ai_connection_edit_field));
    fb_append_text(line, sizeof(line), &n, ": ");
    if (ai_connection_edit_field == 3u) {
        fb_append_text(line, sizeof(line), &n, "[");
        for (uint32_t i = 0u; i < command_length && n + 2u < sizeof(line); ++i)
            line[n++] = '*';
        line[n] = ']';
        line[n + 1u] = 0;
    } else {
        fb_append_text(line, sizeof(line), &n, command_line);
    }
    fb_progress(4, line, rgb(95, 210, 160));
}

static int ai_connection_value_apply(void) {
    struct p141_ai_connection *connection =
        &ai_connections[ai_provider_selected_index];
    command_line[command_length] = 0;
    if (ai_connection_edit_field == 0u) {
        uint32_t length = command_length;
        if (length == 0u || length >= sizeof(connection->host)) return 0;
        for (uint32_t i = 0u; i < length; ++i) {
            char c = command_line[i];
            if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                  (c >= '0' && c <= '9') || c == '.' || c == '-'))
                return 0;
        }
        if (connection->provider == P141_AI_OLLAMA) {
            uint8_t address[4];
            if (!ai_parse_ipv4(command_line, address)) return 0;
            for (uint32_t i = 0u; i < 4u; ++i)
                ollama_server_ip[i] = address[i];
        }
        for (uint32_t i = 0u; i < sizeof(connection->host); ++i)
            connection->host[i] = i < length ? command_line[i] : 0;
    } else if (ai_connection_edit_field == 1u) {
        uint32_t value = 0u;
        if (command_length == 0u) return 0;
        for (uint32_t i = 0u; i < command_length; ++i) {
            if (command_line[i] < '0' || command_line[i] > '9') return 0;
            value = value * 10u + (uint32_t)(command_line[i] - '0');
            if (value > 65535u) return 0;
        }
        if (value == 0u) return 0;
        connection->port = (uint16_t)value;
        if (connection->provider == P141_AI_OLLAMA)
            ollama_server_port = (uint16_t)value;
    } else if (ai_connection_edit_field == 2u) {
        if (command_length == 0u || command_length >= sizeof(connection->model))
            return 0;
        for (uint32_t i = 0u; i < sizeof(connection->model); ++i)
            connection->model[i] = i < command_length ? command_line[i] : 0;
    } else if (ai_connection_edit_field == 3u) {
        for (uint32_t i = 0u; i < sizeof(connection->api_key); ++i)
            connection->api_key[i] = i < command_length ? command_line[i] : 0;
    }
    serial_write("AI_CONNECTION_PROFILE_UPDATED provider=");
    serial_write(p141_ai_provider_get(connection->provider)->name);
    serial_write(" field=");
    serial_write(ai_connection_field_name(ai_connection_edit_field));
    serial_write("\n");
    return 1;
}

static void ai_provider_menu_redraw(void) {
    static const char *auth_names[] = {
        "NONE", "BEARER TOKEN", "QUERY API KEY", "ANTHROPIC API KEY"
    };
    ai_connections_init();
    if (!framebuffer_active) return;
    if (fb.height > 300u * fb.scale)
        fb_fill(0, 300u * fb.scale, fb.width,
                fb.height - 300u * fb.scale, fb.background);
    fb_progress(1, "AI CONNECTIONS - EDITABLE PROVIDER PROFILES",
                rgb(235, 190, 90));
    fb_progress(2, "UP/DOWN SELECT  E EDIT  ENTER CONNECT  ESC BACK",
                rgb(170, 205, 238));
    for (uint32_t i = 0u; i < P141_AI_PROVIDER_COUNT; ++i) {
        char line[112];
        uint32_t n = 0u;
        line[n++] = (i == ai_provider_selected_index) ? '>' : ' ';
        line[n++] = ' ';
        line[n++] = (char)('1' + i);
        line[n++] = '.';
        line[n++] = ' ';
        const char *name = ai_provider_names[i];
        while (*name && n + 1u < sizeof(line)) line[n++] = *name++;
        line[n] = 0;
        fb_progress(3u + i, line, i == ai_provider_selected_index
            ? rgb(95, 210, 160) : rgb(170, 205, 238));
    }

    const struct p141_ai_provider_definition *definition =
        p141_ai_provider_get((enum p141_ai_provider_id)ai_provider_selected_index);
    const struct p141_ai_connection *connection =
        &ai_connections[ai_provider_selected_index];
    if (definition) {
        char line[256];
        uint32_t n = 0u;
        line[0] = 0;
        fb_append_text(line, sizeof(line), &n, "SERVER: ");
        fb_append_text(line, sizeof(line), &n, connection->host);
        fb_append_text(line, sizeof(line), &n, ":");
        fb_append_u32(line, sizeof(line), &n, connection->port);
        fb_progress(10, line, rgb(170, 205, 238));

        n = 0u; line[0] = 0;
        fb_append_text(line, sizeof(line), &n, "MODEL: ");
        fb_append_text(line, sizeof(line), &n, connection->model);
        fb_append_text(line, sizeof(line), &n, "   KEY: ");
        fb_append_text(line, sizeof(line), &n,
            definition->auth == P141_AI_AUTH_NONE ? "NOT REQUIRED" :
            (connection->api_key[0] ? "SET (HIDDEN)" : "NOT SET"));
        fb_progress(11, line, rgb(170, 205, 238));

        n = 0u; line[0] = 0;
        fb_append_text(line, sizeof(line), &n, "AUTH: ");
        fb_append_text(line, sizeof(line), &n,
            (uint32_t)definition->auth < 4u ? auth_names[definition->auth] : "UNKNOWN");
        fb_append_text(line, sizeof(line), &n, "   TLS: ");
        fb_append_text(line, sizeof(line), &n,
            definition->tls_required ? "REQUIRED" : "NOT REQUIRED");
        fb_progress(12, line, rgb(170, 205, 238));

        n = 0u; line[0] = 0;
        fb_append_text(line, sizeof(line), &n, "MODEL CATALOG: ");
        fb_append_text(line, sizeof(line), &n, definition->models_path);
        fb_progress(13, line, rgb(170, 205, 238));

        n = 0u; line[0] = 0;
        fb_append_text(line, sizeof(line), &n, "CHAT API: ");
        fb_append_text(line, sizeof(line), &n, definition->chat_path);
        fb_progress(14, line, rgb(170, 205, 238));
    }
    if (ai_connection_edit_mode) {
        fb_progress(15, "EDIT FIELD: UP/DOWN CHOOSE  ENTER TYPE VALUE",
                    rgb(95, 210, 160));
        fb_progress(16, ai_connection_field_name(ai_connection_edit_field),
                    rgb(235, 190, 90));
    } else {
        fb_progress(15, "PROFILE VALUES ARE RAM-ONLY UNTIL ENCRYPTED STORAGE EXISTS",
                    rgb(235, 190, 90));
    }
}
static void ai_provider_confirm(const char *input_method) {
    static const char *ids[6] = {
        "OLLAMA", "GEMINI", "GROQ", "OPENROUTER", "OPENAI", "ANTHROPIC"
    };
    ai_connections_init();
    if (!ai_provider_selection_active ||
        ai_provider_selected_index >= P141_AI_PROVIDER_COUNT) return;
    if (!p141_ai_connection_validate(&ai_connections[ai_provider_selected_index])) {
        fb_progress(1, "CONNECTION PROFILE INCOMPLETE OR INVALID",
                    rgb(240, 110, 110));
        fb_progress(2, "PRESS E TO EDIT HOST, PORT, MODEL AND API KEY",
                    rgb(235, 190, 90));
        serial_write("AI_PROVIDER_PROFILE_INVALID provider=");
        serial_write(ids[ai_provider_selected_index]);
        serial_write("\n");
        return;
    }
    const char *id = ids[ai_provider_selected_index];
    uint32_t n = 0;
    while (id[n] && n + 1u < sizeof(ai_provider_id)) {
        ai_provider_id[n] = id[n]; ++n;
    }
    ai_provider_id[n] = 0;
    serial_write("AI_PROVIDER_SELECTED id="); serial_write(ai_provider_id);
    serial_write(" input="); serial_write(input_method); serial_write("\n");
    if (ai_provider_selected_index != 0u) {
        fb_progress(1, "CLOUD HTTPS/TLS NOT IMPLEMENTED", rgb(240, 150, 100));
        fb_progress(2, "NO CLOUD REQUEST SENT; SELECT OLLAMA TO CONTINUE", rgb(235, 190, 90));
        serial_write("AI_PROVIDER_UNAVAILABLE reason=native_tls_not_implemented\n");
        return;
    }
    ai_provider_selection_active = 0;
    fb_progress(1, "OLLAMA SELECTED - WAITING FOR MODEL CATALOG", rgb(95, 210, 160));
    char endpoint_line[160];
    uint32_t endpoint_used = 0u;
    endpoint_line[0] = 0;
    fb_append_text(endpoint_line, sizeof(endpoint_line), &endpoint_used,
                   "CONNECTING TO OLLAMA ");
    fb_append_text(endpoint_line, sizeof(endpoint_line), &endpoint_used,
                   ai_connections[P141_AI_OLLAMA].host);
    fb_append_text(endpoint_line, sizeof(endpoint_line), &endpoint_used, ":");
    fb_append_u32(endpoint_line, sizeof(endpoint_line), &endpoint_used,
                  ollama_server_port);
    fb_progress(2, endpoint_line, rgb(170, 205, 238));
    serial_write("OLLAMA_PROVIDER_ACTIVATED\n");
    if (router_mac_ready && network_config.configured) {
        ai_tcp_stage = 0;
        ai_tcp_connected = 0;
        ai_tcp_syn_sent = 0;
        ai_tcp_local_port = 49160u;
        ai_tcp_remote_sequence = 0;
        ai_tcp_local_sequence = 0x14106010u;
        network_ai_tcp_connect();
    } else {
        fb_progress(1, "OLLAMA SELECTED - WAITING FOR NETWORK ROUTE", rgb(235, 190, 90));
        serial_write("OLLAMA_WAITING_FOR_NETWORK_ROUTE\n");
    }
}
static void ollama_render_model_list(void) {
    fb_progress(1, "OLLAMA API CONNECTED - MODEL CATALOG", rgb(95, 210, 160));
    fb_progress(2, "ARROWS + ENTER TO SELECT / KEYS 1-8", rgb(170, 205, 238));
    ollama_models_loaded = 1;
    ollama_model_selection_active = 1;
    ollama_selected_model = 0;
    for (uint32_t i = 0; i < ollama_model_count; ++i) {
        char line[128]; uint32_t n = 0;
        line[n++] = (i == ollama_selected_model) ? '>' : ' ';
        line[n++] = ' '; line[n++] = (char)('1' + i); line[n++] = '.'; line[n++] = ' ';
        for (uint32_t j = 0; ollama_models[i][j] && n + 1u < sizeof(line); ++j)
            line[n++] = ollama_models[i][j];
        line[n] = 0;
        fb_progress(3u + i, line, (i == ollama_selected_model)
            ? rgb(95, 210, 160) : rgb(170, 205, 238));
        serial_write("OLLAMA_MODEL index="); serial_u32(i + 1u);
        serial_write(" name="); serial_write(ollama_models[i]); serial_write("\n");
    }
    ai_tcp_stage = 5;
    serial_write("OLLAMA_MODEL_CATALOG_READY count=");
    serial_u32(ollama_model_count); serial_write("\n");
}

static void ollama_model_menu_redraw(void) {
    if (!ollama_models_loaded) return;
    for (uint32_t i = 0; i < ollama_model_count; ++i) {
        char line[128]; uint32_t n = 0;
        line[n++] = (i == ollama_selected_model) ? '>' : ' ';
        line[n++] = ' '; line[n++] = (char)('1' + i); line[n++] = '.'; line[n++] = ' ';
        for (uint32_t j = 0; ollama_models[i][j] && n + 1u < sizeof(line); ++j)
            line[n++] = ollama_models[i][j];
        line[n] = 0;
        fb_progress(3u + i, line, (i == ollama_selected_model)
            ? rgb(95, 210, 160) : rgb(170, 205, 238));
    }
}

static void ollama_model_confirm(const char *input_method) {
    if (!ollama_models_loaded || ollama_selected_model >= ollama_model_count)
        return;
    ollama_model_selection_active = 0;
    ai_connections_init();
    for (uint32_t i = 0u; i < sizeof(ai_connections[P141_AI_OLLAMA].model); ++i)
        ai_connections[P141_AI_OLLAMA].model[i] =
            ollama_models[ollama_selected_model][i];
    console_message(ollama_models[ollama_selected_model]);
    serial_write("OLLAMA_MODEL_SELECTED index=");
    serial_u32(ollama_selected_model + 1u);
    serial_write(" name=");
    serial_write(ollama_models[ollama_selected_model]);
    serial_write(" input=");
    serial_write(input_method);
    serial_write("\n");
    ollama_start_selected_model();
}

static uint16_t ollama_build_chat_request(uint8_t *out, uint16_t capacity) {
    static const char system_prompt[] =
        "You are the planning component for Project141, a native x86-64 OS agent. "
        "Return only a JSON object with keys summary and steps. "
        "steps must contain 1 to 5 objects with id, kind, description. "
        "Allowed kind values: inspect, design, write_source_proposal, build, test, review. "
        "Make steps dependency ordered, concrete and safe. Never propose formatting, "
        "partitioning, or destructive writes to physical disks.";
    static const char user_prompt[] =
        "Create the first practical development plan for Project141's native agent. "
        "The kernel has a native task queue, workspace and audit journal, plus direct "
        "Ollama networking. Identify the next small implementation milestones. "
        "Return JSON only: {\"summary\":\"...\",\"steps\":[{\"id\":\"step-1\","
        "\"kind\":\"inspect\",\"description\":\"...\"}]}";
    ai_connections_init();
    if (!out || capacity < 1024u || ai_connections[P141_AI_OLLAMA].model[0] == 0 ||
        (ai_connections[P141_AI_OLLAMA].model[0] == 'a' &&
         ai_connections[P141_AI_OLLAMA].model[1] == 'u' &&
         ai_connections[P141_AI_OLLAMA].model[2] == 't' &&
         ai_connections[P141_AI_OLLAMA].model[3] == 'o')) return 0;
    uint16_t n = 256u;
    n = network_append_text((char *)out, n, "{\"model\":");
    n = network_append_json_string((char *)out, n, capacity,
                                   ai_connections[P141_AI_OLLAMA].model);
    if (!n) return 0;
    n = network_append_text((char *)out, n,
        ",\"stream\":false,\"format\":\"json\",\"messages\":[{\"role\":\"system\",\"content\":");
    if (!n) return 0;
    n = network_append_json_string((char *)out, n, capacity, system_prompt);
    if (!n) return 0;
    n = network_append_text((char *)out, n,
        "},{\"role\":\"user\",\"content\":");
    if (!n) return 0;
    n = network_append_json_string((char *)out, n, capacity, user_prompt);
    if (!n) return 0;
    n = network_append_text((char *)out, n, "}]}" );
    if (!n || n <= 256u) return 0;
    uint16_t body_length = (uint16_t)(n - 256u);
    char header[256]; uint16_t h = 0;
    ai_connections_init();
    h = network_append_text(header, h,
        "POST /api/chat HTTP/1.1\r\nHost: ");
    h = network_append_text(header, h, ai_connections[P141_AI_OLLAMA].host);
    h = network_append_text(header, h, ":");
    h = network_append_decimal(header, h, ollama_server_port);
    h = network_append_text(header, h,
        "\r\nContent-Type: application/json\r\n"
        "Accept: application/json\r\n"
        "Content-Length: ");
    h = network_append_decimal(header, h, body_length);
    h = network_append_text(header, h, "\r\nConnection: close\r\n\r\n");
    if ((uint32_t)h + body_length > capacity) return 0;
    for (uint32_t i = 0; i < body_length; ++i)
        out[h + i] = out[256u + i];
    for (uint32_t i = 0; i < h; ++i) out[i] = (uint8_t)header[i];
    return (uint16_t)(h + body_length);
}

static struct agent_executor_job ai_active_job;
static uint16_t ollama_build_task_chat_request(uint8_t *out, uint16_t capacity) {
    static const char system_prompt[] =
        "You are a task worker for the native Project141 operating system. "
        "Return a concise Markdown result for the requested task. Use only facts "
        "provided in the task and workspace manifest. Do not claim to execute "
        "commands, inspect unavailable files, or modify source. Do not suggest "
        "destructive disk operations. For design, specify interfaces and state "
        "transitions. For source proposals, provide code as a proposal only.";
    char prompt[2048];
    ai_connections_init();
    if (!out || capacity < 1024u || !ai_active_job.step ||
        ai_connections[P141_AI_OLLAMA].model[0] == 0 ||
        (ai_connections[P141_AI_OLLAMA].model[0] == 'a' &&
         ai_connections[P141_AI_OLLAMA].model[1] == 'u' &&
         ai_connections[P141_AI_OLLAMA].model[2] == 't' &&
         ai_connections[P141_AI_OLLAMA].model[3] == 'o')) return 0;
    uint16_t p = 0;
    p = network_append_text(prompt, p, "Task ID: ");
    p = network_append_text(prompt, p, ai_active_job.step->id);
    p = network_append_text(prompt, p, "\nKind: ");
    p = network_append_text(prompt, p, ai_active_job.step->kind);
    p = network_append_text(prompt, p, "\nDescription: ");
    p = network_append_text(prompt, p, ai_active_job.step->description);
    p = network_append_text(prompt, p, "\nWorkspace manifest (paths and sizes): ");
    for (uint32_t i = 0; i < agent_workspace_count(); ++i) {
        const struct agent_workspace_file *file = agent_workspace_get(i);
        if (!file) continue;
        p = network_append_text(prompt, p, file->path);
        p = network_append_text(prompt, p, " ");
    }
    p = network_append_text(prompt, p,
        "\nProduce the requested task result. Clearly label assumptions and "
        "unknowns. Do not state that code was built or tests were run.");
    if (!p || p >= sizeof(prompt)) return 0;

    uint16_t n = 256u;
    n = network_append_text((char *)out, n, "{\"model\":");
    n = network_append_json_string((char *)out, n, capacity,
                                   ai_connections[P141_AI_OLLAMA].model);
    if (!n) return 0;
    n = network_append_text((char *)out, n,
        ",\"stream\":false,\"messages\":[{\"role\":\"system\",\"content\":");
    if (!n) return 0;
    n = network_append_json_string((char *)out, n, capacity, system_prompt);
    if (!n) return 0;
    n = network_append_text((char *)out, n, "},{\"role\":\"user\",\"content\":");
    if (!n) return 0;
    n = network_append_json_string((char *)out, n, capacity, prompt);
    if (!n) return 0;
    n = network_append_text((char *)out, n, "}]}" );
    if (!n || n <= 256u) return 0;
    uint16_t body_length = (uint16_t)(n - 256u);
    char header[256]; uint16_t h = 0;
    h = network_append_text(header, h,
        "POST /api/chat HTTP/1.1\r\nHost: 192.168.1.133:11434\r\n"
        "Content-Type: application/json\r\nAccept: application/json\r\n"
        "Content-Length: ");
    h = network_append_decimal(header, h, body_length);
    h = network_append_text(header, h, "\r\nConnection: close\r\n\r\n");
    if ((uint32_t)h + body_length > capacity) return 0;
    for (uint32_t i = 0; i < body_length; ++i) out[h + i] = out[256u + i];
    for (uint32_t i = 0; i < h; ++i) out[i] = (uint8_t)header[i];
    return (uint16_t)(h + body_length);
}

static int ollama_accept_task_result(void) {
    uint32_t entity_length = 0;
    static char result[AGENT_WORKSPACE_MAX_FILE_SIZE + 1u];
    char path[64];
    if (!network_http_extract_body(ai_http_response, ai_http_response_length,
            ai_http_entity, sizeof(ai_http_entity), &entity_length)) {
        serial_write("AI_NATIVE_TASK_RESULT_REJECTED reason=http-entity-decode-failed response_bytes=");
        serial_u32(ai_http_response_length);
        serial_write("\n");
        return 0;
    }
    if (!network_json_get_string(ai_http_entity, entity_length, "content",
            result, sizeof(result))) {
        serial_write("AI_NATIVE_TASK_RESULT_REJECTED reason=");
        serial_write(network_json_string_error == 2u
            ? "content-exceeds-workspace-file-limit"
            : "content-missing-or-invalid-json-string");
        serial_write(" entity_bytes=");
        serial_u32(entity_length);
        serial_write(" content_capacity=");
        serial_u32(sizeof(result) - 1u);
        serial_write("\n");
        return 0;
    }
    uint32_t length = 0;
    while (length < sizeof(result) && result[length]) ++length;
    if (!length || length >= sizeof(result)) {
        serial_write("AI_NATIVE_TASK_RESULT_REJECTED reason=empty-or-unterminated-content\n");
        return 0;
    }
    if (!agent_executor_store_result(&ai_active_job, result, length,
                                     path, sizeof(path))) {
        serial_write("AI_NATIVE_TASK_RESULT_REJECTED reason=workspace-store-rejected bytes=");
        serial_u32(length);
        serial_write(" workspace_bytes=");
        serial_u32(agent_workspace_total_size());
        serial_write(" workspace_files=");
        serial_u32(agent_workspace_count());
        serial_write("\n");
        return 0;
    }
    serial_write("AI_NATIVE_TASK_RESULT_STORED id=");
    serial_write(ai_active_job.step->id);
    serial_write(" path=");
    serial_write(path);
    serial_write(" bytes=");
    serial_u32(length);
    serial_write("\n");
    serial_agent_step(ai_active_job.index, "DONE - RESULT STORED IN RAM",
        ai_active_job.step->id, ai_active_job.step->kind, path);
    serial_agent_progress("TASK_COMPLETED");
    return 1;
}

static void ollama_run_native_dispatcher(void) {
    for (uint32_t attempt = 0; attempt < AGENT_PLAN_MAX_STEPS; ++attempt) {
        struct agent_executor_job job;
        enum agent_executor_action action = agent_executor_next(&job);
        if (action == AGENT_EXECUTOR_IDLE) {
            serial_write("AI_NATIVE_DISPATCHER_IDLE\n");
            return;
        }
        if (action == AGENT_EXECUTOR_ERROR) {
            serial_write("AI_NATIVE_DISPATCHER_ERROR\n");
            return;
        }
        if (action == AGENT_EXECUTOR_BLOCKED) {
            serial_write("AI_NATIVE_TASK_BLOCKED kind=");
            if (job.step) serial_write(job.step->kind);
            serial_write(" reason=native-runner-not-implemented\n");
            continue;
        }
        ai_selected_step_index = job.index;
        fb_agent_refresh();
        if (job.step && network_text_equal(job.step->kind, "inspect")) {
            char result_path[64];
            if (agent_executor_run_local(&job, result_path, sizeof(result_path))) {
                serial_write("AI_NATIVE_INSPECT_COMPLETED path=");
                serial_write(result_path);
                serial_write(" workspace_files=");
                serial_u32(agent_workspace_count());
                serial_write(" workspace_bytes=");
                serial_u32(agent_workspace_total_size());
                serial_write("\n");
                serial_agent_progress("NATIVE_INSPECTION_DONE");
                continue;
            }
            (void)agent_plan_complete(job.index, 0);
            serial_write("AI_NATIVE_INSPECT_FAILED\n");
            return;
        }
        ai_active_job = job;
        ai_tcp_stage = 7;
        ai_tcp_connected = 0;
        ai_tcp_syn_sent = 0;
        ai_tcp_local_port = (uint16_t)(49200u + job.index);
        ai_tcp_remote_sequence = 0;
        ai_tcp_local_sequence = 0x14120010u + (job.index * 0x100u);
        ai_http_response_length = 0;
        for (uint32_t clear_i = 0; clear_i < sizeof(ai_http_response); ++clear_i)
            ai_http_response[clear_i] = 0;
        serial_write("AI_NATIVE_TASK_INFERENCE_START id=");
        serial_write(job.step->id);
        serial_write(" kind=");
        serial_write(job.step->kind);
        serial_write("\n");
        serial_agent_progress("TASK_INFERENCE_STARTED");
        network_ai_tcp_connect();
        return;
    }
}

static int ollama_accept_chat_plan(void) {
    uint32_t entity_length = 0;
    if (!network_http_extract_body(ai_http_response, ai_http_response_length,
            ai_http_entity, sizeof(ai_http_entity), &entity_length)) {
        serial_write("OLLAMA_CHAT_HTTP_BODY_DECODE_FAILED\n");
        return 0;
    }
    if (!network_json_get_string(ai_http_entity, entity_length, "content",
            ai_ollama_chat_content, sizeof(ai_ollama_chat_content)))
        return 0;
    uint32_t content_length = 0;
    while (content_length < sizeof(ai_ollama_chat_content) &&
           ai_ollama_chat_content[content_length]) ++content_length;
    if (!network_json_get_string(ai_ollama_chat_content, content_length,
            "summary", ai_plan_summary, sizeof(ai_plan_summary)))
        return 0;
    int parsed = network_json_parse_plan_steps(ai_ollama_chat_content,
        content_length, ai_plan_steps,
        sizeof(ai_plan_steps) / sizeof(ai_plan_steps[0]));
    if (parsed <= 0) return 0;
    agent_plan_reset();
    for (int i = 0; i < parsed; ++i) {
        if (!agent_plan_add(ai_plan_steps[i].id, ai_plan_steps[i].kind,
                            ai_plan_steps[i].description)) {
            agent_plan_reset();
            return 0;
        }
    }
    if (!agent_plan_finalize()) {
        agent_plan_reset();
        return 0;
    }
    ai_plan_step_count = (uint32_t)parsed;
    ai_plan_received = 1;
    fb_progress(1, "OLLAMA INFERENCE COMPLETE - NATIVE PLAN READY", rgb(95, 210, 160));
    fb_progress(2, "AGENT PLAN SUMMARY", rgb(170, 205, 238));
    fb_progress(3, ai_plan_summary, rgb(95, 210, 160));
    fb_progress(4, "NATIVE AGENT TASK QUEUE", rgb(170, 205, 238));
    serial_write("OLLAMA_CHAT_PLAN_READY steps=");
    serial_u32(ai_plan_step_count);
    serial_write(" summary=");
    serial_write(ai_plan_summary);
    serial_write("\n");
    serial_agent_progress("PLAN_LOADED");
    for (uint32_t i = 0; i < ai_plan_step_count; ++i) {
        serial_agent_step(i, "PENDING", ai_plan_steps[i].id,
                          ai_plan_steps[i].kind, ai_plan_steps[i].description);
        fb_plan_step_render(i, "PENDING", ai_plan_steps[i].id,
                            ai_plan_steps[i].kind);
    }
    ollama_run_native_dispatcher();
    return 1;
}

static void ollama_start_selected_model(void) {
    ai_tcp_stage = 6;
    ai_tcp_connected = 0;
    ai_tcp_syn_sent = 0;
    /* Fresh 4-tuple: catalogue connection used port 49160. */
    ai_tcp_local_port = 49161u;
    ai_tcp_remote_sequence = 0;
    ai_tcp_local_sequence = 0x14106110u;
    ai_http_response_length = 0;
    for (uint32_t i = 0; i < sizeof(ai_http_response); ++i)
        ai_http_response[i] = 0;
    ai_plan_received = 0;
    serial_write("OLLAMA_CHAT_REQUEST_START model=");
    serial_write(ollama_models[ollama_selected_model]);
    serial_write("\n");
    fb_progress(1, "OLLAMA: REQUESTING INITIAL AGENT PLAN", rgb(235, 190, 90));
    network_ai_tcp_connect();
}

static void network_ai_tcp_connect(void) {
    if (ai_tcp_syn_sent || !router_mac_ready || !network_config.configured)
        return;
    int result = network_tcp_send(router_mac, network_config.address,
                                  ollama_server_ip, ai_tcp_local_port, ollama_server_port,
                                  ai_tcp_local_sequence, 0,
                                  NETWORK_TCP_SYN, 32768, 0, 0, 0x0144);
    serial_write("OLLAMA_TCP_SYN_TX stage=");
    serial_hex(ai_tcp_stage);
    serial_write(" local_port=");
    serial_hex(ai_tcp_local_port);
    serial_write(" local_isn=");
    serial_hex(ai_tcp_local_sequence);
    serial_write(" result=");
    serial_hex((uint64_t)(uint32_t)result);
    serial_write("\n");
    if (result > 0) ai_tcp_syn_sent = 1;
}

/* Complete a received proposal/inspection and request the next supported step. */
static void network_ai_advance_plan(void) {
    ai_tcp_stage = 5; /* Terminal until the next supported step is connected. */
    if (!agent_plan_complete(ai_selected_step_index, 1)) {
        serial_write("AI_AGENT_STEP_COMPLETION_FAILED\n");
        (void)audit_append(0u, AUDIT_EVENT_TASK_OUTCOME,
                           ai_plan_steps[ai_selected_step_index].id,
                           "completion-failed", AUDIT_STATUS_FAILURE,
                           -1, 0, 0u);
        return;
    }
    if (audit_append(0u, AUDIT_EVENT_TASK_OUTCOME,
                     ai_plan_steps[ai_selected_step_index].id,
                     "completed", AUDIT_STATUS_SUCCESS, 0, 0, 0u) != AUDIT_OK) {
        serial_write("AI_AUDIT_OUTCOME_RECORD_FAILED\n");
    }
    serial_agent_step(ai_selected_step_index, "DONE",
        ai_plan_steps[ai_selected_step_index].id,
        ai_plan_steps[ai_selected_step_index].kind,
        ai_plan_steps[ai_selected_step_index].description);
    serial_agent_progress("TASK_COMPLETED");

    uint32_t next_index = 0;
    const struct agent_plan_step *next_step = 0;
    int claim = agent_plan_claim_next(&next_index, &next_step);
    if (claim == 0) {
        serial_write("AI_PLAN_ALL_SUPPORTED_STEPS_COMPLETED\n");
        return;
    }
    if (claim < 0 || next_step == 0) {
        serial_write("AI_AGENT_NEXT_STEP_CLAIM_FAILED\n");
        return;
    }

    ai_selected_step_index = next_index;
    serial_agent_step(next_index, "RUNNING",
        next_step->id, next_step->kind, next_step->description);
    serial_agent_progress("TASK_STARTED");
    if (audit_append(0u, AUDIT_EVENT_TASK_IDENTITY, next_step->id,
                     next_step->kind, AUDIT_STATUS_PENDING, 0, 0, 0u) != AUDIT_OK) {
        serial_write("AI_AUDIT_TASK_RECORD_FAILED\n");
    }

    /* No native build/test executor exists yet. Keep such a step claimed. */
    if (network_text_equal(next_step->kind, "build") ||
        network_text_equal(next_step->kind, "test")) {
        (void)agent_plan_block(next_index);
        serial_agent_step(next_index, "BLOCKED: NO NATIVE JOB EXECUTOR",
            next_step->id, next_step->kind, next_step->description);
        serial_agent_progress("TASK_BLOCKED");
        if (audit_append(0u, AUDIT_EVENT_TASK_OUTCOME, next_step->id,
                         "blocked-no-native-job-executor", AUDIT_STATUS_REJECTED,
                         -2, 0, 0u) != AUDIT_OK) {
            serial_write("AI_AUDIT_OUTCOME_RECORD_FAILED\n");
        }
        return;
    }

    ai_task_requested = 0;
    ai_task_received = 0;
    ai_iteration_requested = 0;
    ai_iteration_received = 0;
    ai_iteration_file_count = 0;
    for (uint32_t i = 0; i < sizeof(ai_task_id); ++i) ai_task_id[i] = 0;
    for (uint32_t i = 0; i < sizeof(ai_task_kind); ++i) ai_task_kind[i] = 0;
    for (uint32_t i = 0; i < sizeof(ai_task_objective); ++i) ai_task_objective[i] = 0;
    for (uint32_t i = 0; i < sizeof(ai_task_context); ++i) ai_task_context[i] = 0;
    for (uint32_t i = 0; i < sizeof(ai_iteration_summary); ++i)
        ai_iteration_summary[i] = 0;

    ai_tcp_stage = 3;
    ai_tcp_connected = 0;
    ai_tcp_syn_sent = 0;
    ai_tcp_local_port = (uint16_t)(49157u + next_index);
    ai_tcp_remote_sequence = 0;
    ai_tcp_local_sequence = 0x14100010u + (next_index * 0x100u);
    ai_http_response_length = 0;
    for (uint32_t i = 0; i < sizeof(ai_http_response); ++i)
        ai_http_response[i] = 0;
    network_ai_tcp_connect();
}

static void network_dns_query(void) {
    static const uint8_t query[] = {
        0x01,0x41, 0x01,0x00, 0x00,0x01, 0x00,0x00,
        0x00,0x00, 0x00,0x00,
        7,'e','x','a','m','p','l','e',
        3,'c','o','m', 0x00, 0x00,0x01, 0x00,0x01
    };
    if (dns_query_sent || !dns_next_hop_mac_ready) return;
    if ((network_config.dns[0] | network_config.dns[1] |
         network_config.dns[2] | network_config.dns[3]) == 0) return;
    int result = network_udp_send(dns_next_hop_mac, network_config.address,
                                  network_config.dns, 53000, 53,
                                  query, sizeof(query), 0x0143);
    serial_write("DNS_QUERY_TX result=");
    serial_hex((uint64_t)(uint32_t)result);
    serial_write("\n");
    if (result > 0) dns_query_sent = 1;
}

static void network_poll(void) {
    int length = virtio_net_receive(network_rx_buffer,
                                    sizeof(network_rx_buffer));
    if (length <= 0) return;

    ++network_rx_packets;
    network_dhcp_process(network_rx_buffer, (uint32_t)length);
    uint8_t arp_sender_mac[6];
    uint8_t arp_sender_ip[4];
    if (network_config.configured &&
        network_arp_process(network_rx_buffer, (uint32_t)length,
                            network_config.address,
                            arp_sender_mac, arp_sender_ip)) {
        serial_write("ARP_REPLY_RX address=");
        serial_ipv4(arp_sender_ip);
        serial_write(" mac=");
        for (uint32_t i = 0; i < 6; ++i) {
            if (i != 0) serial_putc(':');
            serial_hex(arp_sender_mac[i]);
        }
        serial_write("\n");
        if (!router_mac_ready &&
            network_ip_equal(arp_sender_ip, network_config.gateway)) {
            for (uint32_t i = 0; i < 6; ++i) router_mac[i] = arp_sender_mac[i];
            router_mac_ready = 1;
            fb_progress(1, "NETWORK ROUTE: READY", rgb(95, 210, 160));
            network_icmp_ping_router();
            serial_write("NETWORK_ROUTE_READY_WAITING_FOR_AI_PROVIDER_SELECTION\n");
            if (!ai_provider_selection_active && command_equals(ai_provider_id, "OLLAMA")) {
                ai_tcp_stage = 0;
                ai_tcp_connected = 0;
                ai_tcp_syn_sent = 0;
                ai_tcp_local_port = 49160u;
                ai_tcp_remote_sequence = 0;
                ai_tcp_local_sequence = 0x14106010u;
                network_ai_tcp_connect();
            }
        }
        if (!dns_next_hop_mac_ready &&
            network_ip_equal(arp_sender_ip, dns_next_hop)) {
            for (uint32_t i = 0; i < 6; ++i)
                dns_next_hop_mac[i] = arp_sender_mac[i];
            dns_next_hop_mac_ready = 1;
            network_dns_query();
        }
    }
    uint8_t source_ip[4], destination_ip[4], protocol;
    const uint8_t *ip_payload;
    uint16_t ip_payload_length;
    if (network_ipv4_process(network_rx_buffer, (uint32_t)length,
                             source_ip, destination_ip, &protocol,
                             &ip_payload, &ip_payload_length)) {
        if (protocol == 1 && ip_payload_length >= 8 &&
            ip_payload[0] == 0 && ip_payload[1] == 0 &&
            ip_payload[4] == 0x01 && ip_payload[5] == 0x41 &&
            network_checksum(ip_payload, ip_payload_length) == 0) {
            serial_write("ICMP_ECHO_REPLY_RX address=");
            serial_ipv4(source_ip);
            serial_write("\n");
        } else if (protocol == 17) {
            uint16_t source_port, destination_port, udp_payload_length;
            const uint8_t *udp_payload;
            if (network_udp_process(source_ip, destination_ip, ip_payload,
                                    ip_payload_length, &source_port,
                                    &destination_port, &udp_payload,
                                    &udp_payload_length) &&
                source_port == 53 && destination_port == 53000) {
                int dns_result = network_dns_parse_a(udp_payload,
                                                      udp_payload_length,
                                                      0x0141,
                                                      dns_resolved_address);
                if (dns_result > 0 && !dns_name_resolved) {
                    dns_name_resolved = 1;
                    serial_write("DNS_A_RECORD example.com=");
                    serial_ipv4(dns_resolved_address);
                    serial_write("\n");
                } else if (dns_result < 0) {
                    serial_write("DNS_RESPONSE_INVALID\n");
                } else if (dns_result == 0) {
                    serial_write("DNS_RESPONSE_NO_A_RECORD\n");
                }
            }
        } else if (protocol == 6) {
            uint16_t source_port, destination_port, tcp_payload_length;
            uint32_t sequence, acknowledgement;
            uint8_t flags;
            const uint8_t *tcp_payload;
            if (network_tcp_process(source_ip, destination_ip, ip_payload,
                                    ip_payload_length, &source_port,
                                    &destination_port, &sequence,
                                    &acknowledgement, &flags, &tcp_payload,
                                    &tcp_payload_length)) {
                /* Pure ACKs are routine TCP flow control. Keep the serial
                 * trace focused on connection transitions and actual data. */
                if (tcp_payload_length != 0u ||
                    (flags & (NETWORK_TCP_SYN | NETWORK_TCP_FIN | NETWORK_TCP_RST)) != 0u) {
                    serial_write("TCP_PACKET_RX src_port=");
                    serial_hex(source_port);
                    serial_write(" dst_port=");
                    serial_hex(destination_port);
                    serial_write(" flags=");
                    serial_hex(flags);
                    serial_write(" seq=");
                    serial_hex(sequence);
                    serial_write(" ack=");
                    serial_hex(acknowledgement);
                    serial_write(" payload=");
                    serial_hex(tcp_payload_length);
                    serial_write("\n");
                }
                if (source_port == ollama_server_port && destination_port == ai_tcp_local_port &&
                    network_ip_equal(source_ip, ollama_server_ip)) {
                if (!ai_tcp_connected && ai_tcp_syn_sent &&
                    (flags & (NETWORK_TCP_SYN | NETWORK_TCP_ACK)) ==
                        (NETWORK_TCP_SYN | NETWORK_TCP_ACK) &&
                    acknowledgement == ai_tcp_local_sequence + 1u) {
                    ai_tcp_remote_sequence = sequence + 1u;
                    /* Complete the three-way handshake with a standalone ACK
                     * before preparing/sending HTTP. This is deliberately
                     * separate from the first data segment so a slow request
                     * builder cannot leave the peer retransmitting SYN-ACK. */
                    int handshake_ack_result = network_tcp_send(
                        router_mac, network_config.address,
                        ollama_server_ip, ai_tcp_local_port, ollama_server_port,
                        ai_tcp_local_sequence + 1u, ai_tcp_remote_sequence,
                        NETWORK_TCP_ACK, 32768, 0, 0, 0x0149);
                    serial_write("OLLAMA_TCP_HANDSHAKE_ACK_TX result=");
                    serial_hex((uint64_t)(uint32_t)handshake_ack_result);
                    serial_write(" stage=");
                    serial_hex(ai_tcp_stage);
                    serial_write("\n");
                    if (handshake_ack_result <= 0) {
                        serial_write("OLLAMA_TCP_HANDSHAKE_ACK_FAILED\n");
                        return;
                    }
                    static const uint8_t health_request[] =
                        "GET /api/tags HTTP/1.1\r\n"
                        "Host: 192.168.1.133:11434\r\n"
                        "Accept: application/json\r\n"
                        "Connection: close\r\n\r\n";
                    static const uint8_t session_request[] =
                        "POST /v1/sessions HTTP/1.1\r\n"
                        "Host: 10.0.2.2:8787\r\n"
                        "Content-Type: application/json\r\n"
                        "Content-Length: 111\r\n"
                        "Connection: close\r\n\r\n"
                        "{\"device_id\":\"project141-qemu\",\"inventory\":{\"architecture\":\"x86_64\",\"target_hardware\":{\"status\":\"not_probed\"}}}";
                    uint8_t plan_request[1200];
                    uint8_t task_request[1200];
                    const uint8_t *request = ai_tcp_stage == 0 ?
                        health_request : session_request;
                    uint16_t request_length = ai_tcp_stage == 0 ?
                        (uint16_t)(sizeof(health_request) - 1u) :
                        (uint16_t)(sizeof(session_request) - 1u);
                    if (ai_tcp_stage == 6) {
                        request_length = ollama_build_chat_request(
                            ai_ollama_chat_request, sizeof(ai_ollama_chat_request));
                        request = ai_ollama_chat_request;
                    } else if (ai_tcp_stage == 7) {
                        request_length = ollama_build_task_chat_request(
                            ai_ollama_chat_request, sizeof(ai_ollama_chat_request));
                        request = ai_ollama_chat_request;
                    }
                    if (ai_tcp_stage == 2) {
                        request_length = network_ai_build_plan_request(
                            plan_request, sizeof(plan_request));
                        request = plan_request;
                    } else if (ai_tcp_stage == 3) {
                        request_length = network_ai_build_task_request(
                            task_request, sizeof(task_request));
                        request = task_request;
                    }
                    if (ai_tcp_stage == 4) {
                        request_length = network_ai_build_iteration_request(
                            ai_iteration_request, sizeof(ai_iteration_request));
                        request = ai_iteration_request;
                    }
                    if (request_length == 0) {
                        serial_write(ai_tcp_stage == 4 ?
                            "AI_ITERATION_REQUEST_BUILD_FAILED\\n" :
                            "AI_GATEWAY_HTTP_REQUEST_BUILD_FAILED\\n");
                    }
                    int request_result = network_tcp_send_stream(
                        router_mac, network_config.address,
                        ollama_server_ip, ai_tcp_local_port, ollama_server_port,
                        ai_tcp_local_sequence + 1u, ai_tcp_remote_sequence,
                        NETWORK_TCP_ACK | NETWORK_TCP_PSH, 32768,
                        request, request_length, (uint16_t)(0x0145u + ai_tcp_stage));
                    if (request_result > 0) {
                        ai_tcp_local_sequence += 1u + request_length;
                        ai_tcp_connected = 1;
                        fb_progress(1, "OLLAMA: TCP CONNECTED", rgb(95, 210, 160));
                        serial_write("OLLAMA_TCP_CONNECTED port=11434\n");
                        if (ai_tcp_stage == 0)
                            serial_write("OLLAMA_HTTP_MODEL_CATALOG_REQUEST_TX\n");
                        else if (ai_tcp_stage == 6) {
                            serial_write("OLLAMA_HTTP_CHAT_REQUEST_TX bytes=");
                            serial_hex(request_length);
                            serial_write("\n");
                        } else if (ai_tcp_stage == 7) {
                            serial_write("AI_NATIVE_TASK_CHAT_REQUEST_TX bytes=");
                            serial_hex(request_length);
                            serial_write("\n");
                        } else if (ai_tcp_stage == 1)
                            serial_write("AI_GATEWAY_HTTP_SESSION_REQUEST_TX\n");
                        else if (ai_tcp_stage == 2) {
                            ai_plan_requested = 1;
                            fb_progress(3, "AI PLAN: REQUEST SENT - WAITING FOR MODEL", rgb(235, 190, 90));
                            serial_write("AI_GATEWAY_HTTP_PLAN_REQUEST_TX\n");
                        } else if (ai_tcp_stage == 3) {
                            ai_task_requested = 1;
                            fb_progress(20, "AI TASK: REQUEST SENT", rgb(235, 190, 90));
                            serial_write("AI_GATEWAY_HTTP_TASK_REQUEST_TX\n");
                        } else if (ai_tcp_stage == 4) {
                            ai_iteration_requested = 1;
                            fb_progress(23, "AI ITERATION: SOURCE SNAPSHOT SENT", rgb(235, 190, 90));
                            serial_write("AI_GATEWAY_HTTP_ITERATION_REQUEST_TX bytes=");
                            serial_hex(request_length);
                            serial_write("\n");
                        }
                    }
                } else if ((flags & NETWORK_TCP_RST) != 0) {
                    fb_progress(3, "AI PLAN: CONNECTION RESET - CHECK SERIAL LOG", rgb(240, 110, 110));
                    serial_write("AI_GATEWAY_TCP_RESET_RX stage=");
                    serial_hex(ai_tcp_stage);
                    serial_write(" port=");
                    serial_hex(ai_tcp_local_port);
                    serial_write("\n");
                    if (ai_tcp_stage == 7 && ai_active_job.step) {
                        (void)agent_plan_complete(ai_active_job.index, 0);
                        (void)audit_append(0u, AUDIT_EVENT_TASK_OUTCOME,
                            ai_active_job.step->id, "ollama-tcp-reset",
                            AUDIT_STATUS_FAILURE, -3, 0, 0u);
                        serial_write("AI_NATIVE_TASK_FAILED reason=tcp-reset id=");
                        serial_write(ai_active_job.step->id);
                        serial_write("\n");
                        serial_agent_progress("TASK_FAILED_TCP_RESET");
                        ai_tcp_stage = 5;
                    }
                    ai_tcp_connected = 0;
                    ai_tcp_syn_sent = 0;
                } else if (ai_tcp_connected) {
                    if (sequence != ai_tcp_remote_sequence) {
                        if (tcp_payload_length != 0 ||
                            (flags & NETWORK_TCP_FIN) != 0) {
                            serial_write(sequence < ai_tcp_remote_sequence ?
                                "AI_GATEWAY_TCP_DUPLICATE_SEGMENT\n" :
                                "AI_GATEWAY_TCP_OUT_OF_ORDER_SEGMENT\n");
                            (void)network_tcp_send(
                                router_mac, network_config.address,
                                ollama_server_ip, ai_tcp_local_port, ollama_server_port,
                                ai_tcp_local_sequence, ai_tcp_remote_sequence,
                                NETWORK_TCP_ACK, 32768, 0, 0, 0x0147);
                        }
                    } else {
                    if (tcp_payload_length != 0) {
                        uint32_t room = (uint32_t)sizeof(ai_http_response) -
                                        ai_http_response_length;
                        uint16_t copy = tcp_payload_length < room ?
                                        tcp_payload_length : (uint16_t)room;
                        for (uint32_t i = 0; i < copy; ++i)
                            ai_http_response[ai_http_response_length + i] =
                                (char)tcp_payload[i];
                        ai_http_response_length += copy;
                        serial_write("OLLAMA_HTTP_DATA_RX stage=");
                        serial_hex(ai_tcp_stage);
                        serial_write(" seq=");
                        serial_hex(sequence);
                        serial_write(" bytes=");
                        serial_hex(tcp_payload_length);
                        serial_write(" copied=");
                        serial_hex(copy);
                        serial_write(" total=");
                        serial_hex(ai_http_response_length);
                        serial_write("\n");
                        if (copy != tcp_payload_length)
                            serial_write("OLLAMA_HTTP_RESPONSE_BUFFER_FULL\n");
                        ai_tcp_remote_sequence += tcp_payload_length;
                        if (ai_tcp_stage == 6 &&
                            network_text_contains(ai_http_response,
                                ai_http_response_length, "HTTP/1.1 ")) {
                            uint32_t status_pos = 0;
                            while (status_pos + 9u < ai_http_response_length &&
                                   !(ai_http_response[status_pos] == '\r' &&
                                     ai_http_response[status_pos + 1u] == '\n'))
                                ++status_pos;
                            if (status_pos + 9u < ai_http_response_length) {
                                serial_write("OLLAMA_CHAT_HTTP_STATUS ");
                                for (uint32_t j = 9; j < status_pos; ++j)
                                    serial_putc(ai_http_response[j]);
                                serial_write("\n");
                            }
                        }
                        if (ai_tcp_stage == 2 &&
                            network_text_contains(ai_http_response,
                                ai_http_response_length, "HTTP/1.1 ")) {
                            uint32_t p = 0;
                            while (p + 9u < ai_http_response_length &&
                                   !(ai_http_response[p] == '\r' &&
                                     ai_http_response[p + 1u] == '\n')) ++p;
                            if (p + 9u < ai_http_response_length) {
                                serial_write("AI_GATEWAY_HTTP_STATUS ");
                                for (uint32_t j = 9; j < p; ++j)
                                    serial_putc(ai_http_response[j]);
                                serial_write("\n");
                            }
                        }
                        if (ai_tcp_stage == 0 &&
                            network_text_contains(ai_http_response,
                                ai_http_response_length, "HTTP/1.1 200")) {
                            ai_http_health_reported = 1;
                            fb_progress(1, "OLLAMA HTTP API REACHABLE", rgb(95, 210, 160));
                            serial_write("OLLAMA_HTTP_API_REACHABLE\n");
                        }
                        if (ai_tcp_stage == 1 && !ai_session_created &&
                            network_json_get_string(ai_http_response,
                                ai_http_response_length, "session_id",
                                ai_session_id, sizeof(ai_session_id)) &&
                            network_json_get_string(ai_http_response,
                                ai_http_response_length, "session_token",
                                ai_session_token, sizeof(ai_session_token))) {
                            ai_session_created = 1;
                            fb_progress(2, "AI SESSION: CREATED", rgb(95, 210, 160));
                            serial_write("AI_GATEWAY_SESSION_CREATED\n");
                        }
                        if (ai_tcp_stage == 2 && !ai_plan_received &&
                            network_http_response_complete(ai_http_response,
                                ai_http_response_length) &&
                            network_text_contains(ai_http_response,
                                ai_http_response_length, "\"execution_status\"") &&
                            network_text_contains(ai_http_response,
                                ai_http_response_length, "proposal_only") &&
                            network_text_contains(ai_http_response,
                                ai_http_response_length, "\"plan\"") &&
                            network_json_get_string(ai_http_response,
                                ai_http_response_length, "summary",
                                ai_plan_summary, sizeof(ai_plan_summary))) {
                            int parsed_steps = network_json_parse_plan_steps(
                                ai_http_response, ai_http_response_length,
                                ai_plan_steps, sizeof(ai_plan_steps) /
                                sizeof(ai_plan_steps[0]));
                            int queue_valid = parsed_steps > 0;
                            agent_plan_reset();
                            for (int step_i = 0; queue_valid && step_i < parsed_steps;
                                 ++step_i) {
                                queue_valid = agent_plan_add(
                                    ai_plan_steps[step_i].id,
                                    ai_plan_steps[step_i].kind,
                                    ai_plan_steps[step_i].description);
                            }
                            if (queue_valid && agent_plan_finalize()) {
                                ai_plan_received = 1;
                                ai_plan_step_count = (uint32_t)parsed_steps;
                            fb_progress(3, "AI PLAN: RECEIVED", rgb(95, 210, 160));
                            fb_progress(4, "PLAN SUMMARY:", rgb(170, 205, 238));
                            fb_progress(5, ai_plan_summary[0] ? ai_plan_summary :
                                        "SUMMARY UNAVAILABLE", rgb(95, 210, 160));
                            fb_progress(6, "PLAN STEPS:", rgb(170, 205, 238));
                            serial_write("AI_GATEWAY_PLAN_RECEIVED\n");
                            serial_write("AI_PLAN_SUMMARY ");
                            serial_write(ai_plan_summary[0] ? ai_plan_summary : "(empty)");
                            serial_write("\nAI_PLAN_STEP_COUNT ");
                            serial_u32(ai_plan_step_count);
                            serial_write("\n");
                            serial_write("[BOOT] PHASE 5/5 DONE: OLLAMA MODEL CATALOG\n");
                            serial_write("\n========== AGENT EXECUTION PLAN ==========\n");
                            serial_agent_progress("PLAN_LOADED");
                            for (uint32_t step_i = 0;
                                 step_i < ai_plan_step_count; ++step_i) {
                                serial_agent_step(step_i, "PENDING",
                                    ai_plan_steps[step_i].id,
                                    ai_plan_steps[step_i].kind,
                                    ai_plan_steps[step_i].description);
                                fb_plan_step_render(step_i, "PENDING",
                                    ai_plan_steps[step_i].id,
                                    ai_plan_steps[step_i].kind);
                            }
                            uint32_t selected_index = 0;
                            const struct agent_plan_step *selected_step = 0;
                            if (agent_plan_claim_next(&selected_index, &selected_step) == 1) {
                                ai_selected_step_index = selected_index;
                                serial_agent_step(selected_index, "RUNNING",
                                    selected_step->id, selected_step->kind,
                                    selected_step->description);
                                serial_agent_progress("TASK_STARTED");
                                if (audit_append(0u, AUDIT_EVENT_TASK_IDENTITY,
                                        selected_step->id, selected_step->kind,
                                        AUDIT_STATUS_PENDING, 0, 0, 0u) != AUDIT_OK) {
                                    serial_write("AI_AUDIT_TASK_RECORD_FAILED\n");
                                }
                                fb_progress(19, "CURRENT TASK DETAILS - FIRST STEP CLAIMED",
                                            rgb(95, 210, 160));
                            } else {
                                serial_write("AI_AGENT_TASK_SELECTION_FAILED\n");
                                fb_progress(19, "CURRENT TASK DETAILS - SELECTION FAILED",
                                            rgb(235, 110, 100));
                            }
                            } else {
                                serial_write("AI_PLAN_STEP_PARSE_FAILED\n");
                            }
                        }
                    }
                    if ((flags & NETWORK_TCP_FIN) != 0) {
                        serial_write("OLLAMA_TCP_FIN_RX stage=");
                        serial_hex(ai_tcp_stage);
                        serial_write(" response_bytes=");
                        serial_hex(ai_http_response_length);
                        serial_write("\n");
                        ++ai_tcp_remote_sequence;
                        /* TCP FIN consumes one sequence number and must be
                         * acknowledged before the dispatcher opens another
                         * Ollama connection. */
                        (void)network_tcp_send(
                            router_mac, network_config.address,
                            ollama_server_ip, ai_tcp_local_port, ollama_server_port,
                            ai_tcp_local_sequence, ai_tcp_remote_sequence,
                            NETWORK_TCP_ACK, 32768, 0, 0, 0x0148);
                        serial_write("OLLAMA_TCP_FIN_ACK_TX port=");
                        serial_hex(ai_tcp_local_port);
                        serial_write("\n");
                        if (ai_tcp_stage == 6) {
                            /* Retire the completed plan-request connection BEFORE
                             * accepting the plan: ollama_accept_chat_plan() starts
                             * the native dispatcher, which may immediately open the
                             * next TCP connection. Do not overwrite that new state
                             * after the dispatcher returns. */
                            ai_tcp_stage = 5;
                            ai_tcp_connected = 0;
                            ai_tcp_syn_sent = 0;
                            if (ollama_accept_chat_plan()) {
                                serial_write("OLLAMA_CHAT_RESPONSE_ACCEPTED\n");
                            } else {
                                fb_progress(1, "OLLAMA CHAT RESPONSE OR PLAN INVALID", rgb(240, 110, 110));
                                serial_write("OLLAMA_CHAT_PLAN_PARSE_FAILED bytes=");
                                serial_u32(ai_http_response_length);
                                serial_write("\n");
                                for (uint32_t i = 0; i < ai_http_response_length; ++i) {
                                    uint8_t ch = (uint8_t)ai_http_response[i];
                                    serial_putc((ch >= 32u && ch <= 126u) ? (char)ch : '.');
                                }
                                serial_write("\n");
                            }
                        } else if (ai_tcp_stage == 7) {
                            if (ollama_accept_task_result()) {
                                serial_write("AI_NATIVE_TASK_RESULT_ACCEPTED\n");
                            } else {
                                serial_write("AI_NATIVE_TASK_RESULT_REJECTED id=");
                                if (ai_active_job.step) serial_write(ai_active_job.step->id);
                                serial_write("\n");
                                if (ai_active_job.step)
                                    (void)agent_plan_complete(ai_active_job.index, 0);
                                serial_agent_progress("TASK_FAILED");
                            }
                            ai_tcp_stage = 5;
                            ai_tcp_connected = 0;
                            ai_tcp_syn_sent = 0;
                            ollama_run_native_dispatcher();
                        }
                        if (ai_tcp_stage == 0 && !ollama_models_loaded) {
                            if (ollama_parse_model_list()) {
                                ollama_render_model_list();
                            } else {
                                fb_progress(1, "OLLAMA MODEL CATALOG PARSE FAILED", rgb(240, 110, 110));
                                serial_write("OLLAMA_MODEL_CATALOG_PARSE_FAILED\\n");
                            }
                            /* Never fall back to the old host-gateway session flow. */
                            ai_tcp_stage = 5;
                            ai_tcp_connected = 0;
                            ai_tcp_syn_sent = 0;
                        }
                        if (ai_tcp_stage == 2 && !ai_plan_received) {
                            serial_write("AI_GATEWAY_HTTP_RESPONSE_FIN bytes=");
                            serial_hex(ai_http_response_length);
                            serial_write(" complete=");
                            serial_hex(network_http_response_complete(
                                ai_http_response, ai_http_response_length));
                            serial_write("\nAI_GATEWAY_HTTP_RESPONSE_BEGIN\n");
                            for (uint32_t dump_i = 0;
                                 dump_i < ai_http_response_length; ++dump_i) {
                                uint8_t ch = (uint8_t)ai_http_response[dump_i];
                                serial_putc((ch >= 32u && ch <= 126u) ?
                                            (char)ch : '.');
                            }
                            serial_write("\nAI_GATEWAY_HTTP_RESPONSE_END\n");
                        }
                        if (ai_tcp_stage == 4 && !ai_iteration_received) {
                            serial_write("AI_GATEWAY_ITERATION_RESPONSE bytes=");
                            serial_hex(ai_http_response_length);
                            serial_write(" complete=");
                            serial_hex(network_http_response_complete(
                                ai_http_response, ai_http_response_length));
                            serial_write("\nAI_GATEWAY_ITERATION_RESPONSE_BEGIN\n");
                            for (uint32_t dump_i = 0;
                                 dump_i < ai_http_response_length; ++dump_i) {
                                uint8_t ch = (uint8_t)ai_http_response[dump_i];
                                serial_putc((ch >= 32u && ch <= 126u) ?
                                            (char)ch : '.');
                            }
                            serial_write("\nAI_GATEWAY_ITERATION_RESPONSE_END\n");
                        }
                    }
                        if (ai_tcp_stage == 3 && !ai_task_received &&
                            network_http_response_complete(ai_http_response, ai_http_response_length) &&
                            network_text_contains(ai_http_response, ai_http_response_length, "\"execution_status\"") &&
                            network_text_contains(ai_http_response, ai_http_response_length, "proposal_only") &&
                            network_text_contains(ai_http_response, ai_http_response_length, "\"task\"") &&
                            network_json_get_string(ai_http_response, ai_http_response_length, "task_id", ai_task_id, sizeof(ai_task_id)) &&
                            network_text_equal(ai_task_id, ai_plan_steps[ai_selected_step_index].id) &&
                            network_json_get_string(ai_http_response, ai_http_response_length, "kind", ai_task_kind, sizeof(ai_task_kind)) &&
                            network_text_equal(ai_task_kind, ai_plan_steps[ai_selected_step_index].kind) &&
                            network_json_get_string(ai_http_response, ai_http_response_length, "objective", ai_task_objective, sizeof(ai_task_objective)) &&
                            network_json_get_string(ai_http_response, ai_http_response_length, "context", ai_task_context, sizeof(ai_task_context)) &&
                            network_json_get_string(ai_http_response, ai_http_response_length, "risk_level", ai_task_risk, sizeof(ai_task_risk)) &&
                            network_json_get_string(ai_http_response, ai_http_response_length, "execution_mode", ai_task_execution_mode, sizeof(ai_task_execution_mode)) &&
                            network_text_equal(ai_task_execution_mode, "proposal_only")) {
                            ai_task_received = 1;
                            serial_write("AI_GATEWAY_TASK_RECEIVED id=");
                            serial_write(ai_task_id);
                            serial_write(" verified_kind=");
                            serial_write(ai_task_kind);
                            serial_write(" ");
                            serial_write(ai_plan_steps[ai_selected_step_index].id);
                            serial_write(" kind=");
                            serial_write(ai_plan_steps[ai_selected_step_index].kind);
                            serial_write("\nAI_TASK_OBJECTIVE ");
                            serial_write(ai_task_objective);
                            serial_write("\nAI_TASK_RISK ");
                            serial_write(ai_task_risk);
                            serial_write("\nAI_TASK_EXECUTION_MODE ");
                            serial_write(ai_task_execution_mode);
                            serial_write("\nAI_TASK_CONTEXT ");
                            serial_write(ai_task_context);
                            serial_write("\n");
                            fb_progress(20, "NATIVE AGENT: TASK SPEC RECEIVED", rgb(95, 210, 160));
                            fb_progress(21, ai_task_objective, rgb(95, 210, 160));
                            fb_progress(22, "TASK MODE: PROPOSAL ONLY", rgb(235, 190, 90));
                        }
                    if (ai_tcp_stage == 4 && !ai_iteration_received &&
                        network_http_response_complete(ai_http_response,
                            ai_http_response_length) &&
                        network_text_contains(ai_http_response,
                            ai_http_response_length, "\"bounded_change_set\"") &&
                        network_json_get_string(ai_http_response,
                            ai_http_response_length, "summary",
                            ai_iteration_summary, sizeof(ai_iteration_summary))) {
                        uint32_t files_start = 0, files_end = 0;
                        if (network_json_find_array(ai_http_response,
                                ai_http_response_length, "files",
                                &files_start, &files_end)) {
                            uint32_t p = files_start + 1u;
                            uint32_t proposed_total = agent_workspace_total_size();
                            uint32_t proposed_new_files = 0;
                            uint8_t valid = 1;
                            ai_iteration_file_count = 0;
                            while (p < files_end - 1u) {
                                network_json_skip_space(ai_http_response,
                                    files_end, &p);
                                if (p >= files_end - 1u ||
                                    ai_http_response[p] == ']') break;
                                if (ai_http_response[p] == ',') { ++p; continue; }
                                if (ai_http_response[p] != '{' ||
                                    ai_iteration_file_count >= 5u) {
                                    valid = 0; break;
                                }
                                uint32_t object_end = network_json_compound_end(
                                    ai_http_response, files_end, p);
                                if (object_end == 0) { valid = 0; break; }
                                struct ai_iteration_proposal_file *proposal =
                                    &ai_iteration_files[ai_iteration_file_count];
                                uint32_t object_length = object_end - p;
                                if (!network_json_get_string(&ai_http_response[p],
                                        object_length, "path", proposal->path,
                                        sizeof(proposal->path)) ||
                                    !network_json_get_string(&ai_http_response[p],
                                        object_length, "content", proposal->content,
                                        sizeof(proposal->content))) {
                                    valid = 0; break;
                                }
                                proposal->size = 0;
                                while (proposal->size < sizeof(proposal->content) &&
                                       proposal->content[proposal->size] != 0)
                                    ++proposal->size;
                                if (!agent_workspace_path_valid(proposal->path) ||
                                    proposal->size > AGENT_WORKSPACE_MAX_FILE_SIZE) {
                                    valid = 0; break;
                                }
                                uint8_t found = 0;
                                for (uint32_t wi = 0; wi < agent_workspace_count(); ++wi) {
                                    const struct agent_workspace_file *current =
                                        agent_workspace_get(wi);
                                    if (current != 0 &&
                                        network_text_equal(current->path, proposal->path)) {
                                        proposed_total -= current->size;
                                        proposed_total += proposal->size;
                                        found = 1;
                                        break;
                                    }
                                }
                                if (!found) {
                                    ++proposed_new_files;
                                    proposed_total += proposal->size;
                                }
                                if (proposed_total > AGENT_WORKSPACE_MAX_TOTAL_SIZE ||
                                    agent_workspace_count() + proposed_new_files >
                                        AGENT_WORKSPACE_MAX_FILES) {
                                    valid = 0; break;
                                }
                                for (uint32_t prior = 0; prior < ai_iteration_file_count; ++prior)
                                    if (network_text_equal(ai_iteration_files[prior].path,
                                                           proposal->path))
                                        valid = 0;
                                if (!valid) break;
                                ++ai_iteration_file_count;
                                p = object_end;
                            }
                            if (valid && ai_iteration_file_count <= 5u) {
                                for (uint32_t pi = 0; pi < ai_iteration_file_count; ++pi) {
                                    if (!agent_workspace_put(
                                            ai_iteration_files[pi].path,
                                            ai_iteration_files[pi].content,
                                            ai_iteration_files[pi].size)) {
                                        valid = 0;
                                        break;
                                    }
                                }
                            }
                            if (valid) {
                                ai_iteration_received = 1;
                                serial_write("AI_GATEWAY_ITERATION_RECEIVED files=");
                                serial_hex(ai_iteration_file_count);
                                serial_write("\nAI_ITERATION_SUMMARY ");
                                serial_write(ai_iteration_summary);
                                if (ai_task_kind[0] == 'i' &&
                                    ai_task_kind[1] == 'n' &&
                                    ai_task_kind[2] == 's' &&
                                    ai_task_kind[3] == 'p' &&
                                    ai_task_kind[4] == 'e' &&
                                    ai_task_kind[5] == 'c' &&
                                    ai_task_kind[6] == 't' &&
                                    ai_task_kind[7] == 0) {
                                    uint32_t findings =
                                        audit_record_source_excerpts(ai_iteration_summary,
                                                                     ai_task_id);
                                    if (findings != 0u) {
                                        serial_write("\\nAI_AUDIT_SOURCE_FINDINGS_RECORDED=");
                                        serial_hex(findings);
                                        serial_write("\n");
                                    }
                                }
                                if (ai_iteration_file_count != 0) {
                                    uint32_t audit_summary_length = 0u;
                                    while (audit_summary_length < AUDIT_CONTENT_CAPACITY &&
                                           ai_iteration_summary[audit_summary_length] != 0)
                                        ++audit_summary_length;
                                    if (audit_append(0u, AUDIT_EVENT_RAM_PROPOSAL_ACCEPTED,
                                            ai_task_id, ai_task_kind, AUDIT_STATUS_SUCCESS,
                                            0, (const uint8_t *)ai_iteration_summary,
                                            audit_summary_length) != AUDIT_OK) {
                                        serial_write("AI_AUDIT_PROPOSAL_RECORD_FAILED\n");
                                    } else {
                                        serial_write("AI_AUDIT_PROPOSAL_RECORDED sequence=");
                                        serial_hex(audit_count());
                                        serial_write("\n");
                                    }
                                    serial_write("\nAI_ITERATION_APPLIED_TO_RAM_ONLY\n");
                                    serial_write("AI_WORKSPACE_FILES=");
                                    serial_hex(agent_workspace_count());
                                    serial_write(" bytes=");
                                    serial_hex(agent_workspace_total_size());
                                    serial_write("\n");
                                    fb_progress(23, "AI ITERATION: CHANGES IN RAM ONLY",
                                                rgb(95, 210, 160));
                                } else {
                                    serial_write("\nAI_ITERATION_NO_SOURCE_CHANGES\n");
                                    fb_progress(23, "AI ITERATION: NO SOURCE CHANGES",
                                                rgb(95, 210, 160));
                                }
                                fb_progress(24, ai_iteration_summary,
                                            rgb(95, 210, 160));
                            } else {
                                serial_write("AI_ITERATION_REJECTED INVALID_OR_UNSAFE_CHANGE\n");
                            }
                        }
                    }
                    if (tcp_payload_length != 0 ||
                        (flags & NETWORK_TCP_FIN) != 0) {
                        (void)network_tcp_send(
                            router_mac, network_config.address,
                            ollama_server_ip, ai_tcp_local_port, ollama_server_port,
                            ai_tcp_local_sequence, ai_tcp_remote_sequence,
                            NETWORK_TCP_ACK, 32768, 0, 0, 0x0146);
                    }
                    if ((flags & NETWORK_TCP_FIN) != 0 && ai_tcp_stage == 0 &&
                        ai_http_health_reported && !ai_session_request_started) {
                        ai_session_request_started = 1;
                        ai_tcp_stage = 1;
                        ai_tcp_connected = 0;
                        ai_tcp_syn_sent = 0;
                        ai_tcp_local_port = 49153;
                        ai_tcp_remote_sequence = 0;
                        ai_http_response_length = 0;
                        for (uint32_t i = 0; i < sizeof(ai_http_response); ++i)
                            ai_http_response[i] = 0;
                        network_ai_tcp_connect();
                    } else if ((flags & NETWORK_TCP_FIN) != 0 &&
                               ai_tcp_stage == 1 && ai_session_created &&
                               !ai_plan_requested) {
                        ai_tcp_stage = 2;
                        ai_tcp_connected = 0;
                        ai_tcp_syn_sent = 0;
                        ai_tcp_local_port = 49154;
                        ai_tcp_remote_sequence = 0;
                        ai_http_response_length = 0;
                        for (uint32_t i = 0; i < sizeof(ai_http_response); ++i)
                            ai_http_response[i] = 0;
                        network_ai_tcp_connect();
                    } else if ((flags & NETWORK_TCP_FIN) != 0 &&
                               ai_tcp_stage == 2 && ai_plan_received &&
                               !ai_task_requested) {
                        ai_tcp_stage = 3;
                        ai_tcp_connected = 0;
                        ai_tcp_syn_sent = 0;
                        ai_tcp_local_port = 49155;
                        ai_tcp_remote_sequence = 0;
                        ai_http_response_length = 0;
                        for (uint32_t i = 0; i < sizeof(ai_http_response); ++i)
                            ai_http_response[i] = 0;
                        network_ai_tcp_connect();
                    } else if ((flags & NETWORK_TCP_FIN) != 0 &&
                               ai_tcp_stage == 3 && ai_task_received &&
                               !ai_iteration_requested) {
                        ai_tcp_stage = 4;
                        ai_tcp_connected = 0;
                        ai_tcp_syn_sent = 0;
                        /* Give every plan step a fresh TCP 4-tuple and ISN.
                         * The minimal stack does not implement TIME_WAIT, so
                         * reusing the iteration port can collide with the
                         * previous connection at the gateway/NAT. */
                        ai_tcp_local_port = (uint16_t)(49200u +
                            ai_selected_step_index);
                        ai_tcp_remote_sequence = 0;
                        ai_tcp_local_sequence = 0x14110010u +
                            (ai_selected_step_index * 0x100u);
                        ai_http_response_length = 0;
                        for (uint32_t i = 0; i < sizeof(ai_http_response); ++i)
                            ai_http_response[i] = 0;
                        network_ai_tcp_connect();
                    } else if ((flags & NETWORK_TCP_FIN) != 0 &&
                               ai_tcp_stage == 4 && ai_iteration_received) {
                        network_ai_advance_plan();
                    } else if ((flags & NETWORK_TCP_FIN) != 0 &&
                               ai_tcp_stage == 3 && !ai_task_received) {
                        int response_complete = network_http_response_complete(
                            ai_http_response, ai_http_response_length);
                        serial_write("AI_GATEWAY_TASK_RESPONSE_FIN bytes=");
                        serial_hex(ai_http_response_length);
                        serial_write(" complete=");
                        serial_hex((uint64_t)(uint32_t)response_complete);
                        serial_write("\nAI_GATEWAY_TASK_HTTP_RESPONSE_BEGIN\n");
                        for (uint32_t dump_i = 0;
                             dump_i < ai_http_response_length; ++dump_i) {
                            uint8_t ch = (uint8_t)ai_http_response[dump_i];
                            serial_putc((ch >= 32u && ch <= 126u) ?
                                        (char)ch : '.');
                        }
                        serial_write("\nAI_GATEWAY_TASK_HTTP_RESPONSE_END\n");
                        fb_progress(20, "AI TASK: RESPONSE NOT ACCEPTED", rgb(235, 110, 100));
                    }
                    }
                }
                }
            }
        }
    }
    if (network_rx_packets <= 16) {
        uint16_t ether_type = 0;
        if (length >= 14) {
            ether_type = (uint16_t)(((uint16_t)network_rx_buffer[12] << 8) |
                                    network_rx_buffer[13]);
        }
        serial_write("VIRTIO_NET_RX_FRAME count=");
        serial_hex(network_rx_packets);
        serial_write(" length=");
        serial_hex((uint64_t)length);
        serial_write(" ethertype=");
        serial_hex(ether_type);
        serial_write("\n");
    }
}

static uint8_t keyboard_irq_reported;

static void keyboard_poll(void) {
    if (!framebuffer_active) return;
    while (keyboard_tail != keyboard_head) {
        uint8_t scan = keyboard_queue[keyboard_tail];
        keyboard_tail = (uint8_t)((keyboard_tail + 1u) & 127u);
        if (!keyboard_irq_reported) {
            keyboard_irq_reported = 1;
            serial_write("PS2_IRQ1_DELIVERED\n");
        }
        keyboard_process_scancode(scan);
    }
}

static uint32_t rgb(uint8_t red, uint8_t green, uint8_t blue) {
    const struct limine_framebuffer *mode =
        framebuffer_request.response->framebuffers[0];
    uint32_t value = 0;
    if (mode->red_mask_size != 0)
        value |= ((uint32_t)(red >> (8 - mode->red_mask_size))) << mode->red_mask_shift;
    if (mode->green_mask_size != 0)
        value |= ((uint32_t)(green >> (8 - mode->green_mask_size))) << mode->green_mask_shift;
    if (mode->blue_mask_size != 0)
        value |= ((uint32_t)(blue >> (8 - mode->blue_mask_size))) << mode->blue_mask_shift;
    return value;
}

static void fb_fill(uint64_t x, uint64_t y, uint64_t width,
                    uint64_t height, uint32_t color) {
    if (x >= fb.width || y >= fb.height) return;
    if (width > fb.width - x) width = fb.width - x;
    if (height > fb.height - y) height = fb.height - y;
    for (uint64_t row = 0; row < height; ++row) {
        volatile uint32_t *dst = fb.pixels + (y + row) * fb.pitch_pixels + x;
        for (uint64_t col = 0; col < width; ++col) dst[col] = color;
    }
}

static void fb_char(uint64_t x, uint64_t y, char ch, uint32_t color) {
    if (ch >= 'a' && ch <= 'z') ch = (char)(ch - 'a' + 'A');
    if (ch == ' ') return;
    uint32_t index = 0;
    while (font_chars[index] != '\0' && font_chars[index] != ch) ++index;
    if (font_chars[index] == '\0') index = (uint32_t)(sizeof(font_columns) / sizeof(font_columns[0])) - 1;
    for (uint32_t col = 0; col < 5; ++col) {
        for (uint32_t row = 0; row < 7; ++row) {
            if ((font_columns[index][col] & (1u << row)) != 0)
                fb_fill(x + col * fb.scale, y + row * fb.scale,
                        fb.scale, fb.scale, color);
        }
    }
}

static void fb_text(uint64_t x, uint64_t y, const char *text, uint32_t color) {
    while (*text != '\0') {
        fb_char(x, y, *text++, color);
        x += 6 * fb.scale;
    }
}

static int fb_console_init(void) {
    if (framebuffer_request.response == 0 ||
        framebuffer_request.response->framebuffer_count == 0 ||
        framebuffer_request.response->framebuffers == 0) return 0;

    const struct limine_framebuffer *mode =
        framebuffer_request.response->framebuffers[0];
    if (mode == 0 || mode->address == 0 || mode->bpp != 32 ||
        mode->memory_model != LIMINE_FRAMEBUFFER_RGB ||
        mode->width < 320 || mode->height < 200 ||
        mode->pitch < mode->width * sizeof(uint32_t) ||
        (mode->pitch % sizeof(uint32_t)) != 0) return 0;

    fb.pixels = (volatile uint32_t *)mode->address;
    fb.width = mode->width;
    fb.height = mode->height;
    fb.pitch_pixels = mode->pitch / sizeof(uint32_t);
    fb.scale = (mode->width >= 2560 && mode->height >= 1440) ? 2 : 1;
    fb.background = rgb(10, 17, 30);
    fb.foreground = rgb(220, 230, 242);

    fb_fill(0, 0, fb.width, fb.height, fb.background);
    fb_fill(0, 0, fb.width, 92 * fb.scale, rgb(20, 48, 82));
    fb_fill(24 * fb.scale, 82 * fb.scale,
            fb.width - 48 * fb.scale, 2 * fb.scale, rgb(49, 130, 206));

    fb_text(24 * fb.scale, 20 * fb.scale, "PROJECT141", rgb(255, 255, 255));
    fb_text(24 * fb.scale, 48 * fb.scale, "X86-64 BOOT ENVIRONMENT", rgb(170, 205, 238));
    fb_text(24 * fb.scale, 116 * fb.scale, "KERNEL STARTED", rgb(95, 210, 160));
    return 1;
}

static void fb_u64(uint64_t x, uint64_t y, uint64_t value, uint32_t color) {
    char digits[21];
    uint32_t count = 0;
    do {
        digits[count++] = (char)('0' + (value % 10));
        value /= 10;
    } while (value != 0 && count < sizeof(digits));
    for (uint32_t i = 0; i < count; ++i)
        fb_char(x + i * 6 * fb.scale, y, digits[count - i - 1], color);
}

static void fb_show_boot_info(void) {
    if (fb.pixels == 0) return;
    const uint32_t label = rgb(135, 165, 198);
    const uint32_t value = fb.foreground;
    const uint32_t accent = rgb(95, 210, 160);
    uint64_t x = 24 * fb.scale;
    uint64_t y = 132 * fb.scale;
    uint64_t line = 24 * fb.scale;

    fb_text(x, y, "BOOTLOADER", label);
    if (bootloader_request.response != 0) {
        fb_text(x + 150 * fb.scale, y, bootloader_request.response->name, value);
        fb_text(x + 150 * fb.scale + 90 * fb.scale, y,
                bootloader_request.response->version, value);
    } else {
        fb_text(x + 150 * fb.scale, y, "UNAVAILABLE", value);
    }

    y += line;
    fb_text(x, y, "FIRMWARE", label);
    if (firmware_request.response != 0 &&
        firmware_request.response->firmware_type == LIMINE_FIRMWARE_TYPE_X86BIOS) {
        fb_text(x + 150 * fb.scale, y, "LEGACY BIOS", value);
    } else if (firmware_request.response != 0 &&
               firmware_request.response->firmware_type == LIMINE_FIRMWARE_TYPE_EFI64) {
        fb_text(x + 150 * fb.scale, y, "UEFI X64", value);
    } else {
        fb_text(x + 150 * fb.scale, y, "OTHER OR UNKNOWN", value);
    }

    y += line;
    fb_text(x, y, "MEMORY MAP ENTRIES", label);
    if (memmap_request.response != 0)
        fb_u64(x + 150 * fb.scale, y,
               memmap_request.response->entry_count, value);
    else
        fb_text(x + 150 * fb.scale, y, "UNAVAILABLE", value);

    y += line;
    fb_text(x, y, "SERIAL CONSOLE", label);
    fb_text(x + 150 * fb.scale, y, "COM1 115200 8N1", value);

    y += 28 * fb.scale;
    fb_fill(x, y, fb.width - 48 * fb.scale, 1 * fb.scale,
            rgb(49, 72, 99));
    y += 14 * fb.scale;
    fb_text(x, y, "BOOT ENVIRONMENT READY - LIVE STATUS BELOW", accent);

    fb_text(x, fb.height - 28 * fb.scale,
            "FRAMEBUFFER ACTIVE - SERIAL COM1 ACTIVE", label);
}

__attribute__((noreturn))
void _start(void) {
    __asm__ volatile ("cli");
    serial_init();
    serial_write("\nProject141 x86-64 kernel\n");
    idt_init();
    serial_write("IDT_EXCEPTIONS_READY (vectors 0-31)\n");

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

    if (workspace_module_request.response == 0 ||
        workspace_module_request.response->module_count == 0 ||
        workspace_module_request.response->modules == 0 ||
        workspace_module_request.response->modules[0] == 0 ||
        workspace_module_request.response->modules[0]->address == 0 ||
        workspace_module_request.response->modules[0]->size >
            AGENT_WORKSPACE_MAX_TOTAL_SIZE + 4096u ||
        !agent_workspace_load(
            (const uint8_t *)workspace_module_request.response->modules[0]->address,
            (uint32_t)workspace_module_request.response->modules[0]->size)) {
        serial_write("AI_WORKSPACE_MODULE_INVALID_OR_MISSING\n");
    } else {
        serial_write("AI_WORKSPACE_MODULE_LOADED files=");
        serial_hex(agent_workspace_count());
        serial_write(" source_bytes=");
        serial_hex(agent_workspace_total_size());
        serial_write(" module_bytes=");
        serial_hex(workspace_module_request.response->modules[0]->size);
        serial_write("\n");
        for (uint32_t workspace_i = 0;
             workspace_i < agent_workspace_count(); ++workspace_i) {
            const struct agent_workspace_file *workspace_file =
                agent_workspace_get(workspace_i);
            serial_write("AI_WORKSPACE_FILE path=");
            serial_write(workspace_file->path);
            serial_write(" bytes=");
            serial_hex(workspace_file->size);
            serial_write("\n");
        }
    }

    audit_reset();
    struct audit_record audit_boot_record;
    if (audit_append(0u, AUDIT_EVENT_TASK_IDENTITY, "boot", "kernel-start",
                     AUDIT_STATUS_SUCCESS, 0, 0, 0u) != AUDIT_OK ||
        audit_count() != 1u ||
        audit_read(0u, &audit_boot_record) != AUDIT_OK ||
        audit_boot_record.sequence != 1u) {
        serial_write("AI_AUDIT_SELFTEST_FAILED\n");
        for (;;) __asm__ volatile ("cli; hlt");
    }
    serial_write("AI_AUDIT_READY records=");
    serial_hex(audit_count());
    serial_write(" capacity=");
    serial_hex(AUDIT_MAX_RECORDS);
    serial_write(" record_bytes=");
    serial_hex(sizeof(struct audit_record));
    serial_write("\n");

    serial_write("\n[BOOT] PHASE 1/5 START: PHYSICAL AND VIRTUAL MEMORY\n");
    if (pmm_init(memmap_request.response) != 0) {
        serial_write("PMM_INIT_FAILED\n");
        for (;;) __asm__ volatile ("cli; hlt");
    }
    serial_write("PMM_READY managed_pages=");
    serial_hex(pmm_managed_pages());
    serial_write(" free_pages=");
    serial_hex(pmm_free_pages());
    serial_write(" max_phys=");
    serial_hex(PMM_MAX_PHYS);
    serial_write("\n");

    uint64_t pmm_free_before = pmm_free_pages();
    uint64_t pmm_page_a = pmm_alloc_page();
    uint64_t pmm_page_b = pmm_alloc_page();
    if (pmm_page_a == 0 || pmm_page_b == 0 ||
        pmm_page_a == pmm_page_b ||
        (pmm_page_a & (PMM_PAGE_SIZE - 1)) != 0 ||
        (pmm_page_b & (PMM_PAGE_SIZE - 1)) != 0 ||
        !pmm_free_page(pmm_page_a) ||
        !pmm_free_page(pmm_page_b) ||
        pmm_free_pages() != pmm_free_before) {
        serial_write("PMM_SELFTEST_FAILED\n");
        for (;;) __asm__ volatile ("cli; hlt");
    }
    serial_write("PMM_SELFTEST_OK\n");

    if (hhdm_request.response == 0 ||
        vmm_init(hhdm_request.response->offset) != 0) {
        serial_write("VMM_INIT_FAILED\n");
        for (;;) __asm__ volatile ("cli; hlt");
    }
    serial_write("VMM_READY virtual_base=");
    serial_hex(vmm_virtual_base());
    serial_write(" hhdm_offset=");
    serial_hex(hhdm_request.response->offset);
    serial_write("\n");

    uint64_t vmm_test_page = pmm_alloc_page();
    uint64_t vmm_test_virtual = vmm_virtual_base();
    if (vmm_test_page == 0 ||
        !vmm_map_page(vmm_test_virtual, vmm_test_page, VMM_PAGE_WRITABLE)) {
        serial_write("VMM_SELFTEST_FAILED\n");
        for (;;) __asm__ volatile ("cli; hlt");
    }
    volatile uint64_t *vmm_test_pointer =
        (volatile uint64_t *)(uintptr_t)vmm_test_virtual;
    const uint64_t vmm_test_pattern = 0x504A313431564D4DULL;
    vmm_test_pointer[0] = vmm_test_pattern;
    uint64_t vmm_translated = 0;
    if (vmm_test_pointer[0] != vmm_test_pattern ||
        !vmm_translate(vmm_test_virtual, &vmm_translated) ||
        vmm_translated != vmm_test_page ||
        !vmm_unmap_page(vmm_test_virtual, 0) ||
        !pmm_free_page(vmm_test_page)) {
        serial_write("VMM_SELFTEST_FAILED\n");
        for (;;) __asm__ volatile ("cli; hlt");
    }
    serial_write("VMM_SELFTEST_OK\n");
    serial_write("[BOOT] PHASE 1/5 DONE: MEMORY, PAGING AND HEAP\n");

    if (hhdm_request.response == 0 || rsdp_request.response == 0) {
        serial_write("ACPI_REQUEST_MISSING\n");
        for (;;) __asm__ volatile ("cli; hlt");
    }
    serial_write("\n[BOOT] PHASE 2/5 START: ACPI AND INTERRUPT TOPOLOGY\n");
    serial_write("ACPI_INIT_START RSDP_PHYS=");
    serial_hex((uint64_t)(uintptr_t)rsdp_request.response->address);
    serial_write(" HHDM=");
    serial_hex(hhdm_request.response->offset);
    serial_write("\n");
    if (acpi_init((uint64_t)(uintptr_t)rsdp_request.response->address,
                  hhdm_request.response->offset) != 0 ||
        !acpi_get_platform_info()->has_madt) {
        serial_write("ACPI_INIT_FAILED\n");
        for (;;) __asm__ volatile ("cli; hlt");
    }
    const struct acpi_platform_info *acpi_info = acpi_get_platform_info();
    serial_write("ACPI_READY MADT=1 LAPIC=");
    serial_hex(acpi_info->local_apic_address);
    serial_write(" CPUS=");
    serial_hex(acpi_info->processor_count);
    serial_write(" IOAPICS=");
    serial_hex(acpi_info->io_apic_count);
    serial_write(" ISOS=");
    serial_hex(acpi_info->interrupt_override_count);
    serial_write(" PIC_COMPAT=");
    serial_hex(acpi_info->has_legacy_pic);
    serial_write("\n");
    serial_write("ACPI_MADT_READY\n");
    serial_write("[BOOT] PHASE 2/5 DONE: ACPI AND INTERRUPT TOPOLOGY\n");

    serial_write("\n[BOOT] PHASE 3/5 START: PCI DEVICE DISCOVERY\n");
    if (pci_init() != 0) {
        serial_write("PCI_INIT_FAILED\n");
        for (;;) __asm__ volatile ("cli; hlt");
    }
    const struct pci_scan_info *pci_info = pci_get_scan_info();
    serial_write("PCI_SCAN_READY devices=");
    serial_hex(pci_info->device_count);
    serial_write(" network_controllers=");
    serial_hex(pci_info->network_controller_count);
    serial_write(" virtio_net=");
    serial_hex(pci_info->virtio_network_count);
    serial_write(" storage_controllers=");
    serial_hex(pci_info->storage_controller_count);
    serial_write(" virtio_block=");
    serial_hex(pci_info->virtio_block_count);
    serial_write(" ahci=");
    serial_hex(pci_info->ahci_controller_count);
    serial_write("\n");
    serial_write("[BOOT] PHASE 3/5 DONE: PCI DEVICE DISCOVERY\n");
    serial_write("[BOOT] PHASE 4/5 START: STORAGE DEVICE DISCOVERY\n");
    if (pci_info->has_virtio_block) {
        const struct pci_device_info *block = &pci_info->first_virtio_block;
        serial_write("VIRTIO_BLOCK_FOUND BDF=");
        serial_hex(((uint64_t)block->bus << 8) |
                   ((uint64_t)block->device << 3) | block->function);
        serial_write(" vendor=");
        serial_hex(block->vendor_id);
        serial_write(" device=");
        serial_hex(block->device_id);
        serial_write(" class=");
        serial_hex(((uint64_t)block->class_code << 16) |
                   ((uint64_t)block->subclass << 8) |
                   block->programming_interface);
        serial_write("\n");
    } else {
        serial_write("VIRTIO_BLOCK_NOT_FOUND\n");
    }
    if (pci_info->has_ahci_controller) {
        const struct pci_device_info *ahci = &pci_info->first_ahci_controller;
        serial_write("AHCI_CONTROLLER_FOUND BDF=");
        serial_hex(((uint64_t)ahci->bus << 8) |
                   ((uint64_t)ahci->device << 3) | ahci->function);
        serial_write(" vendor=");
        serial_hex(ahci->vendor_id);
        serial_write(" device=");
        serial_hex(ahci->device_id);
        serial_write("\n");
    } else {
        serial_write("AHCI_CONTROLLER_NOT_FOUND\n");
    }
    if (pci_info->has_virtio_network) {
        const struct pci_device_info *net = &pci_info->first_virtio_network;
        serial_write("VIRTIO_NET_FOUND BDF=");
        serial_hex(((uint64_t)net->bus << 8) |
                   ((uint64_t)net->device << 3) | net->function);
        serial_write(" vendor=");
        serial_hex(net->vendor_id);
        serial_write(" device=");
        serial_hex(net->device_id);
        serial_write(" class=");
        serial_hex(((uint64_t)net->class_code << 16) |
                   ((uint64_t)net->subclass << 8) |
                   net->programming_interface);
        serial_write("\n");
    } else {
        serial_write("VIRTIO_NET_NOT_FOUND\n");
    }

    if (pci_info->has_virtio_block) {
        int block_result = virtio_blk_init(&pci_info->first_virtio_block,
                                           hhdm_request.response->offset);
        if (block_result == 0) {
            const struct virtio_blk_info *block = virtio_blk_get_info();
            serial_write("VIRTIO_BLOCK_READY IO_BASE=");
            serial_hex(block->io_base);
            serial_write(" QUEUE=");
            serial_hex(block->queue_size);
            serial_write(" CAPACITY_SECTORS=");
            serial_hex(block->capacity_sectors);
            serial_write("\n");
            static uint8_t storage_probe[512];
            static uint8_t storage_probe_lba1[512];
            int read_result = virtio_blk_read_sector(0, storage_probe);
            int read_lba1_result = virtio_blk_read_sector(1, storage_probe_lba1);
            if (read_result == 0) {
                uint32_t nonzero = 0;
                for (uint32_t i = 0; i < sizeof(storage_probe); ++i)
                    if (storage_probe[i] != 0) ++nonzero;
                serial_write("VIRTIO_BLOCK_LBA0_READ_OK bytes=0x200 nonzero=");
                serial_hex(nonzero);
                serial_write("\n");
                if (read_lba1_result == 0) {
                    struct disk_inventory inventory;
                    if (disk_inventory_analyze(storage_probe, storage_probe_lba1,
                                               block->capacity_sectors,
                                               &inventory) == 0) {
                        serial_disk_inventory("virtio-blk", 0u, &inventory);
                    }
                } else {
                    serial_write("VIRTIO_BLOCK_LBA1_READ_FAILED code=");
                    serial_hex((uint64_t)(uint32_t)(-read_lba1_result));
                    serial_write("\n");
                }
            } else {
                serial_write("VIRTIO_BLOCK_LBA0_READ_FAILED code=");
                serial_hex((uint64_t)(uint32_t)(-read_result));
                serial_write("\n");
            }
        } else {
            serial_write("VIRTIO_BLOCK_INIT_FAILED code=");
            serial_hex((uint64_t)(uint32_t)(-block_result));
            serial_write("\n");
        }
    }

    if (pci_info->has_ahci_controller) {
        int ahci_result = ahci_init(&pci_info->first_ahci_controller,
                                    hhdm_request.response->offset);
        if (ahci_result == 0) {
            const struct ahci_controller_info *ahci = ahci_get_info();
            serial_write("AHCI_READY version=");
            serial_hex(ahci->version);
            serial_write(" implemented_ports=");
            serial_hex(ahci->implemented_ports);
            serial_write(" detected_sata=");
            serial_hex(ahci->detected_ports);
            serial_write(" identified=");
            serial_hex(ahci->identified_ports);
            serial_write("\n");
            static uint8_t ahci_inventory_lba0[512];
            static uint8_t ahci_inventory_lba1[512];
            for (uint32_t i = 0; i < AHCI_MAX_PORTS; ++i) {
                const struct ahci_port_info *port = &ahci->ports[i];
                if (!port->present) continue;
                serial_write("AHCI_PORT port=");
                serial_hex(port->port_number);
                serial_write(" identified=");
                serial_hex(port->identified);
                serial_write(" sectors=");
                serial_hex(port->capacity_sectors);
                serial_write(" model=");
                serial_write(port->model);
                serial_write(" serial=");
                serial_write(port->serial);
                serial_write("\n");

                /*
                 * Inventory every identified AHCI disk, not just port 0.
                 * This is strictly read-only: only LBA 0 and LBA 1 are read.
                 * An unpartitioned result is not evidence that any other
                 * sector is unused or safe for a journal.
                 */
                if (port->identified && port->capacity_sectors > 1u) {
                    int lba0_result = ahci_read_sector(
                        port->port_number, 0u, ahci_inventory_lba0);
                    int lba1_result = ahci_read_sector(
                        port->port_number, 1u, ahci_inventory_lba1);
                    if (lba0_result == 0 && lba1_result == 0) {
                        struct disk_inventory inventory;
                        if (disk_inventory_analyze(
                                ahci_inventory_lba0, ahci_inventory_lba1,
                                port->capacity_sectors, &inventory) == 0) {
                            serial_disk_inventory("ahci", port->port_number,
                                                  &inventory);
                        }
                    } else {
                        serial_write("AHCI_DISK_INVENTORY_READ_FAILED port=");
                        serial_hex(port->port_number);
                        serial_write(" lba0=");
                        serial_hex((uint64_t)(uint32_t)(-lba0_result));
                        serial_write(" lba1=");
                        serial_hex((uint64_t)(uint32_t)(-lba1_result));
                        serial_write("\n");
                    }
                }
            }
            static uint8_t ahci_probe[512];
            static uint8_t ahci_lba0[512];
            static uint8_t ahci_lba1[512];
            int ahci_lba0_result = ahci_read_sector(0u, 0u, ahci_lba0);
            int ahci_lba1_result = ahci_read_sector(0u, 1u, ahci_lba1);
            if (ahci_lba0_result == 0 && ahci_lba1_result == 0) {
                struct disk_inventory inventory;
                if (disk_inventory_analyze(ahci_lba0, ahci_lba1,
                                           ahci->ports[0].capacity_sectors,
                                           &inventory) == 0) {
                    serial_disk_inventory("ahci", 0u, &inventory);
                }
            } else {
                serial_write("AHCI_DISK_INVENTORY_READ_FAILED lba0=");
                serial_hex((uint64_t)(uint32_t)(-ahci_lba0_result));
                serial_write(" lba1=");
                serial_hex((uint64_t)(uint32_t)(-ahci_lba1_result));
                serial_write("\n");
            }
            int ahci_read_result = ahci_read_sector(0u, 7u, ahci_probe);
            static const char ahci_expected[] = "P141_AHCI_LBA7_READ_TEST";
#if defined(P141_ENABLE_AHCI_WRITE_TEST)
            static const char ahci_guard[] = "P141_AHCI_WRITE_TEST_GUARD";
#endif
            uint32_t ahci_marker_ok = (ahci_read_result == 0);
            for (uint32_t j = 0; ahci_marker_ok &&
                 j < sizeof(ahci_expected) - 1u; ++j) {
                if (ahci_probe[j] != (uint8_t)ahci_expected[j])
                    ahci_marker_ok = 0;
            }
            if (ahci_marker_ok) {
                serial_write("AHCI_LBA7_READ_OK bytes=0x200 marker=1\\n");
            } else {
                serial_write("AHCI_LBA7_READ_UNMARKED read_code=");
                serial_hex((uint64_t)(uint32_t)(-ahci_read_result));
                serial_write(" marker=0 write_test=skipped\\n");
            }
#if defined(P141_ENABLE_AHCI_WRITE_TEST)
            /*
             * This code exists only in an explicitly requested test build.
             * The disposable QEMU fixture must carry both signatures before
             * the known test sector LBA 8 can be overwritten.
             */
            uint32_t ahci_guard_ok = ahci_marker_ok;
            for (uint32_t j = 0; ahci_guard_ok &&
                 j < sizeof(ahci_guard) - 1u; ++j) {
                if (ahci_probe[128u + j] != (uint8_t)ahci_guard[j])
                    ahci_guard_ok = 0;
            }
            if (ahci_guard_ok) {
#if defined(P141_ENABLE_STORAGE_JOURNAL_TEST)
                run_storage_journal_test(0u);
#endif
                static uint8_t write_pattern[512];
                for (uint32_t j = 0; j < sizeof(write_pattern); ++j)
                    write_pattern[j] = (uint8_t)(0xa5u ^ (uint8_t)j);
                int write_result = ahci_write_sector(0u, 8u, write_pattern);
                int verify_result = (write_result == 0)
                    ? ahci_read_sector(0u, 8u, ahci_probe) : -99;
                uint32_t matches = (verify_result == 0);
                for (uint32_t j = 0; matches && j < sizeof(write_pattern); ++j) {
                    if (ahci_probe[j] != write_pattern[j]) matches = 0;
                }
                if (matches) {
                    serial_write("AHCI_LBA8_WRITE_READ_OK bytes=0x200\n");
                } else {
                    serial_write("AHCI_LBA8_WRITE_READ_FAILED write_code=");
                    serial_hex((uint64_t)(uint32_t)(-write_result));
                    serial_write(" verify_code=");
                    serial_hex((uint64_t)(uint32_t)(-verify_result));
                    serial_write("\n");
                }
            } else {
                serial_write("AHCI_WRITE_TEST_SKIPPED reason=no-disposable-image-guard\n");
            }
#else
            serial_write("AHCI_WRITE_TEST_SKIPPED reason=build-disabled\n");
#endif
        } else {
            serial_write("AHCI_INIT_FAILED code=");
            serial_hex((uint64_t)(uint32_t)(-ahci_result));
            serial_write("\n");
        }
    } else {
        serial_write("AHCI_NOT_FOUND\n");
    }

    serial_write("[BOOT] PHASE 4/5 DONE: STORAGE DEVICE DISCOVERY\n");
    serial_write("[BOOT] PHASE 5/5 START: NETWORK, OLLAMA AND AGENT\n");
    if (pci_info->has_virtio_network) {
        int net_result = virtio_net_init(&pci_info->first_virtio_network,
                                        hhdm_request.response->offset);
        if (net_result == 0) {
            const struct virtio_net_info *net = virtio_net_get_info();
            serial_write("VIRTIO_NET_TRANSPORT_READY IO_BASE=");
            serial_hex(net->io_base);
            serial_write(" MAC=");
            for (uint32_t i = 0; i < 6; ++i) {
                if (i != 0) serial_write(":");
                serial_hex(net->mac[i]);
            }
            serial_write(" HOST_FEATURES=");
            serial_hex(net->host_features);
            serial_write("\n");
            serial_write("VIRTIO_NET_QUEUES_READY RX=");
            serial_hex(net->rx_queue_size);
            serial_write(" TX=");
            serial_hex(net->tx_queue_size);
            serial_write("\n");
            network_dhcp_start();
        } else {
            serial_write("VIRTIO_NET_INIT_FAILED code=");
            serial_hex((uint64_t)(uint32_t)(-net_result));
            serial_write("\n");
        }
    }

    if (heap_init() != 0) {
        serial_write("HEAP_INIT_FAILED\n");
        for (;;) __asm__ volatile ("cli; hlt");
    }
    serial_write("HEAP_READY total_bytes=");
    serial_hex(heap_total_bytes());
    serial_write(" free_bytes=");
    serial_hex(heap_free_bytes());
    serial_write("\n");

    uint8_t *heap_a = (uint8_t *)kmalloc(127);
    uint8_t *heap_b = (uint8_t *)kmalloc(233);
    uint8_t *heap_c = (uint8_t *)kmalloc(63);
    if (heap_a == 0 || heap_b == 0 || heap_c == 0 ||
        ((uintptr_t)heap_a & 15U) != 0 ||
        ((uintptr_t)heap_b & 15U) != 0 ||
        ((uintptr_t)heap_c & 15U) != 0) {
        serial_write("HEAP_SELFTEST_FAILED\n");
        for (;;) __asm__ volatile ("cli; hlt");
    }
    heap_a[0] = 0x41; heap_a[126] = 0x4a;
    heap_b[0] = 0x42; heap_b[232] = 0x4b;
    heap_c[0] = 0x43; heap_c[62] = 0x4c;
    if (heap_a[0] != 0x41 || heap_a[126] != 0x4a ||
        heap_b[0] != 0x42 || heap_b[232] != 0x4b ||
        heap_c[0] != 0x43 || heap_c[62] != 0x4c ||
        !kfree(heap_b) || kfree(heap_b) ||
        !kfree(heap_a)) {
        serial_write("HEAP_SELFTEST_FAILED\n");
        for (;;) __asm__ volatile ("cli; hlt");
    }

    uint8_t *heap_d = (uint8_t *)kmalloc(300);
    uint8_t *heap_large = (uint8_t *)kmalloc(70000);
    if (heap_d == 0 || heap_large == 0 ||
        ((uintptr_t)heap_d & 15U) != 0 ||
        ((uintptr_t)heap_large & 15U) != 0) {
        serial_write("HEAP_SELFTEST_FAILED\n");
        for (;;) __asm__ volatile ("cli; hlt");
    }
    heap_d[0] = 0x5d; heap_d[299] = 0x5e;
    heap_large[0] = 0x6d; heap_large[69999] = 0x6e;
    if (heap_d[0] != 0x5d || heap_d[299] != 0x5e ||
        heap_large[0] != 0x6d || heap_large[69999] != 0x6e ||
        !kfree(heap_d) || !kfree(heap_large) || !kfree(heap_c) ||
        kfree(0) || kmalloc(0) != 0 ||
        kmalloc(HEAP_MAX_BYTES) != 0 ||
        heap_free_bytes() < 60000) {
        serial_write("HEAP_SELFTEST_FAILED\n");
        for (;;) __asm__ volatile ("cli; hlt");
    }
    serial_write("HEAP_SELFTEST_OK\n");


    if (fb_console_init()) {
        framebuffer_active = 1;
        fb_show_boot_info();
        fb_progress_init();
        console_message("SELECT AI PROVIDER - LOCAL OLLAMA IS NOT THE DEFAULT");
        console_draw_prompt();
        ai_provider_selection_active = 1;
        ai_provider_selected_index = 0;
        ai_provider_menu_redraw();
        serial_write("AI_PROVIDER_MENU_READY count=6 default=NONE\n");
        serial_write("FRAMEBUFFER_CONSOLE_OK\n");
    } else {
        serial_write("FRAMEBUFFER_UNAVAILABLE\n");
    }

    serial_write("============================================================\n");
    serial_write("PROJECT141 BOOT | kernel entered | architecture=x86_64\n");
    serial_write("============================================================\n");
    serial_write("[BOOT] Limine handoff: OK\n");
    serial_write("PROJECT141_BOOT_OK\n");
    pic_remap_and_unmask();
    pit_init_100hz();
    serial_write("PIC_IRQ0_IRQ1_READY; PIT=100Hz; PS2 keyboard IRQ enabled\n");
    serial_write("Kernel interactive console active; CPU exceptions and legacy IRQ0/IRQ1 installed.\n");

    __asm__ volatile ("sti");
    uint8_t pit_irq_reported = 0;
    for (;;) {
        if (!pit_irq_reported && timer_ticks != 0) {
            pit_irq_reported = 1;
            serial_write("PIT_IRQ0_DELIVERED\n");
        }
        keyboard_poll();
        network_poll();
        if (framebuffer_active) cursor_blink_poll();
        __asm__ volatile ("pause");
    }
}
;
        case 0x06: return '%';
        case 0x07: return '^';
        case 0x08: return '&';
        case 0x09: return '*';
        case 0x0a: return '(';
        case 0x0b: return ')';
        case 0x0c: return '_';
        case 0x0d: return '+';
        case 0x1a: return '{';
        case 0x1b: return '}';
        case 0x27: return ':';
        case 0x28: return '"';
        case 0x33: return '<';
        case 0x34: return '>';
        case 0x35: return '?';
        default: return value;
    }
}

static uint32_t console_prompt_y(void) {
    return (uint32_t)(fb.height - 82 * fb.scale);
}

static uint64_t console_cursor_x(void) {
    return (96 + command_length * 6) * fb.scale;
}

static void console_draw_cursor(void) {
    if (!framebuffer_active) return;
    uint64_t x = console_cursor_x();
    uint64_t y = console_prompt_y();
    fb_fill(x, y, 6 * fb.scale, 8 * fb.scale, fb.background);
    if (cursor_visible) {
        fb_fill(x, y + 7 * fb.scale, 5 * fb.scale, fb.scale,
                rgb(95, 210, 160));
    }
}

static void console_draw_prompt(void) {
    if (!framebuffer_active) return;
    uint64_t y = console_prompt_y();
    fb_fill(0, y - 5 * fb.scale, fb.width, 25 * fb.scale, fb.background);
    fb_text(24 * fb.scale, y, "PROJECT141>", rgb(95, 210, 160));
    fb_text(96 * fb.scale, y, command_line, fb.foreground);
    console_draw_cursor();
}

/* The 100 Hz PIT IRQ drives the console cursor at a 2 Hz blink rate. */
static void cursor_blink_poll(void) {
    uint64_t now = timer_ticks;
    if (now - cursor_last_blink_tick >= 50) {
        cursor_last_blink_tick = now;
        cursor_visible = !cursor_visible;
        console_draw_cursor();
    }
}

static void console_message(const char *message) {
    uint64_t y = fb.height - 54 * fb.scale;
    fb_fill(0, y - 4 * fb.scale, fb.width, 18 * fb.scale, fb.background);
    fb_text(24 * fb.scale, y, message, rgb(170, 205, 238));
}

/* Persistent boot/network progress visible in the QEMU framebuffer. */
static void fb_progress(uint32_t row, const char *message, uint32_t color) {
    if (!framebuffer_active) return;
    /* Compact rows keep all plan steps visible on high-resolution displays. */
    uint64_t y = (300u + (uint64_t)row * 14u) * fb.scale;
    if (y + 10u * fb.scale >= fb.height - 100u * fb.scale) return;
    fb_fill(24u * fb.scale, y - 3u * fb.scale,
            fb.width - 48u * fb.scale, 14u * fb.scale, fb.background);
    char visible[256];
    uint64_t max_chars = (fb.width - 48u * fb.scale) / (6u * fb.scale);
    if (max_chars >= sizeof(visible)) max_chars = sizeof(visible) - 1u;
    uint64_t count = 0;
    while (message[count] != 0 && count < max_chars) {
        visible[count] = message[count];
        ++count;
    }
    visible[count] = 0;
    fb_text(24u * fb.scale, y, visible, color);
}

static void fb_append_text(char *out, uint32_t capacity, uint32_t *used,
                           const char *value) {
    while (*value != 0 && *used + 1u < capacity) out[(*used)++] = *value++;
    out[*used] = 0;
}

static void fb_append_u32(char *out, uint32_t capacity, uint32_t *used,
                          uint32_t value) {
    char digits[10];
    uint32_t count = 0;
    do { digits[count++] = (char)('0' + value % 10u); value /= 10u; }
    while (value != 0u && count < sizeof(digits));
    while (count != 0u && *used + 1u < capacity) out[(*used)++] = digits[--count];
    out[*used] = 0;
}

static void fb_plan_step_render(uint32_t index, const char *status,
                                const char *id, const char *kind) {
    if (!framebuffer_active || index >= AGENT_PLAN_MAX_STEPS) return;
    char line[112];
    uint32_t used = 0;
    line[0] = 0;
    fb_append_u32(line, sizeof(line), &used, index + 1u);
    fb_append_text(line, sizeof(line), &used, "  [");
    uint32_t color = rgb(135, 165, 198);
    if (status[0] == 'D') { fb_append_text(line, sizeof(line), &used, "DONE"); color = rgb(95, 210, 160); }
    else if (status[0] == 'R') { fb_append_text(line, sizeof(line), &used, "RUNNING"); color = rgb(235, 190, 90); }
    else if (status[0] == 'B') { fb_append_text(line, sizeof(line), &used, "BLOCKED"); color = rgb(240, 110, 110); }
    else if (status[0] == 'F') { fb_append_text(line, sizeof(line), &used, "FAILED"); color = rgb(240, 110, 110); }
    else { fb_append_text(line, sizeof(line), &used, "WAITING"); }
    fb_append_text(line, sizeof(line), &used, "] ");
    fb_append_text(line, sizeof(line), &used, kind);
    fb_append_text(line, sizeof(line), &used, " - ");
    fb_append_text(line, sizeof(line), &used, id);
    fb_progress(7u + index, line, color);
}

static uint32_t fb_text_wrap(uint64_t x, uint64_t y,
                             const char *text, uint64_t max_width,
                             uint32_t max_lines, uint32_t color) {
    if (!text || max_width < 6u * fb.scale || max_lines == 0u) return 0u;
    uint64_t max_chars = max_width / (6u * fb.scale);
    if (max_chars >= 160u) max_chars = 159u;
    if (max_chars == 0u) return 0u;
    uint32_t lines = 0u;
    const char *cursor = text;
    while (*cursor && lines < max_lines) {
        char line[160];
        uint32_t count = 0u;
        uint32_t last_space = 0u;
        while (cursor[count] && count < max_chars) {
            line[count] = cursor[count];
            if (line[count] == ' ') last_space = count;
            ++count;
        }
        if (cursor[count] && last_space != 0u) count = last_space;
        if (count == 0u) break;
        line[count] = 0;
        fb_text(x, y + (uint64_t)lines * 12u * fb.scale, line, color);
        cursor += count;
        while (*cursor == ' ') ++cursor;
        ++lines;
    }
    return lines;
}

static void fb_agent_refresh(void) {
    if (!framebuffer_active) return;
    uint32_t total = agent_plan_count();
    uint32_t done = agent_plan_count_state(AGENT_STEP_SUCCEEDED);
    uint32_t failed = agent_plan_count_state(AGENT_STEP_FAILED);
    uint32_t blocked = agent_plan_count_state(AGENT_STEP_BLOCKED);
    uint32_t running = agent_plan_count_state(AGENT_STEP_CLAIMED);
    uint32_t pending = agent_plan_count_state(AGENT_STEP_READY);
    uint32_t remaining = total - done - failed - blocked;

    /* Keep boot/network rows above the agent workspace; redraw the complete
     * agent area from the authoritative queue on every state transition. */
    const uint64_t top = 378u * fb.scale;
    const uint64_t bottom = fb.height > 82u * fb.scale ?
                            fb.height - 82u * fb.scale : fb.height;
    if (bottom <= top) {
        for (uint32_t i = 0; i < total && i < AGENT_PLAN_MAX_STEPS; ++i) {
            const struct agent_plan_step *step = agent_plan_get(i);
            if (!step) continue;
            const char *status = step->state == AGENT_STEP_CLAIMED ? "RUNNING" :
                step->state == AGENT_STEP_SUCCEEDED ? "DONE" :
                step->state == AGENT_STEP_FAILED ? "FAILED" :
                step->state == AGENT_STEP_BLOCKED ? "BLOCKED" : "WAITING";
            fb_plan_step_render(i, status, step->id, step->kind);
        }
        return;
    }
    fb_fill(0, top, fb.width, bottom - top, fb.background);

    const uint64_t margin = 24u * fb.scale;
    const uint64_t left_x = margin;
    const uint64_t left_width = fb.width * 43u / 100u;
    const uint64_t right_x = fb.width * 47u / 100u;
    const uint64_t right_width = fb.width > right_x + margin ?
                                 fb.width - right_x - margin : 0u;
    const uint64_t heading_y = top + 8u * fb.scale;
    fb_text(left_x, heading_y, "TASK QUEUE", rgb(170, 205, 238));
    fb_text(right_x, heading_y, "SELECTED TASK / EXECUTION DETAILS",
            rgb(170, 205, 238));

    const uint64_t list_top = top + 30u * fb.scale;
    uint64_t list_height = bottom > list_top + 8u * fb.scale ?
                           bottom - list_top - 8u * fb.scale : 0u;
    uint64_t row_height = total ? list_height / total : 28u * fb.scale;
    if (row_height > 42u * fb.scale) row_height = 42u * fb.scale;
    if (row_height < 18u * fb.scale) row_height = 18u * fb.scale;

    for (uint32_t i = 0; i < total && i < AGENT_PLAN_MAX_STEPS; ++i) {
        const struct agent_plan_step *step = agent_plan_get(i);
        if (!step) continue;
        const uint64_t y = list_top + (uint64_t)i * row_height;
        if (y + 10u * fb.scale >= bottom) break;
        const char *status = "WAITING";
        uint32_t color = rgb(135, 165, 198);
        if (step->state == AGENT_STEP_CLAIMED) {
            status = "RUNNING"; color = rgb(235, 190, 90);
        } else if (step->state == AGENT_STEP_SUCCEEDED) {
            status = "DONE"; color = rgb(95, 210, 160);
        } else if (step->state == AGENT_STEP_FAILED) {
            status = "FAILED"; color = rgb(240, 110, 110);
        } else if (step->state == AGENT_STEP_BLOCKED) {
            status = "BLOCKED"; color = rgb(240, 110, 110);
        }
        char line[128];
        uint32_t used = 0u;
        line[0] = 0;
        fb_append_u32(line, sizeof(line), &used, i + 1u);
        fb_append_text(line, sizeof(line), &used, ". ");
        fb_append_text(line, sizeof(line), &used, status);
        fb_append_text(line, sizeof(line), &used, "  ");
        fb_append_text(line, sizeof(line), &used, step->kind);
        fb_append_text(line, sizeof(line), &used, "  ");
        fb_append_text(line, sizeof(line), &used, step->id);
        fb_text(left_x, y, line, color);
        if (row_height >= 30u * fb.scale)
            fb_text_wrap(left_x + 12u * fb.scale,
                         y + 12u * fb.scale, step->description,
                         left_width - 12u * fb.scale, 2u,
                         rgb(175, 190, 208));
    }

    const struct agent_plan_step *current = agent_plan_get(ai_selected_step_index);
    uint64_t detail_y = list_top;
    if (current && right_width > 0u) {
        char line[160];
        uint32_t used = 0u;
        line[0] = 0;
        fb_append_text(line, sizeof(line), &used, "TASK: ");
        fb_append_text(line, sizeof(line), &used, current->id);
        fb_append_text(line, sizeof(line), &used, "    TYPE: ");
        fb_append_text(line, sizeof(line), &used, current->kind);
        fb_text(right_x, detail_y, line, rgb(95, 210, 160));
        detail_y += 20u * fb.scale;

        const char *state = "WAITING - NOT STARTED";
        uint32_t state_color = rgb(135, 165, 198);
        if (current->state == AGENT_STEP_CLAIMED) {
            state = "RUNNING - WAITING FOR MODEL RESPONSE";
            state_color = rgb(235, 190, 90);
        } else if (current->state == AGENT_STEP_SUCCEEDED) {
            state = "COMPLETED - RESULT STORED IN RAM WORKSPACE";
            state_color = rgb(95, 210, 160);
        } else if (current->state == AGENT_STEP_FAILED) {
            state = "FAILED - SEE TASK RESULT / SERIAL LOG";
            state_color = rgb(240, 110, 110);
        } else if (current->state == AGENT_STEP_BLOCKED) {
            state = "BLOCKED - REQUIRED NATIVE RUNNER MISSING";
            state_color = rgb(240, 110, 110);
        }
        fb_text_wrap(right_x, detail_y, state, right_width, 2u, state_color);
        detail_y += 30u * fb.scale;
        fb_text(right_x, detail_y, "OBJECTIVE", rgb(170, 205, 238));
        detail_y += 14u * fb.scale;
        uint32_t wrapped = fb_text_wrap(right_x, detail_y,
            current->description, right_width, 5u, rgb(220, 230, 242));
        detail_y += ((uint64_t)wrapped + 1u) * 12u * fb.scale;
        if (current->state == AGENT_STEP_SUCCEEDED)
            fb_text_wrap(right_x, detail_y,
                "RESULT: saved in os/agent/results/step-01.md",
                right_width, 2u, rgb(95, 210, 160));
        else if (current->state == AGENT_STEP_BLOCKED)
            fb_text_wrap(right_x, detail_y,
                "NEXT REQUIREMENT: implement a native build/test runner",
                right_width, 2u, rgb(240, 150, 120));
        else if (current->state == AGENT_STEP_CLAIMED)
            fb_text_wrap(right_x, detail_y,
                "CURRENT ACTION: request sent directly to Ollama over TCP",
                right_width, 2u, rgb(235, 190, 90));
        else
            fb_text_wrap(right_x, detail_y,
                "RESULT: not started; waiting for earlier tasks",
                right_width, 2u, rgb(135, 165, 198));
    } else {
        fb_text(right_x, detail_y, "No task selected", rgb(135, 165, 198));
        fb_text(right_x, detail_y + 18u * fb.scale,
                "Waiting for the initial plan from Ollama",
                rgb(135, 165, 198));
    }

    char summary[192];
    uint32_t used = 0u;
    summary[0] = 0;
    fb_append_text(summary, sizeof(summary), &used, "PROGRESS  DONE ");
    fb_append_u32(summary, sizeof(summary), &used, done);
    fb_append_text(summary, sizeof(summary), &used, "/");
    fb_append_u32(summary, sizeof(summary), &used, total);
    fb_append_text(summary, sizeof(summary), &used, "    RUNNING ");
    fb_append_u32(summary, sizeof(summary), &used, running);
    fb_append_text(summary, sizeof(summary), &used, "    WAITING ");
    fb_append_u32(summary, sizeof(summary), &used, pending);
    fb_append_text(summary, sizeof(summary), &used, "    BLOCKED ");
    fb_append_u32(summary, sizeof(summary), &used, blocked);
    fb_append_text(summary, sizeof(summary), &used, "    FAILED ");
    fb_append_u32(summary, sizeof(summary), &used, failed);
    fb_append_text(summary, sizeof(summary), &used, "    REMAINING ");
    fb_append_u32(summary, sizeof(summary), &used, remaining);
    fb_text(margin, bottom + 8u * fb.scale, summary, rgb(170, 205, 238));
}

static void fb_progress_init(void) {
    const uint32_t label = rgb(135, 165, 198);
    fb_progress(0, "NETWORK: WAITING FOR DHCP", label);
    fb_progress(1, "OLLAMA: WAITING FOR CONNECTION", label);
    fb_progress(2, "OLLAMA MODEL CATALOG: WAITING", label);
    fb_progress(3, "MODEL SELECT: ARROWS + ENTER OR DIGIT 1-8", label);
    fb_progress(6, "NATIVE AGENT - STEP / STATUS / TYPE / ID", label);
    fb_progress(19, "CURRENT TASK DETAILS", label);
    fb_progress(20, "TASK: NOT SELECTED", label);
    fb_progress(21, "OBJECTIVE: WAITING", label);
    fb_progress(22, "EXECUTION MODE: NOT STARTED", label);
    fb_progress(23, "RESULT: WAITING", label);
    fb_progress(24, "DETAIL: WAITING", label);
    fb_progress(25, "PLAN: 0 DONE / 0 TOTAL / 0 LEFT", label);
}

static int command_equals(const char *a, const char *b) {
    while (*a && *b) {
        char ca = *a++, cb = *b++;
        if (ca >= 'a' && ca <= 'z') ca = (char)(ca - 'a' + 'A');
        if (cb >= 'a' && cb <= 'z') cb = (char)(cb - 'a' + 'A');
        if (ca != cb) return 0;
    }
    return *a == 0 && *b == 0;
}

static void console_audit_dump(void) {
    struct audit_record record;
    serial_write("AI_AUDIT_DUMP_BEGIN count=");
    serial_hex(audit_count());
    serial_write("\n");
    for (uint32_t index = 0u; index < audit_count(); ++index) {
        if (audit_read(index, &record) != AUDIT_OK) {
            serial_write("AI_AUDIT_DUMP_READ_FAILED index=");
            serial_hex(index);
            serial_write("\n");
            break;
        }
        serial_write("AI_AUDIT_RECORD sequence=");
        serial_hex(record.sequence);
        serial_write(" event=");
        serial_hex((uint32_t)record.event_type);
        serial_write(" status=");
        serial_hex((uint32_t)record.status);
        serial_write(" timestamp=");
        serial_hex(record.timestamp);
        serial_write(" exit=");
        serial_hex((uint32_t)record.exit_code);
        serial_write(" task=");
        serial_write(record.task_id);
        serial_write(" subject=");
        serial_write(record.subject);
        serial_write(" content_length=");
        serial_hex(record.content_length);
        serial_write(" content_hash=");
        serial_hex(record.content_hash);
        serial_write(" content=");
        for (uint32_t byte = 0u; byte < record.content_length; ++byte) {
            serial_hex_byte(record.content[byte]);
        }
        serial_write("\n");
    }
    serial_write("AI_AUDIT_DUMP_END\n");
}

static void console_execute(void) {
    command_line[command_length] = 0;
    if (command_equals(command_line, "HELP")) {
        console_message("HELP INFO AUDIT CLEAR AI CONNECTIONS AI PROVIDER MODEL [NUMBER]");
    } else if (command_equals(command_line, "AUDIT")) {
        console_audit_dump();
        console_message("AUDIT DUMP SENT TO COM1");
    } else if (command_equals(command_line, "INFO")) {
        console_message("X86-64 KERNEL / LIMINE / FRAMEBUFFER + COM1");
    } else if (command_equals(command_line, "AI CONNECTIONS") ||
               command_equals(command_line, "AI PROVIDERS")) {
        ai_provider_selection_active = 1u;
        ai_provider_selected_index = 0u;
        ai_provider_menu_redraw();
        serial_write("AI_CONNECTIONS_SCREEN_OPEN\n");
    } else if (command_equals(command_line, "AI MODELS")) {
        if (ollama_models_loaded) {
            ollama_model_selection_active = 1u;
            ollama_model_menu_redraw();
            serial_write("AI_MODEL_SCREEN_OPEN provider=OLLAMA\n");
        } else {
            console_message("MODEL CATALOG NOT LOADED - SELECT OLLAMA FIRST");
        }
    } else if (command_equals(command_line, "AI PROVIDER")) {
        char status[48] = "AI PROVIDER: ";
        uint32_t status_length = 13;
        for (uint32_t i = 0; ai_provider_id[i] != 0 &&
             status_length + 1u < sizeof(status); ++i)
            status[status_length++] = ai_provider_id[i];
        status[status_length] = 0;
        console_message(status);
    } else if (command_equals(command_line, "AI PROVIDER DEFAULT")) {
        const char selected[] = "DEFAULT";
        for (uint32_t i = 0; i < sizeof(ai_provider_id); ++i) ai_provider_id[i] = 0;
        for (uint32_t i = 0; i < sizeof(selected); ++i) ai_provider_id[i] = selected[i];
        console_message("AI PROVIDER SET: DEFAULT");
        serial_write("AI_PROVIDER_SELECTED id=DEFAULT\n");
    } else if (command_equals(command_line, "AI PROVIDER OPENAI")) {
        const char selected[] = "OPENAI";
        for (uint32_t i = 0; i < sizeof(ai_provider_id); ++i) ai_provider_id[i] = 0;
        for (uint32_t i = 0; i < sizeof(selected); ++i) ai_provider_id[i] = selected[i];
        console_message("AI PROVIDER SET: OPENAI");
        serial_write("AI_PROVIDER_SELECTED id=OPENAI\n");
    } else if (command_equals(command_line, "AI PROVIDER ANTHROPIC")) {
        const char selected[] = "ANTHROPIC";
        for (uint32_t i = 0; i < sizeof(ai_provider_id); ++i) ai_provider_id[i] = 0;
        for (uint32_t i = 0; i < sizeof(selected); ++i) ai_provider_id[i] = selected[i];
        console_message("AI PROVIDER SET: ANTHROPIC");
        serial_write("AI_PROVIDER_SELECTED id=ANTHROPIC\n");
    } else if (command_equals(command_line, "AI PROVIDER GEMINI")) {
        const char selected[] = "GEMINI";
        for (uint32_t i = 0; i < sizeof(ai_provider_id); ++i) ai_provider_id[i] = 0;
        for (uint32_t i = 0; i < sizeof(selected); ++i) ai_provider_id[i] = selected[i];
        console_message("AI PROVIDER SET: GEMINI");
        serial_write("AI_PROVIDER_SELECTED id=GEMINI\n");
    } else if (command_equals(command_line, "MODEL")) {
        uint32_t index = 0, p = 5;
        while (command_line[p] == ' ') ++p;
        while (command_line[p] >= '0' && command_line[p] <= '9')
            index = index * 10u + (uint32_t)(command_line[p++] - '0');
        while (command_line[p] == ' ') ++p;
        if (!ollama_models_loaded) console_message("OLLAMA MODEL LIST NOT LOADED");
        else if (command_line[p] != 0 || index == 0 || index > ollama_model_count)
            console_message("USE MODEL 1..8");
        else {
            ollama_selected_model = index - 1u;
            ollama_model_confirm("command");
        }
    } else if (command_equals(command_line, "CLEAR")) {
        fb_fill(0, fb.height - 112 * fb.scale, fb.width,
                84 * fb.scale, fb.background);
        console_message("CONSOLE CLEARED");
    } else if (command_length == 0) {
        console_message("");
    } else {
        console_message("UNKNOWN COMMAND - TYPE HELP");
    }
    command_length = 0;
    command_line[0] = 0;
    console_draw_prompt();
}

static void keyboard_process_scancode(uint8_t scan) {
    if (scan == 0xe0) {
        keyboard_extended_prefix = 1;
        return;
    }
    if (keyboard_extended_prefix) {
        keyboard_extended_prefix = 0;
        if ((scan & 0x80u) != 0) return;
        if (ai_provider_selection_active) {
            if (scan == 0x48 && ai_provider_selected_index > 0u) {
                --ai_provider_selected_index; ai_provider_menu_redraw();
            } else if (scan == 0x50 && ai_provider_selected_index < 5u) {
                ++ai_provider_selected_index; ai_provider_menu_redraw();
            } else if (scan == 0x1c) ai_provider_confirm("arrows-enter");
            return;
        }
        if (!ollama_model_selection_active) return;
        if (scan == 0x48 && ollama_selected_model != 0u) {
            --ollama_selected_model;
            ollama_model_menu_redraw();
        } else if (scan == 0x50 &&
                   ollama_selected_model + 1u < ollama_model_count) {
            ++ollama_selected_model;
            ollama_model_menu_redraw();
        } else if (scan == 0x1c) {
            ollama_model_confirm("arrows-enter");
        }
        return;
    }
    if ((scan & 0x80) != 0) return;
    if (scan == 0x01 && ai_provider_selection_active) {
        ai_provider_selection_active = 0u;
        console_message("AI CONNECTIONS CLOSED");
        console_draw_prompt();
        return;
    }
    if (scan == 0x01 && ollama_model_selection_active) {
        ollama_model_selection_active = 0u;
        console_message("AI MODEL LIST CLOSED");
        console_draw_prompt();
        return;
    }
    if (ai_provider_selection_active) {
        if (scan >= 0x02 && scan <= 0x07) {
            ai_provider_selected_index = (uint32_t)(scan - 0x02u);
            ai_provider_confirm("digit");
        } else if (scan == 0x1c) ai_provider_confirm("enter");
        return;
    }
    if (ollama_model_selection_active) {
        if (scan >= 0x02 && scan <= 0x09) {
            uint32_t index = (uint32_t)(scan - 0x02u);
            if (index < ollama_model_count) {
                ollama_selected_model = index;
                ollama_model_confirm("digit");
            }
        } else if (scan == 0x1c) {
            ollama_model_confirm("enter");
        }
        return;
    }
    if (scan == 0x1c) {
        console_execute();
        return;
    }
    if (scan == 0x0e) {
        if (command_length != 0) command_line[--command_length] = 0;
        console_draw_prompt();
        return;
    }
    if (scan < sizeof(keymap) && keymap[scan] != 0 &&
        command_length + 1 < sizeof(command_line)) {
        command_line[command_length++] = keymap[scan];
        command_line[command_length] = 0;
        console_draw_prompt();
    }
}

static void write_be16(uint8_t *p, uint16_t value) {
    p[0] = (uint8_t)(value >> 8);
    p[1] = (uint8_t)value;
}

static uint16_t ipv4_header_checksum(const uint8_t *header) {
    uint32_t sum = 0;
    for (uint32_t i = 0; i < 20; i += 2)
        sum += ((uint32_t)header[i] << 8) | header[i + 1];
    while (sum >> 16) sum = (sum & 0xffffu) + (sum >> 16);
    return (uint16_t)~sum;
}

/* Broadcast a DHCPDISCOVER to make QEMU user networking return a DHCPOFFER. */
static void network_dhcp_start(void) {
    const struct virtio_net_info *net = virtio_net_get_info();
    if (net == 0 || !net->queues_ready) return;

    uint8_t frame[320];
    volatile uint8_t *frame_bytes = frame;
    for (uint32_t i = 0; i < sizeof(frame); ++i) frame_bytes[i] = 0;
    for (uint32_t i = 0; i < 6; ++i) {
        frame[i] = 0xff;
        frame[6 + i] = net->mac[i];
    }
    write_be16(&frame[12], 0x0800);

    uint8_t *ip = &frame[14];
    uint8_t *udp = ip + 20;
    uint8_t *bootp = udp + 8;
    const uint16_t dhcp_length = 250;
    const uint16_t udp_length = (uint16_t)(8 + dhcp_length);
    const uint16_t ip_length = (uint16_t)(20 + udp_length);

    ip[0] = 0x45;
    write_be16(&ip[2], ip_length);
    write_be16(&ip[4], 0x0141);
    write_be16(&ip[6], 0x4000);
    ip[8] = 64;
    ip[9] = 17;
    ip[16] = 0xff; ip[17] = 0xff; ip[18] = 0xff; ip[19] = 0xff;
    write_be16(&ip[10], ipv4_header_checksum(ip));

    write_be16(&udp[0], 68);
    write_be16(&udp[2], 67);
    write_be16(&udp[4], udp_length);
    /* A zero UDP checksum is valid for IPv4. */

    bootp[0] = 1;       /* BOOTREQUEST */
    bootp[1] = 1;       /* Ethernet */
    bootp[2] = 6;       /* MAC length */
    bootp[4] = 0x14; bootp[5] = 0x10;
    bootp[6] = 0x00; bootp[7] = 0x01; /* transaction ID */
    bootp[10] = 0x80; bootp[11] = 0x00; /* broadcast reply */
    for (uint32_t i = 0; i < 6; ++i) bootp[28 + i] = net->mac[i];
    bootp[236] = 99; bootp[237] = 130;
    bootp[238] = 83; bootp[239] = 99; /* DHCP magic cookie */

    uint8_t *option = bootp + 240;
    option[0] = 53; option[1] = 1; option[2] = 1; /* DHCPDISCOVER */
    option[3] = 55; option[4] = 4;
    option[5] = 1; option[6] = 3; option[7] = 6; option[8] = 51;
    option[9] = 255;

    int result = virtio_net_send(frame, (uint16_t)(14 + ip_length));
    fb_progress(0, "NETWORK: REQUESTING DHCP ADDRESS", rgb(235, 190, 90));
    serial_write("DHCP_DISCOVER_TX result=");
    serial_hex((uint64_t)(uint32_t)result);
    serial_write("\n");
}

struct network_ipv4_config {
    uint8_t address[4];
    uint8_t netmask[4];
    uint8_t gateway[4];
    uint8_t dns[4];
    uint32_t lease_seconds;
    uint8_t configured;
};

static struct network_ipv4_config network_config;
static uint8_t dhcp_request_sent;
static uint8_t router_mac[6];
static uint8_t router_mac_ready;
static uint8_t dns_next_hop[4];
static uint8_t dns_next_hop_mac[6];
static uint8_t dns_next_hop_mac_ready;
static uint8_t dns_query_sent;
static uint8_t dns_resolved_address[4];
static uint8_t dns_name_resolved;
static uint8_t ai_tcp_syn_sent;
static uint8_t ai_tcp_connected;
static uint8_t ai_http_health_reported;
static uint8_t ai_session_request_started;
static uint8_t ai_session_created;
static uint8_t ai_plan_requested;
static uint8_t ai_plan_received;
static uint8_t ai_task_requested;
static uint8_t ai_task_received;
static uint8_t ai_iteration_requested;
static uint8_t ai_iteration_received;
static char ai_iteration_summary[4096];
static uint32_t ai_iteration_file_count;
struct ai_iteration_proposal_file {
    char path[AGENT_WORKSPACE_MAX_PATH];
    char content[AGENT_WORKSPACE_MAX_FILE_SIZE + 1u];
    uint32_t size;
};
static struct ai_iteration_proposal_file ai_iteration_files[5];
static uint8_t ai_iteration_request[60000];

static char ai_task_id[32];
static char ai_task_kind[32];
static char ai_task_objective[512];
static char ai_task_context[1024];
static char ai_task_risk[16];
static char ai_task_execution_mode[32];
static char ai_session_id[64];
static char ai_session_token[96];
static char ai_plan_summary[2048];
struct ai_plan_step {
    char id[32];
    char kind[32];
    char description[512];
};
static struct ai_plan_step ai_plan_steps[12];
static uint32_t ai_plan_step_count;
static uint8_t ai_tcp_stage;
static uint16_t ai_tcp_local_port = 49152;
static uint32_t ai_tcp_local_sequence = 0x14100010u;
static uint32_t ai_tcp_remote_sequence;
/* Keep the complete HTTP response, including larger model-generated plans. */
static char ai_http_response[65536];
static uint32_t ai_http_response_length;
static char ai_http_entity[65536];
static uint8_t ai_ollama_chat_request[4096];
static char ai_ollama_chat_content[8192];

static int network_ip_equal(const uint8_t *a, const uint8_t *b) {
    for (uint32_t i = 0; i < 4; ++i)
        if (a[i] != b[i]) return 0;
    return 1;
}

static void serial_ipv4(const uint8_t *ip) {
    for (uint32_t i = 0; i < 4; ++i) {
        if (i != 0) serial_putc('.');
        serial_hex(ip[i]);
    }
}

static void network_dhcp_request(const uint8_t *requested_ip,
                                 const uint8_t *server_id) {
    const struct virtio_net_info *net = virtio_net_get_info();
    if (net == 0 || !net->queues_ready || dhcp_request_sent) return;

    uint8_t frame[320];
    volatile uint8_t *frame_bytes = frame;
    for (uint32_t i = 0; i < sizeof(frame); ++i) frame_bytes[i] = 0;
    for (uint32_t i = 0; i < 6; ++i) {
        frame[i] = 0xff;
        frame[6 + i] = net->mac[i];
    }
    write_be16(&frame[12], 0x0800);

    uint8_t *ip = &frame[14];
    uint8_t *udp = ip + 20;
    uint8_t *bootp = udp + 8;
    const uint16_t dhcp_length = 262;
    const uint16_t udp_length = (uint16_t)(8 + dhcp_length);
    const uint16_t ip_length = (uint16_t)(20 + udp_length);

    ip[0] = 0x45;
    write_be16(&ip[2], ip_length);
    write_be16(&ip[4], 0x0142);
    write_be16(&ip[6], 0x4000);
    ip[8] = 64;
    ip[9] = 17;
    ip[16] = 0xff; ip[17] = 0xff; ip[18] = 0xff; ip[19] = 0xff;
    write_be16(&ip[10], ipv4_header_checksum(ip));

    write_be16(&udp[0], 68);
    write_be16(&udp[2], 67);
    write_be16(&udp[4], udp_length);

    bootp[0] = 1;
    bootp[1] = 1;
    bootp[2] = 6;
    bootp[4] = 0x14; bootp[5] = 0x10;
    bootp[6] = 0x00; bootp[7] = 0x01;
    bootp[10] = 0x80; bootp[11] = 0x00;
    for (uint32_t i = 0; i < 6; ++i) bootp[28 + i] = net->mac[i];
    bootp[236] = 99; bootp[237] = 130;
    bootp[238] = 83; bootp[239] = 99;

    uint8_t *option = bootp + 240;
    option[0] = 53; option[1] = 1; option[2] = 3; /* DHCPREQUEST */
    option[3] = 50; option[4] = 4;
    for (uint32_t i = 0; i < 4; ++i) option[5 + i] = requested_ip[i];
    option[9] = 54; option[10] = 4;
    for (uint32_t i = 0; i < 4; ++i) option[11 + i] = server_id[i];
    option[15] = 55; option[16] = 4;
    option[17] = 1; option[18] = 3; option[19] = 6; option[20] = 51;
    option[21] = 255;

    int result = virtio_net_send(frame, (uint16_t)(14 + ip_length));
    serial_write("DHCP_REQUEST_TX result=");
    serial_hex((uint64_t)(uint32_t)result);
    serial_write("\n");
    if (result > 0) dhcp_request_sent = 1;
}

/* Validate DHCP replies and complete the Discover/Offer/Request/ACK exchange. */
static void network_dhcp_process(const uint8_t *frame, uint32_t length) {
    if (length < 14 + 20 + 8 + 240) return;
    if (frame[12] != 0x08 || frame[13] != 0x00) return;

    const uint8_t *ip = frame + 14;
    if ((ip[0] >> 4) != 4 || ip[9] != 17) return;
    uint32_t ihl = (uint32_t)(ip[0] & 0x0f) * 4;
    if (ihl < 20 || length < 14 + ihl + 8 + 240) return;
    uint16_t ip_total = (uint16_t)(((uint16_t)ip[2] << 8) | ip[3]);
    if (ip_total < ihl + 8 + 240 || ip_total > length - 14) return;
    if ((((uint16_t)ip[6] << 8) | ip[7]) & 0x1fff) return;

    const uint8_t *udp = ip + ihl;
    uint16_t src_port = (uint16_t)(((uint16_t)udp[0] << 8) | udp[1]);
    uint16_t dst_port = (uint16_t)(((uint16_t)udp[2] << 8) | udp[3]);
    uint16_t udp_length = (uint16_t)(((uint16_t)udp[4] << 8) | udp[5]);
    if (src_port != 67 || dst_port != 68 ||
        udp_length < 8 + 240 || udp_length > ip_total - ihl) return;

    const uint8_t *bootp = udp + 8;
    if (bootp[0] != 2 || bootp[1] != 1 || bootp[2] != 6 ||
        bootp[4] != 0x14 || bootp[5] != 0x10 ||
        bootp[6] != 0x00 || bootp[7] != 0x01 ||
        bootp[236] != 99 || bootp[237] != 130 ||
        bootp[238] != 83 || bootp[239] != 99) return;

    uint8_t message_type = 0;
    uint8_t server_id[4] = {0, 0, 0, 0};
    uint8_t netmask[4] = {0, 0, 0, 0};
    uint8_t gateway[4] = {0, 0, 0, 0};
    uint8_t dns[4] = {0, 0, 0, 0};
    uint32_t lease_seconds = 0;
    uint32_t option_pos = 240;
    uint32_t bootp_length = udp_length - 8;
    while (option_pos < bootp_length) {
        uint8_t code = bootp[option_pos++];
        if (code == 0) continue;
        if (code == 255) break;
        if (option_pos >= bootp_length) return;
        uint8_t option_length = bootp[option_pos++];
        if (option_length > bootp_length - option_pos) return;
        const uint8_t *value = &bootp[option_pos];
        if (code == 53 && option_length == 1) {
            message_type = value[0];
        } else if (code == 54 && option_length == 4) {
            for (uint32_t i = 0; i < 4; ++i) server_id[i] = value[i];
        } else if (code == 1 && option_length == 4) {
            for (uint32_t i = 0; i < 4; ++i) netmask[i] = value[i];
        } else if (code == 3 && option_length >= 4) {
            for (uint32_t i = 0; i < 4; ++i) gateway[i] = value[i];
        } else if (code == 6 && option_length >= 4) {
            for (uint32_t i = 0; i < 4; ++i) dns[i] = value[i];
        } else if (code == 51 && option_length == 4) {
            lease_seconds = ((uint32_t)value[0] << 24) |
                            ((uint32_t)value[1] << 16) |
                            ((uint32_t)value[2] << 8) | value[3];
        }
        option_pos += option_length;
    }

    if (message_type == 2 && !dhcp_request_sent) { /* DHCPOFFER */
        serial_write("DHCP_OFFER_RX address=");
        serial_ipv4(&bootp[16]);
        serial_write(" server=");
        serial_ipv4(server_id);
        serial_write("\n");
        network_dhcp_request(&bootp[16], server_id);
    } else if (message_type == 5 && dhcp_request_sent) { /* DHCPACK */
        for (uint32_t i = 0; i < 4; ++i) {
            network_config.address[i] = bootp[16 + i];
            network_config.netmask[i] = netmask[i];
            network_config.gateway[i] = gateway[i];
            network_config.dns[i] = dns[i];
        }
        network_config.lease_seconds = lease_seconds;
        network_config.configured = 1;
        fb_progress(0, "NETWORK: DHCP CONFIGURED", rgb(95, 210, 160));
        serial_write("DHCP_ACK_RX address=");
        serial_ipv4(network_config.address);
        serial_write(" mask=");
        serial_ipv4(network_config.netmask);
        serial_write(" gateway=");
        serial_ipv4(network_config.gateway);
        serial_write(" dns=");
        serial_ipv4(network_config.dns);
        serial_write(" lease=");
        serial_hex(network_config.lease_seconds);
        serial_write("\n");
        if ((network_config.gateway[0] | network_config.gateway[1] |
             network_config.gateway[2] | network_config.gateway[3]) != 0) {
            int arp_result = network_arp_request(network_config.address,
                                                 network_config.gateway);
            serial_write("ARP_GATEWAY_REQUEST_TX result=");
            serial_hex((uint64_t)(uint32_t)arp_result);
            serial_write("\n");
        }
        if ((network_config.dns[0] | network_config.dns[1] |
             network_config.dns[2] | network_config.dns[3]) != 0) {
            uint8_t same_subnet = 1;
            for (uint32_t i = 0; i < 4; ++i) {
                if ((network_config.dns[i] & network_config.netmask[i]) !=
                    (network_config.address[i] & network_config.netmask[i]))
                    same_subnet = 0;
            }
            const uint8_t *next_hop = same_subnet ?
                network_config.dns : network_config.gateway;
            for (uint32_t i = 0; i < 4; ++i) dns_next_hop[i] = next_hop[i];
            if (network_ip_equal(dns_next_hop, network_config.gateway)) {
                /* Gateway ARP is already in flight; reuse its resolution. */
            } else {
                int dns_arp = network_arp_request(network_config.address,
                                                  dns_next_hop);
                serial_write("ARP_DNS_NEXT_HOP_REQUEST_TX result=");
                serial_hex((uint64_t)(uint32_t)dns_arp);
                serial_write("\n");
            }
        }
    } else if (message_type == 6) {
        serial_write("DHCP_NAK_RX\n");
        dhcp_request_sent = 0;
    }
}


static uint16_t network_checksum(const uint8_t *data, uint32_t length) {
    uint32_t sum = 0;
    for (uint32_t i = 0; i + 1 < length; i += 2)
        sum += ((uint32_t)data[i] << 8) | data[i + 1];
    if (length & 1u) sum += (uint32_t)data[length - 1] << 8;
    while (sum >> 16) sum = (sum & 0xffffu) + (sum >> 16);
    return (uint16_t)~sum;
}

static void network_icmp_ping_router(void) {
    uint8_t packet[16];
    volatile uint8_t *clear = packet;
    for (uint32_t i = 0; i < sizeof(packet); ++i) clear[i] = 0;
    packet[0] = 8;
    packet[4] = 0x01; packet[5] = 0x41;
    packet[6] = 0; packet[7] = 1;
    packet[8] = 'P'; packet[9] = '1';
    packet[10] = '4'; packet[11] = '1';
    uint16_t sum = network_checksum(packet, sizeof(packet));
    packet[2] = (uint8_t)(sum >> 8);
    packet[3] = (uint8_t)sum;
    int result = network_ipv4_send(router_mac, network_config.address,
                                   network_config.gateway, 1, packet,
                                   sizeof(packet), 0x0141);
    serial_write("ICMP_ECHO_REQUEST_TX result=");
    serial_hex((uint64_t)(uint32_t)result);
    serial_write("\n");
}


static int network_text_contains(const char *text, uint32_t length,
                                  const char *needle) {
    uint16_t needle_length = 0;
    while (needle[needle_length] != 0) ++needle_length;
    if (needle_length == 0 || needle_length > length) return 0;
    for (uint32_t i = 0; i <= length - needle_length; ++i) {
        uint16_t j = 0;
        while (j < needle_length && text[i + j] == needle[j]) ++j;
        if (j == needle_length) return 1;
    }
    return 0;
}

/* Extract an HTTP entity body, decoding Transfer-Encoding: chunked when present. */
static int network_http_extract_body(const char *response, uint32_t length,
                                     char *out, uint32_t capacity,
                                     uint32_t *out_length) {
    if (!response || !out || !out_length || capacity == 0) return 0;
    uint32_t header_end = 0;
    for (uint32_t i = 0; i + 3u < length; ++i) {
        if (response[i] == '\r' && response[i + 1u] == '\n' &&
            response[i + 2u] == '\r' && response[i + 3u] == '\n') {
            header_end = i + 4u;
            break;
        }
    }
    if (!header_end) return 0;

    int chunked = 0;
    static const char transfer_encoding[] = "Transfer-Encoding: chunked";
    for (uint32_t i = 0; i + sizeof(transfer_encoding) - 1u <= header_end; ++i) {
        uint32_t j = 0;
        while (j < sizeof(transfer_encoding) - 1u &&
               response[i + j] == transfer_encoding[j]) ++j;
        if (j == sizeof(transfer_encoding) - 1u) {
            chunked = 1;
            break;
        }
    }

    uint32_t written = 0;
    uint32_t pos = header_end;
    if (chunked) {
        for (;;) {
            uint32_t chunk_size = 0;
            uint8_t digits = 0;
            while (pos < length && response[pos] != '\r') {
                char ch = response[pos++];
                uint8_t value;
                if (ch >= '0' && ch <= '9') value = (uint8_t)(ch - '0');
                else if (ch >= 'a' && ch <= 'f') value = (uint8_t)(ch - 'a' + 10);
                else if (ch >= 'A' && ch <= 'F') value = (uint8_t)(ch - 'A' + 10);
                else if (ch == ';') {
                    while (pos < length && response[pos] != '\r') ++pos;
                    break;
                } else return 0;
                if (chunk_size > (0xFFFFFFFFu - value) / 16u) return 0;
                chunk_size = chunk_size * 16u + value;
                digits = 1;
            }
            if (!digits || pos + 1u >= length ||
                response[pos] != '\r' || response[pos + 1u] != '\n')
                return 0;
            pos += 2u;
            if (chunk_size == 0) {
                /* Trailers are optional; the terminating empty line completes the body. */
                while (pos + 1u < length) {
                    if (response[pos] == '\r' && response[pos + 1u] == '\n') {
                        out[written] = 0;
                        *out_length = written;
                        return 1;
                    }
                    uint32_t line_end = pos;
                    while (line_end + 1u < length &&
                           !(response[line_end] == '\r' &&
                             response[line_end + 1u] == '\n')) ++line_end;
                    if (line_end + 1u >= length) return 0;
                    pos = line_end + 2u;
                }
                return 0;
            }
            if (chunk_size > length - pos || chunk_size > capacity - 1u - written)
                return 0;
            for (uint32_t i = 0; i < chunk_size; ++i)
                out[written + i] = response[pos + i];
            written += chunk_size;
            pos += chunk_size;
            if (pos + 1u >= length || response[pos] != '\r' ||
                response[pos + 1u] != '\n') return 0;
            pos += 2u;
        }
    }

    static const char content_length_header[] = "Content-Length:";
    uint32_t value_pos = 0;
    for (uint32_t i = 0; i + sizeof(content_length_header) - 1u <= header_end; ++i) {
        uint32_t j = 0;
        while (j < sizeof(content_length_header) - 1u &&
               response[i + j] == content_length_header[j]) ++j;
        if (j == sizeof(content_length_header) - 1u) {
            value_pos = i + j;
            break;
        }
    }
    if (!value_pos) return 0;
    while (value_pos < header_end &&
           (response[value_pos] == ' ' || response[value_pos] == '\t')) ++value_pos;
    uint32_t body_length = 0;
    uint8_t digits = 0;
    while (value_pos < header_end && response[value_pos] >= '0' &&
           response[value_pos] <= '9') {
        uint32_t digit = (uint32_t)(response[value_pos++] - '0');
        if (body_length > (0xFFFFFFFFu - digit) / 10u) return 0;
        body_length = body_length * 10u + digit;
        digits = 1;
    }
    if (!digits || body_length > length - header_end || body_length >= capacity)
        return 0;
    for (uint32_t i = 0; i < body_length; ++i)
        out[i] = response[header_end + i];
    out[body_length] = 0;
    *out_length = body_length;
    return 1;
}

/* Parse Content-Length and wait for the complete HTTP entity body. */
static int network_http_response_complete(const char *response,
                                          uint32_t length) {
    uint32_t header_end = 0;
    for (uint32_t i = 0; i + 3u < length; ++i) {
        if (response[i] == '\r' && response[i + 1u] == '\n' &&
            response[i + 2u] == '\r' && response[i + 3u] == '\n') {
            header_end = i + 4u;
            break;
        }
    }
    if (header_end == 0) return 0;

    static const char header_name[] = "Content-Length:";
    uint32_t value_pos = 0;
    for (uint32_t i = 0; i + sizeof(header_name) - 1u <= header_end; ++i) {
        uint32_t j = 0;
        while (j < sizeof(header_name) - 1u &&
               response[i + j] == header_name[j]) ++j;
        if (j == sizeof(header_name) - 1u) {
            value_pos = i + j;
            break;
        }
    }
    if (value_pos == 0) return 0;
    while (value_pos < header_end &&
           (response[value_pos] == ' ' || response[value_pos] == '\t'))
        ++value_pos;
    uint32_t body_length = 0;
    uint8_t digits = 0;
    while (value_pos < header_end && response[value_pos] >= '0' &&
           response[value_pos] <= '9') {
        body_length = body_length * 10u +
                      (uint32_t)(response[value_pos] - '0');
        ++value_pos;
        digits = 1;
        if (body_length > sizeof(ai_http_response)) return 0;
    }
    return digits && length >= header_end + body_length;
}


static void network_json_skip_space(const char *json, uint32_t length,
                                      uint32_t *position) {
    while (*position < length &&
           (json[*position] == ' ' || json[*position] == '\t' ||
            json[*position] == '\r' || json[*position] == '\n'))
        ++*position;
}

/* Return the exclusive end of a JSON object or array, respecting quoted text. */
static uint32_t network_json_compound_end(const char *json, uint32_t length,
                                          uint32_t start) {
    if (start >= length || (json[start] != '{' && json[start] != '['))
        return 0;
    char stack[32];
    uint32_t depth = 0;
    uint8_t in_string = 0, escaped = 0;
    for (uint32_t i = start; i < length; ++i) {
        char ch = json[i];
        if (in_string) {
            if (escaped) escaped = 0;
            else if (ch == '\\') escaped = 1;
            else if (ch == '"') in_string = 0;
            continue;
        }
        if (ch == '"') { in_string = 1; continue; }
        if (ch == '{' || ch == '[') {
            if (depth >= sizeof(stack)) return 0;
            stack[depth++] = ch;
        } else if (ch == '}' || ch == ']') {
            if (depth == 0) return 0;
            char expected = ch == '}' ? '{' : '[';
            if (stack[depth - 1u] != expected) return 0;
            if (--depth == 0) return i + 1u;
        }
    }
    return 0;
}

static int network_json_find_array(const char *json, uint32_t length,
                                   const char *key, uint32_t *array_start,
                                   uint32_t *array_end) {
    uint16_t key_length = 0;
    while (key[key_length] != 0) ++key_length;
    for (uint32_t i = 0; i + key_length + 1u < length; ++i) {
        if (json[i] != '"') continue;
        uint16_t j = 0;
        while (j < key_length && json[i + 1u + j] == key[j]) ++j;
        if (j != key_length || json[i + key_length + 1u] != '"') continue;
        uint32_t p = i + key_length + 2u;
        network_json_skip_space(json, length, &p);
        if (p >= length || json[p++] != ':') continue;
        network_json_skip_space(json, length, &p);
        if (p >= length || json[p] != '[') continue;
        uint32_t finish = network_json_compound_end(json, length, p);
        if (finish == 0) return 0;
        *array_start = p;
        *array_end = finish;
        return 1;
    }
    return 0;
}

static uint8_t network_json_string_error;

static int network_json_get_string(const char *json, uint32_t length,
                                   const char *key, char *out,
                                   uint16_t capacity) {
    network_json_string_error = 1u;
    uint16_t key_length = 0;
    while (key[key_length] != 0) ++key_length;
    if (key_length == 0 || capacity < 2) return 0;
    for (uint32_t i = 0; i + key_length + 1u < length; ++i) {
        if (json[i] != '"') continue;
        uint16_t j = 0;
        while (j < key_length && json[i + 1u + j] == key[j]) ++j;
        if (j != key_length || json[i + key_length + 1u] != '"') continue;
        uint32_t p = i + key_length + 2u;
        network_json_skip_space(json, length, &p);
        if (p >= length || json[p++] != ':') continue;
        network_json_skip_space(json, length, &p);
        if (p >= length || json[p++] != '"') continue;
        uint16_t n = 0;
        while (p < length && json[p] != '"') {
            uint8_t value = (uint8_t)json[p++];
            if (value == '\\') {
                if (p >= length) return 0;
                char escaped = json[p++];
                if (escaped == '"' || escaped == '\\' || escaped == '/')
                    value = (uint8_t)escaped;
                else if (escaped == 'n') value = '\n';
                else if (escaped == 'r') value = '\r';
                else if (escaped == 't') value = '\t';
                else if (escaped == 'b') value = '\b';
                else if (escaped == 'f') value = '\f';
                else if (escaped == 'u') {
                    if (p + 4u > length) return 0;
                    uint16_t code = 0;
                    for (uint32_t k = 0; k < 4; ++k) {
                        char h = json[p++];
                        uint8_t digit;
                        if (h >= '0' && h <= '9') digit = (uint8_t)(h - '0');
                        else if (h >= 'a' && h <= 'f') digit = (uint8_t)(h - 'a' + 10);
                        else if (h >= 'A' && h <= 'F') digit = (uint8_t)(h - 'A' + 10);
                        else return 0;
                        code = (uint16_t)((code << 4) | digit);
                    }
                    value = code <= 0x7fu ? (uint8_t)code : (uint8_t)'?';
                } else return 0;
            } else if (value < 0x20u) return 0;
            if (n + 1u >= capacity) {
                network_json_string_error = 2u;
                return 0;
            }
            out[n++] = (char)value;
        }
        if (p >= length || json[p] != '"' || n == 0) return 0;
        out[n] = 0;
        return 1;
    }
    return 0;
}

/* Parse bounded, top-level step objects from the plan's steps array. */
static int network_json_parse_plan_steps(const char *json, uint32_t length,
                                         struct ai_plan_step *steps,
                                         uint32_t capacity) {
    uint32_t array_start = 0, array_end = 0;
    if (!network_json_find_array(json, length, "steps",
                                 &array_start, &array_end)) return -1;
    uint32_t p = array_start + 1u, count = 0;
    while (p + 1u < array_end) {
        network_json_skip_space(json, array_end, &p);
        if (p >= array_end - 1u || json[p] == ']') break;
        if (json[p] == ',') { ++p; continue; }
        if (json[p] != '{' || count >= capacity) return -1;
        uint32_t object_end = network_json_compound_end(json, array_end, p);
        if (object_end == 0 || object_end <= p) return -1;
        struct ai_plan_step *step = &steps[count];
        for (uint32_t k = 0; k < sizeof(*step); ++k)
            ((char *)step)[k] = 0;
        uint32_t object_length = object_end - p;
        if (!network_json_get_string(&json[p], object_length, "id",
                                     step->id, sizeof(step->id)) ||
            !network_json_get_string(&json[p], object_length, "kind",
                                     step->kind, sizeof(step->kind)) ||
            !network_json_get_string(&json[p], object_length, "description",
                                     step->description,
                                     sizeof(step->description)))
            return -1;
        ++count;
        p = object_end;
    }
    return (int)count;
}

static uint16_t network_append_text(char *out, uint16_t pos,
                                    const char *value) {
    while (*value != 0) out[pos++] = *value++;
    return pos;
}

static uint16_t network_append_decimal(char *out, uint16_t pos,
                                       uint16_t value) {
    char digits[5];
    uint16_t count = 0;
    do {
        digits[count++] = (char)('0' + (value % 10u));
        value = (uint16_t)(value / 10u);
    } while (value != 0 && count < sizeof(digits));
    while (count != 0) out[pos++] = digits[--count];
    return pos;
}

static uint16_t network_ai_build_plan_request(uint8_t *out,
                                               uint16_t capacity) {
    static const char goal[] =
        "Continue Project141: implement the native boot-time AI agent that "
        "uses the existing x86-64 kernel, VirtIO network, and Project141 "
        "gateway to autonomously develop, build, and test the operating "
        "system. Return a dependency-ordered, immediately actionable first "
        "implementation plan grounded in the supplied hardware inventory. "
        "Do not perform physical-disk writes.";
    char body[768];
    uint16_t body_length = 0;
    body_length = network_append_text(body, body_length,
        "{\"session_id\":\"");
    body_length = network_append_text(body, body_length, ai_session_id);
    body_length = network_append_text(body, body_length,
        "\",\"session_token\":\"");
    body_length = network_append_text(body, body_length, ai_session_token);
    body_length = network_append_text(body, body_length,
        "\",\"provider_id\":\"");
    body_length = network_append_text(body, body_length, ai_provider_id);
    body_length = network_append_text(body, body_length,
        "\",\"goal\":\"");
    body_length = network_append_text(body, body_length, goal);
    body_length = network_append_text(body, body_length, "\"}");
    if ((uint32_t)body_length + 256u >= capacity) return 0;

    uint16_t pos = 0;
    pos = network_append_text((char *)out, pos,
        "POST /v1/agent/plan HTTP/1.1\r\n"
        "Host: 10.0.2.2:8787\r\n"
        "Content-Type: application/json\r\n"
        "Content-Length: ");
    pos = network_append_decimal((char *)out, pos, body_length);
    pos = network_append_text((char *)out, pos,
        "\r\nConnection: close\r\n\r\n");
    for (uint16_t i = 0; i < body_length; ++i) out[pos++] = (uint8_t)body[i];
    return pos;
}



static int network_text_equal(const char *a, const char *b) {
    while (*a != 0 && *b != 0) {
        if (*a++ != *b++) return 0;
    }
    return *a == 0 && *b == 0;
}

static uint16_t network_append_json_string(char *out, uint16_t pos,
                                               uint16_t capacity,
                                               const char *value) {
    if (pos >= capacity) return 0;
    out[pos++] = '"';
    while (*value != 0) {
        uint8_t ch = (uint8_t)*value++;
        if (ch == '"' || ch == '\\') {
            if ((uint32_t)pos + 2u >= capacity) return 0;
            out[pos++] = '\\'; out[pos++] = (char)ch;
        } else if (ch < 0x20u) {
            if ((uint32_t)pos + 6u >= capacity) return 0;
            static const char hex[] = "0123456789abcdef";
            out[pos++] = '\\'; out[pos++] = 'u';
            out[pos++] = '0'; out[pos++] = '0';
            out[pos++] = hex[ch >> 4]; out[pos++] = hex[ch & 15u];
        } else {
            if ((uint32_t)pos + 2u >= capacity) return 0;
            out[pos++] = (char)ch;
        }
    }
    if (pos >= capacity) return 0;
    out[pos++] = '"';
    return pos;
}

static uint16_t network_ai_build_iteration_request(uint8_t *out,
                                                    uint16_t capacity) {
    if (!ai_task_received || ai_session_id[0] == 0 ||
        ai_session_token[0] == 0 || capacity < 1024u) return 0;
    uint16_t body_start = 256u, n = body_start;
    n = network_append_text((char *)out, n, "{\"session_id\":");
    n = network_append_json_string((char *)out, n, capacity, ai_session_id);
    if (!n) return 0;
    n = network_append_text((char *)out, n, ",\"session_token\":");
    n = network_append_json_string((char *)out, n, capacity, ai_session_token);
    if (!n) return 0;
    n = network_append_text((char *)out, n, ",\"provider_id\":");
    n = network_append_json_string((char *)out, n, capacity, ai_provider_id);
    if (!n) return 0;
    n = network_append_text((char *)out, n, ",\"goal\":");
    char goal[4096]; uint16_t g = 0;
    g = network_append_text(goal, g, ai_task_objective);
    g = network_append_text(goal, g, "\n\n");
    g = network_append_text(goal, g, ai_task_context);
    if (g + 1u >= sizeof(goal)) return 0;
    goal[g] = 0;
    n = network_append_json_string((char *)out, n, capacity, goal);
    if (!n) return 0;
    n = network_append_text((char *)out, n, ",\"task_kind\":");
    n = network_append_json_string((char *)out, n, capacity, ai_task_kind);
    if (!n) return 0;
    n = network_append_text((char *)out, n, ",\"workspace_manifest\":[");
    if (!n) return 0;
    for (uint32_t i = 0; i < agent_workspace_count(); ++i) {
        const struct agent_workspace_file *file = agent_workspace_get(i);
        if (!file || file->size > AGENT_WORKSPACE_MAX_FILE_SIZE) return 0;
        if (i) { if (n + 1u >= capacity) return 0; out[n++] = ','; }
        n = network_append_text((char *)out, n, "{\"path\":");
        n = network_append_json_string((char *)out, n, capacity, file->path);
        if (!n) return 0;
        n = network_append_text((char *)out, n, ",\"content\":");
        if (!n) return 0;
        n = network_append_json_string((char *)out, n, capacity, file->content);
        if (!n) return 0;
        n = network_append_text((char *)out, n, "}");
        if (!n) return 0;
    }
    n = network_append_text((char *)out, n, "]}");
    if (!n || n <= body_start) return 0;
    uint16_t body_length = (uint16_t)(n - body_start);
    char header[256]; uint16_t h = 0;
    h = network_append_text(header, h,
        "POST /v1/agent/iteration HTTP/1.1\r\n"
        "Host: 10.0.2.2:8787\r\nContent-Type: application/json\r\n"
        "Content-Length: ");
    h = network_append_decimal(header, h, body_length);
    h = network_append_text(header, h, "\r\nConnection: close\r\n\r\n");
    if ((uint32_t)h + body_length > capacity) return 0;
    /* Destination starts before source; copy forward to handle overlap. */
    for (uint32_t i = 0; i < body_length; ++i)
        out[h + i] = out[body_start + i];
    for (uint32_t i = 0; i < h; ++i) out[i] = (uint8_t)header[i];
    return (uint16_t)(h + body_length);
}


static uint16_t network_ai_build_task_request(uint8_t *out,
                                               uint16_t capacity) {
    if (!ai_plan_received || ai_selected_step_index >= ai_plan_step_count ||
        ai_session_id[0] == 0 || ai_session_token[0] == 0) return 0;
    char body[768];
    uint16_t n = 0;
    n = network_append_text(body, n, "{\"session_id\":");
    n = network_append_json_string(body, n, sizeof(body), ai_session_id);
    if (n == 0) return 0;
    n = network_append_text(body, n, ",\"session_token\":");
    n = network_append_json_string(body, n, sizeof(body), ai_session_token);
    if (n == 0) return 0;
    n = network_append_text(body, n, ",\"provider_id\":");
    n = network_append_json_string(body, n, sizeof(body), ai_provider_id);
    if (n == 0) return 0;
    n = network_append_text(body, n, ",\"step\":{\"id\":");
    n = network_append_json_string(body, n, sizeof(body), ai_plan_steps[ai_selected_step_index].id);
    if (n == 0) return 0;
    n = network_append_text(body, n, ",\"kind\":");
    n = network_append_json_string(body, n, sizeof(body), ai_plan_steps[ai_selected_step_index].kind);
    if (n == 0) return 0;
    n = network_append_text(body, n, ",\"description\":");
    n = network_append_json_string(body, n, sizeof(body), ai_plan_steps[ai_selected_step_index].description);
    if (n == 0) return 0;
    n = network_append_text(body, n, "}}");
    if (n == 0 || (uint32_t)n + 256u >= capacity) return 0;
    uint16_t pos = 0;
    pos = network_append_text((char *)out, pos,
        "POST /v1/agent/task HTTP/1.1\r\nHost: 10.0.2.2:8787\r\n"
        "Content-Type: application/json\r\nContent-Length: ");
    pos = network_append_decimal((char *)out, pos, n);
    pos = network_append_text((char *)out, pos, "\r\nConnection: close\r\n\r\n");
    if ((uint32_t)pos + n > capacity) return 0;
    for (uint16_t i = 0; i < n; ++i) out[pos++] = (uint8_t)body[i];
    return pos;
}

static int ollama_parse_model_list(void) {
    uint32_t body = 0;
    for (uint32_t i = 0; i + 3u < ai_http_response_length; ++i)
        if (ai_http_response[i] == '\r' && ai_http_response[i+1u] == '\n' &&
            ai_http_response[i+2u] == '\r' && ai_http_response[i+3u] == '\n') {
            body = i + 4u; break;
        }
    if (!body) return 0;
    uint32_t start = 0, finish = 0;
    if (!network_json_find_array(ai_http_response + body,
        ai_http_response_length - body, "models", &start, &finish)) return 0;
    ollama_model_count = 0;
    uint32_t p = start + 1u;
    while (p + 1u < finish && ollama_model_count < 8u) {
        network_json_skip_space(ai_http_response + body,
            ai_http_response_length - body, &p);
        if (p >= finish - 1u) break;
        if (ai_http_response[body + p] == ',') { ++p; continue; }
        if (ai_http_response[body + p] != '{') return 0;
        uint32_t end = network_json_compound_end(ai_http_response + body,
            ai_http_response_length - body, p);
        if (!end || end > finish) return 0;
        char name[96];
        if (network_json_get_string(ai_http_response + body + p, end - p,
                                    "name", name, sizeof(name))) {
            uint32_t n = 0;
            while (name[n] && n + 1u < sizeof(ollama_models[0])) {
                ollama_models[ollama_model_count][n] = name[n]; ++n;
            }
            ollama_models[ollama_model_count][n] = 0;
            ++ollama_model_count;
        }
        p = end;
    }
    return ollama_model_count != 0;
}

static const char *ai_provider_names[6] = {
    "OLLAMA - LOCAL SERVER",
    "GEMINI - AI STUDIO FREE TIER",
    "GROQ - FREE DEVELOPER TIER",
    "OPENROUTER - FREE MODELS",
    "OPENAI - API",
    "ANTHROPIC - API"
};

static void ai_provider_menu_redraw(void) {
    static const char *auth_names[] = {
        "NONE", "BEARER TOKEN", "QUERY API KEY", "ANTHROPIC API KEY"
    };
    if (!framebuffer_active) return;
    fb_progress(1, "AI CONNECTIONS - PROVIDER CATALOG", rgb(235, 190, 90));
    fb_progress(2, "UP/DOWN SELECT  ENTER CONNECT  ESC CLOSE", rgb(170, 205, 238));
    for (uint32_t i = 0; i < P141_AI_PROVIDER_COUNT; ++i) {
        char line[112]; uint32_t n = 0;
        line[n++] = (i == ai_provider_selected_index) ? '>' : ' ';
        line[n++] = ' '; line[n++] = (char)('1' + i); line[n++] = '.'; line[n++] = ' ';
        const char *name = ai_provider_names[i];
        while (*name && n + 1u < sizeof(line)) line[n++] = *name++;
        line[n] = 0;
        fb_progress(3u + i, line, i == ai_provider_selected_index
            ? rgb(95, 210, 160) : rgb(170, 205, 238));
    }

    const struct p141_ai_provider_definition *profile =
        p141_ai_provider_get((enum p141_ai_provider_id)ai_provider_selected_index);
    if (profile) {
        char line[256]; uint32_t n = 0;
        line[0] = 0;
        fb_append_text(line, sizeof(line), &n, "SERVER: ");
        fb_append_text(line, sizeof(line), &n, profile->default_host);
        fb_append_text(line, sizeof(line), &n, ":");
        fb_append_u32(line, sizeof(line), &n, profile->default_port);
        fb_progress(10, line, rgb(170, 205, 238));

        n = 0; line[0] = 0;
        fb_append_text(line, sizeof(line), &n, "AUTH: ");
        fb_append_text(line, sizeof(line), &n,
            (uint32_t)profile->auth < 4u ? auth_names[profile->auth] : "UNKNOWN");
        fb_append_text(line, sizeof(line), &n, "   TRANSPORT: ");
        fb_append_text(line, sizeof(line), &n,
            profile->tls_required ? "HTTPS/TLS REQUIRED" : "HTTP");
        fb_progress(11, line, rgb(170, 205, 238));

        n = 0; line[0] = 0;
        fb_append_text(line, sizeof(line), &n, "MODEL CATALOG: ");
        fb_append_text(line, sizeof(line), &n, profile->models_path);
        fb_progress(12, line, rgb(170, 205, 238));

        n = 0; line[0] = 0;
        fb_append_text(line, sizeof(line), &n, "CHAT API: ");
        fb_append_text(line, sizeof(line), &n, profile->chat_path);
        fb_progress(13, line, rgb(170, 205, 238));
    }
    fb_progress(14, "CLOUD TLS IS NOT YET AVAILABLE; NO CLOUD REQUEST IS SENT",
                rgb(235, 190, 90));
}

static void ai_provider_confirm(const char *input_method) {
    static const char *ids[6] = {
        "OLLAMA", "GEMINI", "GROQ", "OPENROUTER", "OPENAI", "ANTHROPIC"
    };
    if (!ai_provider_selection_active || ai_provider_selected_index >= 6u) return;
    const char *id = ids[ai_provider_selected_index];
    uint32_t n = 0;
    while (id[n] && n + 1u < sizeof(ai_provider_id)) {
        ai_provider_id[n] = id[n]; ++n;
    }
    ai_provider_id[n] = 0;
    serial_write("AI_PROVIDER_SELECTED id="); serial_write(ai_provider_id);
    serial_write(" input="); serial_write(input_method); serial_write("\n");
    if (ai_provider_selected_index != 0u) {
        fb_progress(1, "CLOUD HTTPS/TLS NOT IMPLEMENTED", rgb(240, 150, 100));
        fb_progress(2, "NO CLOUD REQUEST SENT; SELECT OLLAMA TO CONTINUE", rgb(235, 190, 90));
        serial_write("AI_PROVIDER_UNAVAILABLE reason=native_tls_not_implemented\n");
        return;
    }
    ai_provider_selection_active = 0;
    fb_progress(1, "OLLAMA SELECTED - WAITING FOR MODEL CATALOG", rgb(95, 210, 160));
    fb_progress(2, "CONNECTING TO LOCAL SERVER 192.168.1.133:11434", rgb(170, 205, 238));
    serial_write("OLLAMA_PROVIDER_ACTIVATED\n");
    if (router_mac_ready && network_config.configured) {
        ai_tcp_stage = 0;
        ai_tcp_connected = 0;
        ai_tcp_syn_sent = 0;
        ai_tcp_local_port = 49160u;
        ai_tcp_remote_sequence = 0;
        ai_tcp_local_sequence = 0x14106010u;
        network_ai_tcp_connect();
    } else {
        fb_progress(1, "OLLAMA SELECTED - WAITING FOR NETWORK ROUTE", rgb(235, 190, 90));
        serial_write("OLLAMA_WAITING_FOR_NETWORK_ROUTE\n");
    }
}
static void ollama_render_model_list(void) {
    fb_progress(1, "OLLAMA API CONNECTED - MODEL CATALOG", rgb(95, 210, 160));
    fb_progress(2, "ARROWS + ENTER TO SELECT / KEYS 1-8", rgb(170, 205, 238));
    ollama_models_loaded = 1;
    ollama_model_selection_active = 1;
    ollama_selected_model = 0;
    for (uint32_t i = 0; i < ollama_model_count; ++i) {
        char line[128]; uint32_t n = 0;
        line[n++] = (i == ollama_selected_model) ? '>' : ' ';
        line[n++] = ' '; line[n++] = (char)('1' + i); line[n++] = '.'; line[n++] = ' ';
        for (uint32_t j = 0; ollama_models[i][j] && n + 1u < sizeof(line); ++j)
            line[n++] = ollama_models[i][j];
        line[n] = 0;
        fb_progress(3u + i, line, (i == ollama_selected_model)
            ? rgb(95, 210, 160) : rgb(170, 205, 238));
        serial_write("OLLAMA_MODEL index="); serial_u32(i + 1u);
        serial_write(" name="); serial_write(ollama_models[i]); serial_write("\n");
    }
    ai_tcp_stage = 5;
    serial_write("OLLAMA_MODEL_CATALOG_READY count=");
    serial_u32(ollama_model_count); serial_write("\n");
}

static void ollama_model_menu_redraw(void) {
    if (!ollama_models_loaded) return;
    for (uint32_t i = 0; i < ollama_model_count; ++i) {
        char line[128]; uint32_t n = 0;
        line[n++] = (i == ollama_selected_model) ? '>' : ' ';
        line[n++] = ' '; line[n++] = (char)('1' + i); line[n++] = '.'; line[n++] = ' ';
        for (uint32_t j = 0; ollama_models[i][j] && n + 1u < sizeof(line); ++j)
            line[n++] = ollama_models[i][j];
        line[n] = 0;
        fb_progress(3u + i, line, (i == ollama_selected_model)
            ? rgb(95, 210, 160) : rgb(170, 205, 238));
    }
}

static void ollama_model_confirm(const char *input_method) {
    if (!ollama_models_loaded || ollama_selected_model >= ollama_model_count)
        return;
    ollama_model_selection_active = 0;
    console_message(ollama_models[ollama_selected_model]);
    serial_write("OLLAMA_MODEL_SELECTED index=");
    serial_u32(ollama_selected_model + 1u);
    serial_write(" name=");
    serial_write(ollama_models[ollama_selected_model]);
    serial_write(" input=");
    serial_write(input_method);
    serial_write("\n");
    ollama_start_selected_model();
}

static uint16_t ollama_build_chat_request(uint8_t *out, uint16_t capacity) {
    static const char system_prompt[] =
        "You are the planning component for Project141, a native x86-64 OS agent. "
        "Return only a JSON object with keys summary and steps. "
        "steps must contain 1 to 5 objects with id, kind, description. "
        "Allowed kind values: inspect, design, write_source_proposal, build, test, review. "
        "Make steps dependency ordered, concrete and safe. Never propose formatting, "
        "partitioning, or destructive writes to physical disks.";
    static const char user_prompt[] =
        "Create the first practical development plan for Project141's native agent. "
        "The kernel has a native task queue, workspace and audit journal, plus direct "
        "Ollama networking. Identify the next small implementation milestones. "
        "Return JSON only: {\"summary\":\"...\",\"steps\":[{\"id\":\"step-1\","
        "\"kind\":\"inspect\",\"description\":\"...\"}]}";
    if (!out || capacity < 1024u || ollama_selected_model >= ollama_model_count)
        return 0;
    uint16_t n = 256u;
    n = network_append_text((char *)out, n, "{\"model\":");
    n = network_append_json_string((char *)out, n, capacity,
                                   ollama_models[ollama_selected_model]);
    if (!n) return 0;
    n = network_append_text((char *)out, n,
        ",\"stream\":false,\"format\":\"json\",\"messages\":[{\"role\":\"system\",\"content\":");
    if (!n) return 0;
    n = network_append_json_string((char *)out, n, capacity, system_prompt);
    if (!n) return 0;
    n = network_append_text((char *)out, n,
        "},{\"role\":\"user\",\"content\":");
    if (!n) return 0;
    n = network_append_json_string((char *)out, n, capacity, user_prompt);
    if (!n) return 0;
    n = network_append_text((char *)out, n, "}]}" );
    if (!n || n <= 256u) return 0;
    uint16_t body_length = (uint16_t)(n - 256u);
    char header[256]; uint16_t h = 0;
    h = network_append_text(header, h,
        "POST /api/chat HTTP/1.1\r\n"
        "Host: 192.168.1.133:11434\r\n"
        "Content-Type: application/json\r\n"
        "Accept: application/json\r\n"
        "Content-Length: ");
    h = network_append_decimal(header, h, body_length);
    h = network_append_text(header, h, "\r\nConnection: close\r\n\r\n");
    if ((uint32_t)h + body_length > capacity) return 0;
    for (uint32_t i = 0; i < body_length; ++i)
        out[h + i] = out[256u + i];
    for (uint32_t i = 0; i < h; ++i) out[i] = (uint8_t)header[i];
    return (uint16_t)(h + body_length);
}

static struct agent_executor_job ai_active_job;
static uint16_t ollama_build_task_chat_request(uint8_t *out, uint16_t capacity) {
    static const char system_prompt[] =
        "You are a task worker for the native Project141 operating system. "
        "Return a concise Markdown result for the requested task. Use only facts "
        "provided in the task and workspace manifest. Do not claim to execute "
        "commands, inspect unavailable files, or modify source. Do not suggest "
        "destructive disk operations. For design, specify interfaces and state "
        "transitions. For source proposals, provide code as a proposal only.";
    char prompt[2048];
    if (!out || capacity < 1024u || !ai_active_job.step ||
        ollama_selected_model >= ollama_model_count) return 0;
    uint16_t p = 0;
    p = network_append_text(prompt, p, "Task ID: ");
    p = network_append_text(prompt, p, ai_active_job.step->id);
    p = network_append_text(prompt, p, "\nKind: ");
    p = network_append_text(prompt, p, ai_active_job.step->kind);
    p = network_append_text(prompt, p, "\nDescription: ");
    p = network_append_text(prompt, p, ai_active_job.step->description);
    p = network_append_text(prompt, p, "\nWorkspace manifest (paths and sizes): ");
    for (uint32_t i = 0; i < agent_workspace_count(); ++i) {
        const struct agent_workspace_file *file = agent_workspace_get(i);
        if (!file) continue;
        p = network_append_text(prompt, p, file->path);
        p = network_append_text(prompt, p, " ");
    }
    p = network_append_text(prompt, p,
        "\nProduce the requested task result. Clearly label assumptions and "
        "unknowns. Do not state that code was built or tests were run.");
    if (!p || p >= sizeof(prompt)) return 0;

    uint16_t n = 256u;
    n = network_append_text((char *)out, n, "{\"model\":");
    n = network_append_json_string((char *)out, n, capacity,
                                   ollama_models[ollama_selected_model]);
    if (!n) return 0;
    n = network_append_text((char *)out, n,
        ",\"stream\":false,\"messages\":[{\"role\":\"system\",\"content\":");
    if (!n) return 0;
    n = network_append_json_string((char *)out, n, capacity, system_prompt);
    if (!n) return 0;
    n = network_append_text((char *)out, n, "},{\"role\":\"user\",\"content\":");
    if (!n) return 0;
    n = network_append_json_string((char *)out, n, capacity, prompt);
    if (!n) return 0;
    n = network_append_text((char *)out, n, "}]}" );
    if (!n || n <= 256u) return 0;
    uint16_t body_length = (uint16_t)(n - 256u);
    char header[256]; uint16_t h = 0;
    h = network_append_text(header, h,
        "POST /api/chat HTTP/1.1\r\nHost: 192.168.1.133:11434\r\n"
        "Content-Type: application/json\r\nAccept: application/json\r\n"
        "Content-Length: ");
    h = network_append_decimal(header, h, body_length);
    h = network_append_text(header, h, "\r\nConnection: close\r\n\r\n");
    if ((uint32_t)h + body_length > capacity) return 0;
    for (uint32_t i = 0; i < body_length; ++i) out[h + i] = out[256u + i];
    for (uint32_t i = 0; i < h; ++i) out[i] = (uint8_t)header[i];
    return (uint16_t)(h + body_length);
}

static int ollama_accept_task_result(void) {
    uint32_t entity_length = 0;
    static char result[AGENT_WORKSPACE_MAX_FILE_SIZE + 1u];
    char path[64];
    if (!network_http_extract_body(ai_http_response, ai_http_response_length,
            ai_http_entity, sizeof(ai_http_entity), &entity_length)) {
        serial_write("AI_NATIVE_TASK_RESULT_REJECTED reason=http-entity-decode-failed response_bytes=");
        serial_u32(ai_http_response_length);
        serial_write("\n");
        return 0;
    }
    if (!network_json_get_string(ai_http_entity, entity_length, "content",
            result, sizeof(result))) {
        serial_write("AI_NATIVE_TASK_RESULT_REJECTED reason=");
        serial_write(network_json_string_error == 2u
            ? "content-exceeds-workspace-file-limit"
            : "content-missing-or-invalid-json-string");
        serial_write(" entity_bytes=");
        serial_u32(entity_length);
        serial_write(" content_capacity=");
        serial_u32(sizeof(result) - 1u);
        serial_write("\n");
        return 0;
    }
    uint32_t length = 0;
    while (length < sizeof(result) && result[length]) ++length;
    if (!length || length >= sizeof(result)) {
        serial_write("AI_NATIVE_TASK_RESULT_REJECTED reason=empty-or-unterminated-content\n");
        return 0;
    }
    if (!agent_executor_store_result(&ai_active_job, result, length,
                                     path, sizeof(path))) {
        serial_write("AI_NATIVE_TASK_RESULT_REJECTED reason=workspace-store-rejected bytes=");
        serial_u32(length);
        serial_write(" workspace_bytes=");
        serial_u32(agent_workspace_total_size());
        serial_write(" workspace_files=");
        serial_u32(agent_workspace_count());
        serial_write("\n");
        return 0;
    }
    serial_write("AI_NATIVE_TASK_RESULT_STORED id=");
    serial_write(ai_active_job.step->id);
    serial_write(" path=");
    serial_write(path);
    serial_write(" bytes=");
    serial_u32(length);
    serial_write("\n");
    serial_agent_step(ai_active_job.index, "DONE - RESULT STORED IN RAM",
        ai_active_job.step->id, ai_active_job.step->kind, path);
    serial_agent_progress("TASK_COMPLETED");
    return 1;
}

static void ollama_run_native_dispatcher(void) {
    for (uint32_t attempt = 0; attempt < AGENT_PLAN_MAX_STEPS; ++attempt) {
        struct agent_executor_job job;
        enum agent_executor_action action = agent_executor_next(&job);
        if (action == AGENT_EXECUTOR_IDLE) {
            serial_write("AI_NATIVE_DISPATCHER_IDLE\n");
            return;
        }
        if (action == AGENT_EXECUTOR_ERROR) {
            serial_write("AI_NATIVE_DISPATCHER_ERROR\n");
            return;
        }
        if (action == AGENT_EXECUTOR_BLOCKED) {
            serial_write("AI_NATIVE_TASK_BLOCKED kind=");
            if (job.step) serial_write(job.step->kind);
            serial_write(" reason=native-runner-not-implemented\n");
            continue;
        }
        ai_selected_step_index = job.index;
        fb_agent_refresh();
        if (job.step && network_text_equal(job.step->kind, "inspect")) {
            char result_path[64];
            if (agent_executor_run_local(&job, result_path, sizeof(result_path))) {
                serial_write("AI_NATIVE_INSPECT_COMPLETED path=");
                serial_write(result_path);
                serial_write(" workspace_files=");
                serial_u32(agent_workspace_count());
                serial_write(" workspace_bytes=");
                serial_u32(agent_workspace_total_size());
                serial_write("\n");
                serial_agent_progress("NATIVE_INSPECTION_DONE");
                continue;
            }
            (void)agent_plan_complete(job.index, 0);
            serial_write("AI_NATIVE_INSPECT_FAILED\n");
            return;
        }
        ai_active_job = job;
        ai_tcp_stage = 7;
        ai_tcp_connected = 0;
        ai_tcp_syn_sent = 0;
        ai_tcp_local_port = (uint16_t)(49200u + job.index);
        ai_tcp_remote_sequence = 0;
        ai_tcp_local_sequence = 0x14120010u + (job.index * 0x100u);
        ai_http_response_length = 0;
        for (uint32_t clear_i = 0; clear_i < sizeof(ai_http_response); ++clear_i)
            ai_http_response[clear_i] = 0;
        serial_write("AI_NATIVE_TASK_INFERENCE_START id=");
        serial_write(job.step->id);
        serial_write(" kind=");
        serial_write(job.step->kind);
        serial_write("\n");
        serial_agent_progress("TASK_INFERENCE_STARTED");
        network_ai_tcp_connect();
        return;
    }
}

static int ollama_accept_chat_plan(void) {
    uint32_t entity_length = 0;
    if (!network_http_extract_body(ai_http_response, ai_http_response_length,
            ai_http_entity, sizeof(ai_http_entity), &entity_length)) {
        serial_write("OLLAMA_CHAT_HTTP_BODY_DECODE_FAILED\n");
        return 0;
    }
    if (!network_json_get_string(ai_http_entity, entity_length, "content",
            ai_ollama_chat_content, sizeof(ai_ollama_chat_content)))
        return 0;
    uint32_t content_length = 0;
    while (content_length < sizeof(ai_ollama_chat_content) &&
           ai_ollama_chat_content[content_length]) ++content_length;
    if (!network_json_get_string(ai_ollama_chat_content, content_length,
            "summary", ai_plan_summary, sizeof(ai_plan_summary)))
        return 0;
    int parsed = network_json_parse_plan_steps(ai_ollama_chat_content,
        content_length, ai_plan_steps,
        sizeof(ai_plan_steps) / sizeof(ai_plan_steps[0]));
    if (parsed <= 0) return 0;
    agent_plan_reset();
    for (int i = 0; i < parsed; ++i) {
        if (!agent_plan_add(ai_plan_steps[i].id, ai_plan_steps[i].kind,
                            ai_plan_steps[i].description)) {
            agent_plan_reset();
            return 0;
        }
    }
    if (!agent_plan_finalize()) {
        agent_plan_reset();
        return 0;
    }
    ai_plan_step_count = (uint32_t)parsed;
    ai_plan_received = 1;
    fb_progress(1, "OLLAMA INFERENCE COMPLETE - NATIVE PLAN READY", rgb(95, 210, 160));
    fb_progress(2, "AGENT PLAN SUMMARY", rgb(170, 205, 238));
    fb_progress(3, ai_plan_summary, rgb(95, 210, 160));
    fb_progress(4, "NATIVE AGENT TASK QUEUE", rgb(170, 205, 238));
    serial_write("OLLAMA_CHAT_PLAN_READY steps=");
    serial_u32(ai_plan_step_count);
    serial_write(" summary=");
    serial_write(ai_plan_summary);
    serial_write("\n");
    serial_agent_progress("PLAN_LOADED");
    for (uint32_t i = 0; i < ai_plan_step_count; ++i) {
        serial_agent_step(i, "PENDING", ai_plan_steps[i].id,
                          ai_plan_steps[i].kind, ai_plan_steps[i].description);
        fb_plan_step_render(i, "PENDING", ai_plan_steps[i].id,
                            ai_plan_steps[i].kind);
    }
    ollama_run_native_dispatcher();
    return 1;
}

static void ollama_start_selected_model(void) {
    ai_tcp_stage = 6;
    ai_tcp_connected = 0;
    ai_tcp_syn_sent = 0;
    /* Fresh 4-tuple: catalogue connection used port 49160. */
    ai_tcp_local_port = 49161u;
    ai_tcp_remote_sequence = 0;
    ai_tcp_local_sequence = 0x14106110u;
    ai_http_response_length = 0;
    for (uint32_t i = 0; i < sizeof(ai_http_response); ++i)
        ai_http_response[i] = 0;
    ai_plan_received = 0;
    serial_write("OLLAMA_CHAT_REQUEST_START model=");
    serial_write(ollama_models[ollama_selected_model]);
    serial_write("\n");
    fb_progress(1, "OLLAMA: REQUESTING INITIAL AGENT PLAN", rgb(235, 190, 90));
    network_ai_tcp_connect();
}

static void network_ai_tcp_connect(void) {
    if (ai_tcp_syn_sent || !router_mac_ready || !network_config.configured)
        return;
    int result = network_tcp_send(router_mac, network_config.address,
                                  ollama_server_ip, ai_tcp_local_port, ollama_server_port,
                                  ai_tcp_local_sequence, 0,
                                  NETWORK_TCP_SYN, 32768, 0, 0, 0x0144);
    serial_write("OLLAMA_TCP_SYN_TX stage=");
    serial_hex(ai_tcp_stage);
    serial_write(" local_port=");
    serial_hex(ai_tcp_local_port);
    serial_write(" local_isn=");
    serial_hex(ai_tcp_local_sequence);
    serial_write(" result=");
    serial_hex((uint64_t)(uint32_t)result);
    serial_write("\n");
    if (result > 0) ai_tcp_syn_sent = 1;
}

/* Complete a received proposal/inspection and request the next supported step. */
static void network_ai_advance_plan(void) {
    ai_tcp_stage = 5; /* Terminal until the next supported step is connected. */
    if (!agent_plan_complete(ai_selected_step_index, 1)) {
        serial_write("AI_AGENT_STEP_COMPLETION_FAILED\n");
        (void)audit_append(0u, AUDIT_EVENT_TASK_OUTCOME,
                           ai_plan_steps[ai_selected_step_index].id,
                           "completion-failed", AUDIT_STATUS_FAILURE,
                           -1, 0, 0u);
        return;
    }
    if (audit_append(0u, AUDIT_EVENT_TASK_OUTCOME,
                     ai_plan_steps[ai_selected_step_index].id,
                     "completed", AUDIT_STATUS_SUCCESS, 0, 0, 0u) != AUDIT_OK) {
        serial_write("AI_AUDIT_OUTCOME_RECORD_FAILED\n");
    }
    serial_agent_step(ai_selected_step_index, "DONE",
        ai_plan_steps[ai_selected_step_index].id,
        ai_plan_steps[ai_selected_step_index].kind,
        ai_plan_steps[ai_selected_step_index].description);
    serial_agent_progress("TASK_COMPLETED");

    uint32_t next_index = 0;
    const struct agent_plan_step *next_step = 0;
    int claim = agent_plan_claim_next(&next_index, &next_step);
    if (claim == 0) {
        serial_write("AI_PLAN_ALL_SUPPORTED_STEPS_COMPLETED\n");
        return;
    }
    if (claim < 0 || next_step == 0) {
        serial_write("AI_AGENT_NEXT_STEP_CLAIM_FAILED\n");
        return;
    }

    ai_selected_step_index = next_index;
    serial_agent_step(next_index, "RUNNING",
        next_step->id, next_step->kind, next_step->description);
    serial_agent_progress("TASK_STARTED");
    if (audit_append(0u, AUDIT_EVENT_TASK_IDENTITY, next_step->id,
                     next_step->kind, AUDIT_STATUS_PENDING, 0, 0, 0u) != AUDIT_OK) {
        serial_write("AI_AUDIT_TASK_RECORD_FAILED\n");
    }

    /* No native build/test executor exists yet. Keep such a step claimed. */
    if (network_text_equal(next_step->kind, "build") ||
        network_text_equal(next_step->kind, "test")) {
        (void)agent_plan_block(next_index);
        serial_agent_step(next_index, "BLOCKED: NO NATIVE JOB EXECUTOR",
            next_step->id, next_step->kind, next_step->description);
        serial_agent_progress("TASK_BLOCKED");
        if (audit_append(0u, AUDIT_EVENT_TASK_OUTCOME, next_step->id,
                         "blocked-no-native-job-executor", AUDIT_STATUS_REJECTED,
                         -2, 0, 0u) != AUDIT_OK) {
            serial_write("AI_AUDIT_OUTCOME_RECORD_FAILED\n");
        }
        return;
    }

    ai_task_requested = 0;
    ai_task_received = 0;
    ai_iteration_requested = 0;
    ai_iteration_received = 0;
    ai_iteration_file_count = 0;
    for (uint32_t i = 0; i < sizeof(ai_task_id); ++i) ai_task_id[i] = 0;
    for (uint32_t i = 0; i < sizeof(ai_task_kind); ++i) ai_task_kind[i] = 0;
    for (uint32_t i = 0; i < sizeof(ai_task_objective); ++i) ai_task_objective[i] = 0;
    for (uint32_t i = 0; i < sizeof(ai_task_context); ++i) ai_task_context[i] = 0;
    for (uint32_t i = 0; i < sizeof(ai_iteration_summary); ++i)
        ai_iteration_summary[i] = 0;

    ai_tcp_stage = 3;
    ai_tcp_connected = 0;
    ai_tcp_syn_sent = 0;
    ai_tcp_local_port = (uint16_t)(49157u + next_index);
    ai_tcp_remote_sequence = 0;
    ai_tcp_local_sequence = 0x14100010u + (next_index * 0x100u);
    ai_http_response_length = 0;
    for (uint32_t i = 0; i < sizeof(ai_http_response); ++i)
        ai_http_response[i] = 0;
    network_ai_tcp_connect();
}

static void network_dns_query(void) {
    static const uint8_t query[] = {
        0x01,0x41, 0x01,0x00, 0x00,0x01, 0x00,0x00,
        0x00,0x00, 0x00,0x00,
        7,'e','x','a','m','p','l','e',
        3,'c','o','m', 0x00, 0x00,0x01, 0x00,0x01
    };
    if (dns_query_sent || !dns_next_hop_mac_ready) return;
    if ((network_config.dns[0] | network_config.dns[1] |
         network_config.dns[2] | network_config.dns[3]) == 0) return;
    int result = network_udp_send(dns_next_hop_mac, network_config.address,
                                  network_config.dns, 53000, 53,
                                  query, sizeof(query), 0x0143);
    serial_write("DNS_QUERY_TX result=");
    serial_hex((uint64_t)(uint32_t)result);
    serial_write("\n");
    if (result > 0) dns_query_sent = 1;
}

static void network_poll(void) {
    int length = virtio_net_receive(network_rx_buffer,
                                    sizeof(network_rx_buffer));
    if (length <= 0) return;

    ++network_rx_packets;
    network_dhcp_process(network_rx_buffer, (uint32_t)length);
    uint8_t arp_sender_mac[6];
    uint8_t arp_sender_ip[4];
    if (network_config.configured &&
        network_arp_process(network_rx_buffer, (uint32_t)length,
                            network_config.address,
                            arp_sender_mac, arp_sender_ip)) {
        serial_write("ARP_REPLY_RX address=");
        serial_ipv4(arp_sender_ip);
        serial_write(" mac=");
        for (uint32_t i = 0; i < 6; ++i) {
            if (i != 0) serial_putc(':');
            serial_hex(arp_sender_mac[i]);
        }
        serial_write("\n");
        if (!router_mac_ready &&
            network_ip_equal(arp_sender_ip, network_config.gateway)) {
            for (uint32_t i = 0; i < 6; ++i) router_mac[i] = arp_sender_mac[i];
            router_mac_ready = 1;
            fb_progress(1, "NETWORK ROUTE: READY", rgb(95, 210, 160));
            network_icmp_ping_router();
            serial_write("NETWORK_ROUTE_READY_WAITING_FOR_AI_PROVIDER_SELECTION\n");
            if (!ai_provider_selection_active && command_equals(ai_provider_id, "OLLAMA")) {
                ai_tcp_stage = 0;
                ai_tcp_connected = 0;
                ai_tcp_syn_sent = 0;
                ai_tcp_local_port = 49160u;
                ai_tcp_remote_sequence = 0;
                ai_tcp_local_sequence = 0x14106010u;
                network_ai_tcp_connect();
            }
        }
        if (!dns_next_hop_mac_ready &&
            network_ip_equal(arp_sender_ip, dns_next_hop)) {
            for (uint32_t i = 0; i < 6; ++i)
                dns_next_hop_mac[i] = arp_sender_mac[i];
            dns_next_hop_mac_ready = 1;
            network_dns_query();
        }
    }
    uint8_t source_ip[4], destination_ip[4], protocol;
    const uint8_t *ip_payload;
    uint16_t ip_payload_length;
    if (network_ipv4_process(network_rx_buffer, (uint32_t)length,
                             source_ip, destination_ip, &protocol,
                             &ip_payload, &ip_payload_length)) {
        if (protocol == 1 && ip_payload_length >= 8 &&
            ip_payload[0] == 0 && ip_payload[1] == 0 &&
            ip_payload[4] == 0x01 && ip_payload[5] == 0x41 &&
            network_checksum(ip_payload, ip_payload_length) == 0) {
            serial_write("ICMP_ECHO_REPLY_RX address=");
            serial_ipv4(source_ip);
            serial_write("\n");
        } else if (protocol == 17) {
            uint16_t source_port, destination_port, udp_payload_length;
            const uint8_t *udp_payload;
            if (network_udp_process(source_ip, destination_ip, ip_payload,
                                    ip_payload_length, &source_port,
                                    &destination_port, &udp_payload,
                                    &udp_payload_length) &&
                source_port == 53 && destination_port == 53000) {
                int dns_result = network_dns_parse_a(udp_payload,
                                                      udp_payload_length,
                                                      0x0141,
                                                      dns_resolved_address);
                if (dns_result > 0 && !dns_name_resolved) {
                    dns_name_resolved = 1;
                    serial_write("DNS_A_RECORD example.com=");
                    serial_ipv4(dns_resolved_address);
                    serial_write("\n");
                } else if (dns_result < 0) {
                    serial_write("DNS_RESPONSE_INVALID\n");
                } else if (dns_result == 0) {
                    serial_write("DNS_RESPONSE_NO_A_RECORD\n");
                }
            }
        } else if (protocol == 6) {
            uint16_t source_port, destination_port, tcp_payload_length;
            uint32_t sequence, acknowledgement;
            uint8_t flags;
            const uint8_t *tcp_payload;
            if (network_tcp_process(source_ip, destination_ip, ip_payload,
                                    ip_payload_length, &source_port,
                                    &destination_port, &sequence,
                                    &acknowledgement, &flags, &tcp_payload,
                                    &tcp_payload_length)) {
                /* Pure ACKs are routine TCP flow control. Keep the serial
                 * trace focused on connection transitions and actual data. */
                if (tcp_payload_length != 0u ||
                    (flags & (NETWORK_TCP_SYN | NETWORK_TCP_FIN | NETWORK_TCP_RST)) != 0u) {
                    serial_write("TCP_PACKET_RX src_port=");
                    serial_hex(source_port);
                    serial_write(" dst_port=");
                    serial_hex(destination_port);
                    serial_write(" flags=");
                    serial_hex(flags);
                    serial_write(" seq=");
                    serial_hex(sequence);
                    serial_write(" ack=");
                    serial_hex(acknowledgement);
                    serial_write(" payload=");
                    serial_hex(tcp_payload_length);
                    serial_write("\n");
                }
                if (source_port == ollama_server_port && destination_port == ai_tcp_local_port &&
                    network_ip_equal(source_ip, ollama_server_ip)) {
                if (!ai_tcp_connected && ai_tcp_syn_sent &&
                    (flags & (NETWORK_TCP_SYN | NETWORK_TCP_ACK)) ==
                        (NETWORK_TCP_SYN | NETWORK_TCP_ACK) &&
                    acknowledgement == ai_tcp_local_sequence + 1u) {
                    ai_tcp_remote_sequence = sequence + 1u;
                    /* Complete the three-way handshake with a standalone ACK
                     * before preparing/sending HTTP. This is deliberately
                     * separate from the first data segment so a slow request
                     * builder cannot leave the peer retransmitting SYN-ACK. */
                    int handshake_ack_result = network_tcp_send(
                        router_mac, network_config.address,
                        ollama_server_ip, ai_tcp_local_port, ollama_server_port,
                        ai_tcp_local_sequence + 1u, ai_tcp_remote_sequence,
                        NETWORK_TCP_ACK, 32768, 0, 0, 0x0149);
                    serial_write("OLLAMA_TCP_HANDSHAKE_ACK_TX result=");
                    serial_hex((uint64_t)(uint32_t)handshake_ack_result);
                    serial_write(" stage=");
                    serial_hex(ai_tcp_stage);
                    serial_write("\n");
                    if (handshake_ack_result <= 0) {
                        serial_write("OLLAMA_TCP_HANDSHAKE_ACK_FAILED\n");
                        return;
                    }
                    static const uint8_t health_request[] =
                        "GET /api/tags HTTP/1.1\r\n"
                        "Host: 192.168.1.133:11434\r\n"
                        "Accept: application/json\r\n"
                        "Connection: close\r\n\r\n";
                    static const uint8_t session_request[] =
                        "POST /v1/sessions HTTP/1.1\r\n"
                        "Host: 10.0.2.2:8787\r\n"
                        "Content-Type: application/json\r\n"
                        "Content-Length: 111\r\n"
                        "Connection: close\r\n\r\n"
                        "{\"device_id\":\"project141-qemu\",\"inventory\":{\"architecture\":\"x86_64\",\"target_hardware\":{\"status\":\"not_probed\"}}}";
                    uint8_t plan_request[1200];
                    uint8_t task_request[1200];
                    const uint8_t *request = ai_tcp_stage == 0 ?
                        health_request : session_request;
                    uint16_t request_length = ai_tcp_stage == 0 ?
                        (uint16_t)(sizeof(health_request) - 1u) :
                        (uint16_t)(sizeof(session_request) - 1u);
                    if (ai_tcp_stage == 6) {
                        request_length = ollama_build_chat_request(
                            ai_ollama_chat_request, sizeof(ai_ollama_chat_request));
                        request = ai_ollama_chat_request;
                    } else if (ai_tcp_stage == 7) {
                        request_length = ollama_build_task_chat_request(
                            ai_ollama_chat_request, sizeof(ai_ollama_chat_request));
                        request = ai_ollama_chat_request;
                    }
                    if (ai_tcp_stage == 2) {
                        request_length = network_ai_build_plan_request(
                            plan_request, sizeof(plan_request));
                        request = plan_request;
                    } else if (ai_tcp_stage == 3) {
                        request_length = network_ai_build_task_request(
                            task_request, sizeof(task_request));
                        request = task_request;
                    }
                    if (ai_tcp_stage == 4) {
                        request_length = network_ai_build_iteration_request(
                            ai_iteration_request, sizeof(ai_iteration_request));
                        request = ai_iteration_request;
                    }
                    if (request_length == 0) {
                        serial_write(ai_tcp_stage == 4 ?
                            "AI_ITERATION_REQUEST_BUILD_FAILED\\n" :
                            "AI_GATEWAY_HTTP_REQUEST_BUILD_FAILED\\n");
                    }
                    int request_result = network_tcp_send_stream(
                        router_mac, network_config.address,
                        ollama_server_ip, ai_tcp_local_port, ollama_server_port,
                        ai_tcp_local_sequence + 1u, ai_tcp_remote_sequence,
                        NETWORK_TCP_ACK | NETWORK_TCP_PSH, 32768,
                        request, request_length, (uint16_t)(0x0145u + ai_tcp_stage));
                    if (request_result > 0) {
                        ai_tcp_local_sequence += 1u + request_length;
                        ai_tcp_connected = 1;
                        fb_progress(1, "OLLAMA: TCP CONNECTED", rgb(95, 210, 160));
                        serial_write("OLLAMA_TCP_CONNECTED port=11434\n");
                        if (ai_tcp_stage == 0)
                            serial_write("OLLAMA_HTTP_MODEL_CATALOG_REQUEST_TX\n");
                        else if (ai_tcp_stage == 6) {
                            serial_write("OLLAMA_HTTP_CHAT_REQUEST_TX bytes=");
                            serial_hex(request_length);
                            serial_write("\n");
                        } else if (ai_tcp_stage == 7) {
                            serial_write("AI_NATIVE_TASK_CHAT_REQUEST_TX bytes=");
                            serial_hex(request_length);
                            serial_write("\n");
                        } else if (ai_tcp_stage == 1)
                            serial_write("AI_GATEWAY_HTTP_SESSION_REQUEST_TX\n");
                        else if (ai_tcp_stage == 2) {
                            ai_plan_requested = 1;
                            fb_progress(3, "AI PLAN: REQUEST SENT - WAITING FOR MODEL", rgb(235, 190, 90));
                            serial_write("AI_GATEWAY_HTTP_PLAN_REQUEST_TX\n");
                        } else if (ai_tcp_stage == 3) {
                            ai_task_requested = 1;
                            fb_progress(20, "AI TASK: REQUEST SENT", rgb(235, 190, 90));
                            serial_write("AI_GATEWAY_HTTP_TASK_REQUEST_TX\n");
                        } else if (ai_tcp_stage == 4) {
                            ai_iteration_requested = 1;
                            fb_progress(23, "AI ITERATION: SOURCE SNAPSHOT SENT", rgb(235, 190, 90));
                            serial_write("AI_GATEWAY_HTTP_ITERATION_REQUEST_TX bytes=");
                            serial_hex(request_length);
                            serial_write("\n");
                        }
                    }
                } else if ((flags & NETWORK_TCP_RST) != 0) {
                    fb_progress(3, "AI PLAN: CONNECTION RESET - CHECK SERIAL LOG", rgb(240, 110, 110));
                    serial_write("AI_GATEWAY_TCP_RESET_RX stage=");
                    serial_hex(ai_tcp_stage);
                    serial_write(" port=");
                    serial_hex(ai_tcp_local_port);
                    serial_write("\n");
                    if (ai_tcp_stage == 7 && ai_active_job.step) {
                        (void)agent_plan_complete(ai_active_job.index, 0);
                        (void)audit_append(0u, AUDIT_EVENT_TASK_OUTCOME,
                            ai_active_job.step->id, "ollama-tcp-reset",
                            AUDIT_STATUS_FAILURE, -3, 0, 0u);
                        serial_write("AI_NATIVE_TASK_FAILED reason=tcp-reset id=");
                        serial_write(ai_active_job.step->id);
                        serial_write("\n");
                        serial_agent_progress("TASK_FAILED_TCP_RESET");
                        ai_tcp_stage = 5;
                    }
                    ai_tcp_connected = 0;
                    ai_tcp_syn_sent = 0;
                } else if (ai_tcp_connected) {
                    if (sequence != ai_tcp_remote_sequence) {
                        if (tcp_payload_length != 0 ||
                            (flags & NETWORK_TCP_FIN) != 0) {
                            serial_write(sequence < ai_tcp_remote_sequence ?
                                "AI_GATEWAY_TCP_DUPLICATE_SEGMENT\n" :
                                "AI_GATEWAY_TCP_OUT_OF_ORDER_SEGMENT\n");
                            (void)network_tcp_send(
                                router_mac, network_config.address,
                                ollama_server_ip, ai_tcp_local_port, ollama_server_port,
                                ai_tcp_local_sequence, ai_tcp_remote_sequence,
                                NETWORK_TCP_ACK, 32768, 0, 0, 0x0147);
                        }
                    } else {
                    if (tcp_payload_length != 0) {
                        uint32_t room = (uint32_t)sizeof(ai_http_response) -
                                        ai_http_response_length;
                        uint16_t copy = tcp_payload_length < room ?
                                        tcp_payload_length : (uint16_t)room;
                        for (uint32_t i = 0; i < copy; ++i)
                            ai_http_response[ai_http_response_length + i] =
                                (char)tcp_payload[i];
                        ai_http_response_length += copy;
                        serial_write("OLLAMA_HTTP_DATA_RX stage=");
                        serial_hex(ai_tcp_stage);
                        serial_write(" seq=");
                        serial_hex(sequence);
                        serial_write(" bytes=");
                        serial_hex(tcp_payload_length);
                        serial_write(" copied=");
                        serial_hex(copy);
                        serial_write(" total=");
                        serial_hex(ai_http_response_length);
                        serial_write("\n");
                        if (copy != tcp_payload_length)
                            serial_write("OLLAMA_HTTP_RESPONSE_BUFFER_FULL\n");
                        ai_tcp_remote_sequence += tcp_payload_length;
                        if (ai_tcp_stage == 6 &&
                            network_text_contains(ai_http_response,
                                ai_http_response_length, "HTTP/1.1 ")) {
                            uint32_t status_pos = 0;
                            while (status_pos + 9u < ai_http_response_length &&
                                   !(ai_http_response[status_pos] == '\r' &&
                                     ai_http_response[status_pos + 1u] == '\n'))
                                ++status_pos;
                            if (status_pos + 9u < ai_http_response_length) {
                                serial_write("OLLAMA_CHAT_HTTP_STATUS ");
                                for (uint32_t j = 9; j < status_pos; ++j)
                                    serial_putc(ai_http_response[j]);
                                serial_write("\n");
                            }
                        }
                        if (ai_tcp_stage == 2 &&
                            network_text_contains(ai_http_response,
                                ai_http_response_length, "HTTP/1.1 ")) {
                            uint32_t p = 0;
                            while (p + 9u < ai_http_response_length &&
                                   !(ai_http_response[p] == '\r' &&
                                     ai_http_response[p + 1u] == '\n')) ++p;
                            if (p + 9u < ai_http_response_length) {
                                serial_write("AI_GATEWAY_HTTP_STATUS ");
                                for (uint32_t j = 9; j < p; ++j)
                                    serial_putc(ai_http_response[j]);
                                serial_write("\n");
                            }
                        }
                        if (ai_tcp_stage == 0 &&
                            network_text_contains(ai_http_response,
                                ai_http_response_length, "HTTP/1.1 200")) {
                            ai_http_health_reported = 1;
                            fb_progress(1, "OLLAMA HTTP API REACHABLE", rgb(95, 210, 160));
                            serial_write("OLLAMA_HTTP_API_REACHABLE\n");
                        }
                        if (ai_tcp_stage == 1 && !ai_session_created &&
                            network_json_get_string(ai_http_response,
                                ai_http_response_length, "session_id",
                                ai_session_id, sizeof(ai_session_id)) &&
                            network_json_get_string(ai_http_response,
                                ai_http_response_length, "session_token",
                                ai_session_token, sizeof(ai_session_token))) {
                            ai_session_created = 1;
                            fb_progress(2, "AI SESSION: CREATED", rgb(95, 210, 160));
                            serial_write("AI_GATEWAY_SESSION_CREATED\n");
                        }
                        if (ai_tcp_stage == 2 && !ai_plan_received &&
                            network_http_response_complete(ai_http_response,
                                ai_http_response_length) &&
                            network_text_contains(ai_http_response,
                                ai_http_response_length, "\"execution_status\"") &&
                            network_text_contains(ai_http_response,
                                ai_http_response_length, "proposal_only") &&
                            network_text_contains(ai_http_response,
                                ai_http_response_length, "\"plan\"") &&
                            network_json_get_string(ai_http_response,
                                ai_http_response_length, "summary",
                                ai_plan_summary, sizeof(ai_plan_summary))) {
                            int parsed_steps = network_json_parse_plan_steps(
                                ai_http_response, ai_http_response_length,
                                ai_plan_steps, sizeof(ai_plan_steps) /
                                sizeof(ai_plan_steps[0]));
                            int queue_valid = parsed_steps > 0;
                            agent_plan_reset();
                            for (int step_i = 0; queue_valid && step_i < parsed_steps;
                                 ++step_i) {
                                queue_valid = agent_plan_add(
                                    ai_plan_steps[step_i].id,
                                    ai_plan_steps[step_i].kind,
                                    ai_plan_steps[step_i].description);
                            }
                            if (queue_valid && agent_plan_finalize()) {
                                ai_plan_received = 1;
                                ai_plan_step_count = (uint32_t)parsed_steps;
                            fb_progress(3, "AI PLAN: RECEIVED", rgb(95, 210, 160));
                            fb_progress(4, "PLAN SUMMARY:", rgb(170, 205, 238));
                            fb_progress(5, ai_plan_summary[0] ? ai_plan_summary :
                                        "SUMMARY UNAVAILABLE", rgb(95, 210, 160));
                            fb_progress(6, "PLAN STEPS:", rgb(170, 205, 238));
                            serial_write("AI_GATEWAY_PLAN_RECEIVED\n");
                            serial_write("AI_PLAN_SUMMARY ");
                            serial_write(ai_plan_summary[0] ? ai_plan_summary : "(empty)");
                            serial_write("\nAI_PLAN_STEP_COUNT ");
                            serial_u32(ai_plan_step_count);
                            serial_write("\n");
                            serial_write("[BOOT] PHASE 5/5 DONE: OLLAMA MODEL CATALOG\n");
                            serial_write("\n========== AGENT EXECUTION PLAN ==========\n");
                            serial_agent_progress("PLAN_LOADED");
                            for (uint32_t step_i = 0;
                                 step_i < ai_plan_step_count; ++step_i) {
                                serial_agent_step(step_i, "PENDING",
                                    ai_plan_steps[step_i].id,
                                    ai_plan_steps[step_i].kind,
                                    ai_plan_steps[step_i].description);
                                fb_plan_step_render(step_i, "PENDING",
                                    ai_plan_steps[step_i].id,
                                    ai_plan_steps[step_i].kind);
                            }
                            uint32_t selected_index = 0;
                            const struct agent_plan_step *selected_step = 0;
                            if (agent_plan_claim_next(&selected_index, &selected_step) == 1) {
                                ai_selected_step_index = selected_index;
                                serial_agent_step(selected_index, "RUNNING",
                                    selected_step->id, selected_step->kind,
                                    selected_step->description);
                                serial_agent_progress("TASK_STARTED");
                                if (audit_append(0u, AUDIT_EVENT_TASK_IDENTITY,
                                        selected_step->id, selected_step->kind,
                                        AUDIT_STATUS_PENDING, 0, 0, 0u) != AUDIT_OK) {
                                    serial_write("AI_AUDIT_TASK_RECORD_FAILED\n");
                                }
                                fb_progress(19, "CURRENT TASK DETAILS - FIRST STEP CLAIMED",
                                            rgb(95, 210, 160));
                            } else {
                                serial_write("AI_AGENT_TASK_SELECTION_FAILED\n");
                                fb_progress(19, "CURRENT TASK DETAILS - SELECTION FAILED",
                                            rgb(235, 110, 100));
                            }
                            } else {
                                serial_write("AI_PLAN_STEP_PARSE_FAILED\n");
                            }
                        }
                    }
                    if ((flags & NETWORK_TCP_FIN) != 0) {
                        serial_write("OLLAMA_TCP_FIN_RX stage=");
                        serial_hex(ai_tcp_stage);
                        serial_write(" response_bytes=");
                        serial_hex(ai_http_response_length);
                        serial_write("\n");
                        ++ai_tcp_remote_sequence;
                        /* TCP FIN consumes one sequence number and must be
                         * acknowledged before the dispatcher opens another
                         * Ollama connection. */
                        (void)network_tcp_send(
                            router_mac, network_config.address,
                            ollama_server_ip, ai_tcp_local_port, ollama_server_port,
                            ai_tcp_local_sequence, ai_tcp_remote_sequence,
                            NETWORK_TCP_ACK, 32768, 0, 0, 0x0148);
                        serial_write("OLLAMA_TCP_FIN_ACK_TX port=");
                        serial_hex(ai_tcp_local_port);
                        serial_write("\n");
                        if (ai_tcp_stage == 6) {
                            /* Retire the completed plan-request connection BEFORE
                             * accepting the plan: ollama_accept_chat_plan() starts
                             * the native dispatcher, which may immediately open the
                             * next TCP connection. Do not overwrite that new state
                             * after the dispatcher returns. */
                            ai_tcp_stage = 5;
                            ai_tcp_connected = 0;
                            ai_tcp_syn_sent = 0;
                            if (ollama_accept_chat_plan()) {
                                serial_write("OLLAMA_CHAT_RESPONSE_ACCEPTED\n");
                            } else {
                                fb_progress(1, "OLLAMA CHAT RESPONSE OR PLAN INVALID", rgb(240, 110, 110));
                                serial_write("OLLAMA_CHAT_PLAN_PARSE_FAILED bytes=");
                                serial_u32(ai_http_response_length);
                                serial_write("\n");
                                for (uint32_t i = 0; i < ai_http_response_length; ++i) {
                                    uint8_t ch = (uint8_t)ai_http_response[i];
                                    serial_putc((ch >= 32u && ch <= 126u) ? (char)ch : '.');
                                }
                                serial_write("\n");
                            }
                        } else if (ai_tcp_stage == 7) {
                            if (ollama_accept_task_result()) {
                                serial_write("AI_NATIVE_TASK_RESULT_ACCEPTED\n");
                            } else {
                                serial_write("AI_NATIVE_TASK_RESULT_REJECTED id=");
                                if (ai_active_job.step) serial_write(ai_active_job.step->id);
                                serial_write("\n");
                                if (ai_active_job.step)
                                    (void)agent_plan_complete(ai_active_job.index, 0);
                                serial_agent_progress("TASK_FAILED");
                            }
                            ai_tcp_stage = 5;
                            ai_tcp_connected = 0;
                            ai_tcp_syn_sent = 0;
                            ollama_run_native_dispatcher();
                        }
                        if (ai_tcp_stage == 0 && !ollama_models_loaded) {
                            if (ollama_parse_model_list()) {
                                ollama_render_model_list();
                            } else {
                                fb_progress(1, "OLLAMA MODEL CATALOG PARSE FAILED", rgb(240, 110, 110));
                                serial_write("OLLAMA_MODEL_CATALOG_PARSE_FAILED\\n");
                            }
                            /* Never fall back to the old host-gateway session flow. */
                            ai_tcp_stage = 5;
                            ai_tcp_connected = 0;
                            ai_tcp_syn_sent = 0;
                        }
                        if (ai_tcp_stage == 2 && !ai_plan_received) {
                            serial_write("AI_GATEWAY_HTTP_RESPONSE_FIN bytes=");
                            serial_hex(ai_http_response_length);
                            serial_write(" complete=");
                            serial_hex(network_http_response_complete(
                                ai_http_response, ai_http_response_length));
                            serial_write("\nAI_GATEWAY_HTTP_RESPONSE_BEGIN\n");
                            for (uint32_t dump_i = 0;
                                 dump_i < ai_http_response_length; ++dump_i) {
                                uint8_t ch = (uint8_t)ai_http_response[dump_i];
                                serial_putc((ch >= 32u && ch <= 126u) ?
                                            (char)ch : '.');
                            }
                            serial_write("\nAI_GATEWAY_HTTP_RESPONSE_END\n");
                        }
                        if (ai_tcp_stage == 4 && !ai_iteration_received) {
                            serial_write("AI_GATEWAY_ITERATION_RESPONSE bytes=");
                            serial_hex(ai_http_response_length);
                            serial_write(" complete=");
                            serial_hex(network_http_response_complete(
                                ai_http_response, ai_http_response_length));
                            serial_write("\nAI_GATEWAY_ITERATION_RESPONSE_BEGIN\n");
                            for (uint32_t dump_i = 0;
                                 dump_i < ai_http_response_length; ++dump_i) {
                                uint8_t ch = (uint8_t)ai_http_response[dump_i];
                                serial_putc((ch >= 32u && ch <= 126u) ?
                                            (char)ch : '.');
                            }
                            serial_write("\nAI_GATEWAY_ITERATION_RESPONSE_END\n");
                        }
                    }
                        if (ai_tcp_stage == 3 && !ai_task_received &&
                            network_http_response_complete(ai_http_response, ai_http_response_length) &&
                            network_text_contains(ai_http_response, ai_http_response_length, "\"execution_status\"") &&
                            network_text_contains(ai_http_response, ai_http_response_length, "proposal_only") &&
                            network_text_contains(ai_http_response, ai_http_response_length, "\"task\"") &&
                            network_json_get_string(ai_http_response, ai_http_response_length, "task_id", ai_task_id, sizeof(ai_task_id)) &&
                            network_text_equal(ai_task_id, ai_plan_steps[ai_selected_step_index].id) &&
                            network_json_get_string(ai_http_response, ai_http_response_length, "kind", ai_task_kind, sizeof(ai_task_kind)) &&
                            network_text_equal(ai_task_kind, ai_plan_steps[ai_selected_step_index].kind) &&
                            network_json_get_string(ai_http_response, ai_http_response_length, "objective", ai_task_objective, sizeof(ai_task_objective)) &&
                            network_json_get_string(ai_http_response, ai_http_response_length, "context", ai_task_context, sizeof(ai_task_context)) &&
                            network_json_get_string(ai_http_response, ai_http_response_length, "risk_level", ai_task_risk, sizeof(ai_task_risk)) &&
                            network_json_get_string(ai_http_response, ai_http_response_length, "execution_mode", ai_task_execution_mode, sizeof(ai_task_execution_mode)) &&
                            network_text_equal(ai_task_execution_mode, "proposal_only")) {
                            ai_task_received = 1;
                            serial_write("AI_GATEWAY_TASK_RECEIVED id=");
                            serial_write(ai_task_id);
                            serial_write(" verified_kind=");
                            serial_write(ai_task_kind);
                            serial_write(" ");
                            serial_write(ai_plan_steps[ai_selected_step_index].id);
                            serial_write(" kind=");
                            serial_write(ai_plan_steps[ai_selected_step_index].kind);
                            serial_write("\nAI_TASK_OBJECTIVE ");
                            serial_write(ai_task_objective);
                            serial_write("\nAI_TASK_RISK ");
                            serial_write(ai_task_risk);
                            serial_write("\nAI_TASK_EXECUTION_MODE ");
                            serial_write(ai_task_execution_mode);
                            serial_write("\nAI_TASK_CONTEXT ");
                            serial_write(ai_task_context);
                            serial_write("\n");
                            fb_progress(20, "NATIVE AGENT: TASK SPEC RECEIVED", rgb(95, 210, 160));
                            fb_progress(21, ai_task_objective, rgb(95, 210, 160));
                            fb_progress(22, "TASK MODE: PROPOSAL ONLY", rgb(235, 190, 90));
                        }
                    if (ai_tcp_stage == 4 && !ai_iteration_received &&
                        network_http_response_complete(ai_http_response,
                            ai_http_response_length) &&
                        network_text_contains(ai_http_response,
                            ai_http_response_length, "\"bounded_change_set\"") &&
                        network_json_get_string(ai_http_response,
                            ai_http_response_length, "summary",
                            ai_iteration_summary, sizeof(ai_iteration_summary))) {
                        uint32_t files_start = 0, files_end = 0;
                        if (network_json_find_array(ai_http_response,
                                ai_http_response_length, "files",
                                &files_start, &files_end)) {
                            uint32_t p = files_start + 1u;
                            uint32_t proposed_total = agent_workspace_total_size();
                            uint32_t proposed_new_files = 0;
                            uint8_t valid = 1;
                            ai_iteration_file_count = 0;
                            while (p < files_end - 1u) {
                                network_json_skip_space(ai_http_response,
                                    files_end, &p);
                                if (p >= files_end - 1u ||
                                    ai_http_response[p] == ']') break;
                                if (ai_http_response[p] == ',') { ++p; continue; }
                                if (ai_http_response[p] != '{' ||
                                    ai_iteration_file_count >= 5u) {
                                    valid = 0; break;
                                }
                                uint32_t object_end = network_json_compound_end(
                                    ai_http_response, files_end, p);
                                if (object_end == 0) { valid = 0; break; }
                                struct ai_iteration_proposal_file *proposal =
                                    &ai_iteration_files[ai_iteration_file_count];
                                uint32_t object_length = object_end - p;
                                if (!network_json_get_string(&ai_http_response[p],
                                        object_length, "path", proposal->path,
                                        sizeof(proposal->path)) ||
                                    !network_json_get_string(&ai_http_response[p],
                                        object_length, "content", proposal->content,
                                        sizeof(proposal->content))) {
                                    valid = 0; break;
                                }
                                proposal->size = 0;
                                while (proposal->size < sizeof(proposal->content) &&
                                       proposal->content[proposal->size] != 0)
                                    ++proposal->size;
                                if (!agent_workspace_path_valid(proposal->path) ||
                                    proposal->size > AGENT_WORKSPACE_MAX_FILE_SIZE) {
                                    valid = 0; break;
                                }
                                uint8_t found = 0;
                                for (uint32_t wi = 0; wi < agent_workspace_count(); ++wi) {
                                    const struct agent_workspace_file *current =
                                        agent_workspace_get(wi);
                                    if (current != 0 &&
                                        network_text_equal(current->path, proposal->path)) {
                                        proposed_total -= current->size;
                                        proposed_total += proposal->size;
                                        found = 1;
                                        break;
                                    }
                                }
                                if (!found) {
                                    ++proposed_new_files;
                                    proposed_total += proposal->size;
                                }
                                if (proposed_total > AGENT_WORKSPACE_MAX_TOTAL_SIZE ||
                                    agent_workspace_count() + proposed_new_files >
                                        AGENT_WORKSPACE_MAX_FILES) {
                                    valid = 0; break;
                                }
                                for (uint32_t prior = 0; prior < ai_iteration_file_count; ++prior)
                                    if (network_text_equal(ai_iteration_files[prior].path,
                                                           proposal->path))
                                        valid = 0;
                                if (!valid) break;
                                ++ai_iteration_file_count;
                                p = object_end;
                            }
                            if (valid && ai_iteration_file_count <= 5u) {
                                for (uint32_t pi = 0; pi < ai_iteration_file_count; ++pi) {
                                    if (!agent_workspace_put(
                                            ai_iteration_files[pi].path,
                                            ai_iteration_files[pi].content,
                                            ai_iteration_files[pi].size)) {
                                        valid = 0;
                                        break;
                                    }
                                }
                            }
                            if (valid) {
                                ai_iteration_received = 1;
                                serial_write("AI_GATEWAY_ITERATION_RECEIVED files=");
                                serial_hex(ai_iteration_file_count);
                                serial_write("\nAI_ITERATION_SUMMARY ");
                                serial_write(ai_iteration_summary);
                                if (ai_task_kind[0] == 'i' &&
                                    ai_task_kind[1] == 'n' &&
                                    ai_task_kind[2] == 's' &&
                                    ai_task_kind[3] == 'p' &&
                                    ai_task_kind[4] == 'e' &&
                                    ai_task_kind[5] == 'c' &&
                                    ai_task_kind[6] == 't' &&
                                    ai_task_kind[7] == 0) {
                                    uint32_t findings =
                                        audit_record_source_excerpts(ai_iteration_summary,
                                                                     ai_task_id);
                                    if (findings != 0u) {
                                        serial_write("\\nAI_AUDIT_SOURCE_FINDINGS_RECORDED=");
                                        serial_hex(findings);
                                        serial_write("\n");
                                    }
                                }
                                if (ai_iteration_file_count != 0) {
                                    uint32_t audit_summary_length = 0u;
                                    while (audit_summary_length < AUDIT_CONTENT_CAPACITY &&
                                           ai_iteration_summary[audit_summary_length] != 0)
                                        ++audit_summary_length;
                                    if (audit_append(0u, AUDIT_EVENT_RAM_PROPOSAL_ACCEPTED,
                                            ai_task_id, ai_task_kind, AUDIT_STATUS_SUCCESS,
                                            0, (const uint8_t *)ai_iteration_summary,
                                            audit_summary_length) != AUDIT_OK) {
                                        serial_write("AI_AUDIT_PROPOSAL_RECORD_FAILED\n");
                                    } else {
                                        serial_write("AI_AUDIT_PROPOSAL_RECORDED sequence=");
                                        serial_hex(audit_count());
                                        serial_write("\n");
                                    }
                                    serial_write("\nAI_ITERATION_APPLIED_TO_RAM_ONLY\n");
                                    serial_write("AI_WORKSPACE_FILES=");
                                    serial_hex(agent_workspace_count());
                                    serial_write(" bytes=");
                                    serial_hex(agent_workspace_total_size());
                                    serial_write("\n");
                                    fb_progress(23, "AI ITERATION: CHANGES IN RAM ONLY",
                                                rgb(95, 210, 160));
                                } else {
                                    serial_write("\nAI_ITERATION_NO_SOURCE_CHANGES\n");
                                    fb_progress(23, "AI ITERATION: NO SOURCE CHANGES",
                                                rgb(95, 210, 160));
                                }
                                fb_progress(24, ai_iteration_summary,
                                            rgb(95, 210, 160));
                            } else {
                                serial_write("AI_ITERATION_REJECTED INVALID_OR_UNSAFE_CHANGE\n");
                            }
                        }
                    }
                    if (tcp_payload_length != 0 ||
                        (flags & NETWORK_TCP_FIN) != 0) {
                        (void)network_tcp_send(
                            router_mac, network_config.address,
                            ollama_server_ip, ai_tcp_local_port, ollama_server_port,
                            ai_tcp_local_sequence, ai_tcp_remote_sequence,
                            NETWORK_TCP_ACK, 32768, 0, 0, 0x0146);
                    }
                    if ((flags & NETWORK_TCP_FIN) != 0 && ai_tcp_stage == 0 &&
                        ai_http_health_reported && !ai_session_request_started) {
                        ai_session_request_started = 1;
                        ai_tcp_stage = 1;
                        ai_tcp_connected = 0;
                        ai_tcp_syn_sent = 0;
                        ai_tcp_local_port = 49153;
                        ai_tcp_remote_sequence = 0;
                        ai_http_response_length = 0;
                        for (uint32_t i = 0; i < sizeof(ai_http_response); ++i)
                            ai_http_response[i] = 0;
                        network_ai_tcp_connect();
                    } else if ((flags & NETWORK_TCP_FIN) != 0 &&
                               ai_tcp_stage == 1 && ai_session_created &&
                               !ai_plan_requested) {
                        ai_tcp_stage = 2;
                        ai_tcp_connected = 0;
                        ai_tcp_syn_sent = 0;
                        ai_tcp_local_port = 49154;
                        ai_tcp_remote_sequence = 0;
                        ai_http_response_length = 0;
                        for (uint32_t i = 0; i < sizeof(ai_http_response); ++i)
                            ai_http_response[i] = 0;
                        network_ai_tcp_connect();
                    } else if ((flags & NETWORK_TCP_FIN) != 0 &&
                               ai_tcp_stage == 2 && ai_plan_received &&
                               !ai_task_requested) {
                        ai_tcp_stage = 3;
                        ai_tcp_connected = 0;
                        ai_tcp_syn_sent = 0;
                        ai_tcp_local_port = 49155;
                        ai_tcp_remote_sequence = 0;
                        ai_http_response_length = 0;
                        for (uint32_t i = 0; i < sizeof(ai_http_response); ++i)
                            ai_http_response[i] = 0;
                        network_ai_tcp_connect();
                    } else if ((flags & NETWORK_TCP_FIN) != 0 &&
                               ai_tcp_stage == 3 && ai_task_received &&
                               !ai_iteration_requested) {
                        ai_tcp_stage = 4;
                        ai_tcp_connected = 0;
                        ai_tcp_syn_sent = 0;
                        /* Give every plan step a fresh TCP 4-tuple and ISN.
                         * The minimal stack does not implement TIME_WAIT, so
                         * reusing the iteration port can collide with the
                         * previous connection at the gateway/NAT. */
                        ai_tcp_local_port = (uint16_t)(49200u +
                            ai_selected_step_index);
                        ai_tcp_remote_sequence = 0;
                        ai_tcp_local_sequence = 0x14110010u +
                            (ai_selected_step_index * 0x100u);
                        ai_http_response_length = 0;
                        for (uint32_t i = 0; i < sizeof(ai_http_response); ++i)
                            ai_http_response[i] = 0;
                        network_ai_tcp_connect();
                    } else if ((flags & NETWORK_TCP_FIN) != 0 &&
                               ai_tcp_stage == 4 && ai_iteration_received) {
                        network_ai_advance_plan();
                    } else if ((flags & NETWORK_TCP_FIN) != 0 &&
                               ai_tcp_stage == 3 && !ai_task_received) {
                        int response_complete = network_http_response_complete(
                            ai_http_response, ai_http_response_length);
                        serial_write("AI_GATEWAY_TASK_RESPONSE_FIN bytes=");
                        serial_hex(ai_http_response_length);
                        serial_write(" complete=");
                        serial_hex((uint64_t)(uint32_t)response_complete);
                        serial_write("\nAI_GATEWAY_TASK_HTTP_RESPONSE_BEGIN\n");
                        for (uint32_t dump_i = 0;
                             dump_i < ai_http_response_length; ++dump_i) {
                            uint8_t ch = (uint8_t)ai_http_response[dump_i];
                            serial_putc((ch >= 32u && ch <= 126u) ?
                                        (char)ch : '.');
                        }
                        serial_write("\nAI_GATEWAY_TASK_HTTP_RESPONSE_END\n");
                        fb_progress(20, "AI TASK: RESPONSE NOT ACCEPTED", rgb(235, 110, 100));
                    }
                    }
                }
                }
            }
        }
    }
    if (network_rx_packets <= 16) {
        uint16_t ether_type = 0;
        if (length >= 14) {
            ether_type = (uint16_t)(((uint16_t)network_rx_buffer[12] << 8) |
                                    network_rx_buffer[13]);
        }
        serial_write("VIRTIO_NET_RX_FRAME count=");
        serial_hex(network_rx_packets);
        serial_write(" length=");
        serial_hex((uint64_t)length);
        serial_write(" ethertype=");
        serial_hex(ether_type);
        serial_write("\n");
    }
}

static uint8_t keyboard_irq_reported;

static void keyboard_poll(void) {
    if (!framebuffer_active) return;
    while (keyboard_tail != keyboard_head) {
        uint8_t scan = keyboard_queue[keyboard_tail];
        keyboard_tail = (uint8_t)((keyboard_tail + 1u) & 127u);
        if (!keyboard_irq_reported) {
            keyboard_irq_reported = 1;
            serial_write("PS2_IRQ1_DELIVERED\n");
        }
        keyboard_process_scancode(scan);
    }
}

static uint32_t rgb(uint8_t red, uint8_t green, uint8_t blue) {
    const struct limine_framebuffer *mode =
        framebuffer_request.response->framebuffers[0];
    uint32_t value = 0;
    if (mode->red_mask_size != 0)
        value |= ((uint32_t)(red >> (8 - mode->red_mask_size))) << mode->red_mask_shift;
    if (mode->green_mask_size != 0)
        value |= ((uint32_t)(green >> (8 - mode->green_mask_size))) << mode->green_mask_shift;
    if (mode->blue_mask_size != 0)
        value |= ((uint32_t)(blue >> (8 - mode->blue_mask_size))) << mode->blue_mask_shift;
    return value;
}

static void fb_fill(uint64_t x, uint64_t y, uint64_t width,
                    uint64_t height, uint32_t color) {
    if (x >= fb.width || y >= fb.height) return;
    if (width > fb.width - x) width = fb.width - x;
    if (height > fb.height - y) height = fb.height - y;
    for (uint64_t row = 0; row < height; ++row) {
        volatile uint32_t *dst = fb.pixels + (y + row) * fb.pitch_pixels + x;
        for (uint64_t col = 0; col < width; ++col) dst[col] = color;
    }
}

static void fb_char(uint64_t x, uint64_t y, char ch, uint32_t color) {
    if (ch >= 'a' && ch <= 'z') ch = (char)(ch - 'a' + 'A');
    if (ch == ' ') return;
    uint32_t index = 0;
    while (font_chars[index] != '\0' && font_chars[index] != ch) ++index;
    if (font_chars[index] == '\0') index = (uint32_t)(sizeof(font_columns) / sizeof(font_columns[0])) - 1;
    for (uint32_t col = 0; col < 5; ++col) {
        for (uint32_t row = 0; row < 7; ++row) {
            if ((font_columns[index][col] & (1u << row)) != 0)
                fb_fill(x + col * fb.scale, y + row * fb.scale,
                        fb.scale, fb.scale, color);
        }
    }
}

static void fb_text(uint64_t x, uint64_t y, const char *text, uint32_t color) {
    while (*text != '\0') {
        fb_char(x, y, *text++, color);
        x += 6 * fb.scale;
    }
}

static int fb_console_init(void) {
    if (framebuffer_request.response == 0 ||
        framebuffer_request.response->framebuffer_count == 0 ||
        framebuffer_request.response->framebuffers == 0) return 0;

    const struct limine_framebuffer *mode =
        framebuffer_request.response->framebuffers[0];
    if (mode == 0 || mode->address == 0 || mode->bpp != 32 ||
        mode->memory_model != LIMINE_FRAMEBUFFER_RGB ||
        mode->width < 320 || mode->height < 200 ||
        mode->pitch < mode->width * sizeof(uint32_t) ||
        (mode->pitch % sizeof(uint32_t)) != 0) return 0;

    fb.pixels = (volatile uint32_t *)mode->address;
    fb.width = mode->width;
    fb.height = mode->height;
    fb.pitch_pixels = mode->pitch / sizeof(uint32_t);
    fb.scale = (mode->width >= 2560 && mode->height >= 1440) ? 2 : 1;
    fb.background = rgb(10, 17, 30);
    fb.foreground = rgb(220, 230, 242);

    fb_fill(0, 0, fb.width, fb.height, fb.background);
    fb_fill(0, 0, fb.width, 92 * fb.scale, rgb(20, 48, 82));
    fb_fill(24 * fb.scale, 82 * fb.scale,
            fb.width - 48 * fb.scale, 2 * fb.scale, rgb(49, 130, 206));

    fb_text(24 * fb.scale, 20 * fb.scale, "PROJECT141", rgb(255, 255, 255));
    fb_text(24 * fb.scale, 48 * fb.scale, "X86-64 BOOT ENVIRONMENT", rgb(170, 205, 238));
    fb_text(24 * fb.scale, 116 * fb.scale, "KERNEL STARTED", rgb(95, 210, 160));
    return 1;
}

static void fb_u64(uint64_t x, uint64_t y, uint64_t value, uint32_t color) {
    char digits[21];
    uint32_t count = 0;
    do {
        digits[count++] = (char)('0' + (value % 10));
        value /= 10;
    } while (value != 0 && count < sizeof(digits));
    for (uint32_t i = 0; i < count; ++i)
        fb_char(x + i * 6 * fb.scale, y, digits[count - i - 1], color);
}

static void fb_show_boot_info(void) {
    if (fb.pixels == 0) return;
    const uint32_t label = rgb(135, 165, 198);
    const uint32_t value = fb.foreground;
    const uint32_t accent = rgb(95, 210, 160);
    uint64_t x = 24 * fb.scale;
    uint64_t y = 132 * fb.scale;
    uint64_t line = 24 * fb.scale;

    fb_text(x, y, "BOOTLOADER", label);
    if (bootloader_request.response != 0) {
        fb_text(x + 150 * fb.scale, y, bootloader_request.response->name, value);
        fb_text(x + 150 * fb.scale + 90 * fb.scale, y,
                bootloader_request.response->version, value);
    } else {
        fb_text(x + 150 * fb.scale, y, "UNAVAILABLE", value);
    }

    y += line;
    fb_text(x, y, "FIRMWARE", label);
    if (firmware_request.response != 0 &&
        firmware_request.response->firmware_type == LIMINE_FIRMWARE_TYPE_X86BIOS) {
        fb_text(x + 150 * fb.scale, y, "LEGACY BIOS", value);
    } else if (firmware_request.response != 0 &&
               firmware_request.response->firmware_type == LIMINE_FIRMWARE_TYPE_EFI64) {
        fb_text(x + 150 * fb.scale, y, "UEFI X64", value);
    } else {
        fb_text(x + 150 * fb.scale, y, "OTHER OR UNKNOWN", value);
    }

    y += line;
    fb_text(x, y, "MEMORY MAP ENTRIES", label);
    if (memmap_request.response != 0)
        fb_u64(x + 150 * fb.scale, y,
               memmap_request.response->entry_count, value);
    else
        fb_text(x + 150 * fb.scale, y, "UNAVAILABLE", value);

    y += line;
    fb_text(x, y, "SERIAL CONSOLE", label);
    fb_text(x + 150 * fb.scale, y, "COM1 115200 8N1", value);

    y += 28 * fb.scale;
    fb_fill(x, y, fb.width - 48 * fb.scale, 1 * fb.scale,
            rgb(49, 72, 99));
    y += 14 * fb.scale;
    fb_text(x, y, "BOOT ENVIRONMENT READY - LIVE STATUS BELOW", accent);

    fb_text(x, fb.height - 28 * fb.scale,
            "FRAMEBUFFER ACTIVE - SERIAL COM1 ACTIVE", label);
}

__attribute__((noreturn))
void _start(void) {
    __asm__ volatile ("cli");
    serial_init();
    serial_write("\nProject141 x86-64 kernel\n");
    idt_init();
    serial_write("IDT_EXCEPTIONS_READY (vectors 0-31)\n");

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

    if (workspace_module_request.response == 0 ||
        workspace_module_request.response->module_count == 0 ||
        workspace_module_request.response->modules == 0 ||
        workspace_module_request.response->modules[0] == 0 ||
        workspace_module_request.response->modules[0]->address == 0 ||
        workspace_module_request.response->modules[0]->size >
            AGENT_WORKSPACE_MAX_TOTAL_SIZE + 4096u ||
        !agent_workspace_load(
            (const uint8_t *)workspace_module_request.response->modules[0]->address,
            (uint32_t)workspace_module_request.response->modules[0]->size)) {
        serial_write("AI_WORKSPACE_MODULE_INVALID_OR_MISSING\n");
    } else {
        serial_write("AI_WORKSPACE_MODULE_LOADED files=");
        serial_hex(agent_workspace_count());
        serial_write(" source_bytes=");
        serial_hex(agent_workspace_total_size());
        serial_write(" module_bytes=");
        serial_hex(workspace_module_request.response->modules[0]->size);
        serial_write("\n");
        for (uint32_t workspace_i = 0;
             workspace_i < agent_workspace_count(); ++workspace_i) {
            const struct agent_workspace_file *workspace_file =
                agent_workspace_get(workspace_i);
            serial_write("AI_WORKSPACE_FILE path=");
            serial_write(workspace_file->path);
            serial_write(" bytes=");
            serial_hex(workspace_file->size);
            serial_write("\n");
        }
    }

    audit_reset();
    struct audit_record audit_boot_record;
    if (audit_append(0u, AUDIT_EVENT_TASK_IDENTITY, "boot", "kernel-start",
                     AUDIT_STATUS_SUCCESS, 0, 0, 0u) != AUDIT_OK ||
        audit_count() != 1u ||
        audit_read(0u, &audit_boot_record) != AUDIT_OK ||
        audit_boot_record.sequence != 1u) {
        serial_write("AI_AUDIT_SELFTEST_FAILED\n");
        for (;;) __asm__ volatile ("cli; hlt");
    }
    serial_write("AI_AUDIT_READY records=");
    serial_hex(audit_count());
    serial_write(" capacity=");
    serial_hex(AUDIT_MAX_RECORDS);
    serial_write(" record_bytes=");
    serial_hex(sizeof(struct audit_record));
    serial_write("\n");

    serial_write("\n[BOOT] PHASE 1/5 START: PHYSICAL AND VIRTUAL MEMORY\n");
    if (pmm_init(memmap_request.response) != 0) {
        serial_write("PMM_INIT_FAILED\n");
        for (;;) __asm__ volatile ("cli; hlt");
    }
    serial_write("PMM_READY managed_pages=");
    serial_hex(pmm_managed_pages());
    serial_write(" free_pages=");
    serial_hex(pmm_free_pages());
    serial_write(" max_phys=");
    serial_hex(PMM_MAX_PHYS);
    serial_write("\n");

    uint64_t pmm_free_before = pmm_free_pages();
    uint64_t pmm_page_a = pmm_alloc_page();
    uint64_t pmm_page_b = pmm_alloc_page();
    if (pmm_page_a == 0 || pmm_page_b == 0 ||
        pmm_page_a == pmm_page_b ||
        (pmm_page_a & (PMM_PAGE_SIZE - 1)) != 0 ||
        (pmm_page_b & (PMM_PAGE_SIZE - 1)) != 0 ||
        !pmm_free_page(pmm_page_a) ||
        !pmm_free_page(pmm_page_b) ||
        pmm_free_pages() != pmm_free_before) {
        serial_write("PMM_SELFTEST_FAILED\n");
        for (;;) __asm__ volatile ("cli; hlt");
    }
    serial_write("PMM_SELFTEST_OK\n");

    if (hhdm_request.response == 0 ||
        vmm_init(hhdm_request.response->offset) != 0) {
        serial_write("VMM_INIT_FAILED\n");
        for (;;) __asm__ volatile ("cli; hlt");
    }
    serial_write("VMM_READY virtual_base=");
    serial_hex(vmm_virtual_base());
    serial_write(" hhdm_offset=");
    serial_hex(hhdm_request.response->offset);
    serial_write("\n");

    uint64_t vmm_test_page = pmm_alloc_page();
    uint64_t vmm_test_virtual = vmm_virtual_base();
    if (vmm_test_page == 0 ||
        !vmm_map_page(vmm_test_virtual, vmm_test_page, VMM_PAGE_WRITABLE)) {
        serial_write("VMM_SELFTEST_FAILED\n");
        for (;;) __asm__ volatile ("cli; hlt");
    }
    volatile uint64_t *vmm_test_pointer =
        (volatile uint64_t *)(uintptr_t)vmm_test_virtual;
    const uint64_t vmm_test_pattern = 0x504A313431564D4DULL;
    vmm_test_pointer[0] = vmm_test_pattern;
    uint64_t vmm_translated = 0;
    if (vmm_test_pointer[0] != vmm_test_pattern ||
        !vmm_translate(vmm_test_virtual, &vmm_translated) ||
        vmm_translated != vmm_test_page ||
        !vmm_unmap_page(vmm_test_virtual, 0) ||
        !pmm_free_page(vmm_test_page)) {
        serial_write("VMM_SELFTEST_FAILED\n");
        for (;;) __asm__ volatile ("cli; hlt");
    }
    serial_write("VMM_SELFTEST_OK\n");
    serial_write("[BOOT] PHASE 1/5 DONE: MEMORY, PAGING AND HEAP\n");

    if (hhdm_request.response == 0 || rsdp_request.response == 0) {
        serial_write("ACPI_REQUEST_MISSING\n");
        for (;;) __asm__ volatile ("cli; hlt");
    }
    serial_write("\n[BOOT] PHASE 2/5 START: ACPI AND INTERRUPT TOPOLOGY\n");
    serial_write("ACPI_INIT_START RSDP_PHYS=");
    serial_hex((uint64_t)(uintptr_t)rsdp_request.response->address);
    serial_write(" HHDM=");
    serial_hex(hhdm_request.response->offset);
    serial_write("\n");
    if (acpi_init((uint64_t)(uintptr_t)rsdp_request.response->address,
                  hhdm_request.response->offset) != 0 ||
        !acpi_get_platform_info()->has_madt) {
        serial_write("ACPI_INIT_FAILED\n");
        for (;;) __asm__ volatile ("cli; hlt");
    }
    const struct acpi_platform_info *acpi_info = acpi_get_platform_info();
    serial_write("ACPI_READY MADT=1 LAPIC=");
    serial_hex(acpi_info->local_apic_address);
    serial_write(" CPUS=");
    serial_hex(acpi_info->processor_count);
    serial_write(" IOAPICS=");
    serial_hex(acpi_info->io_apic_count);
    serial_write(" ISOS=");
    serial_hex(acpi_info->interrupt_override_count);
    serial_write(" PIC_COMPAT=");
    serial_hex(acpi_info->has_legacy_pic);
    serial_write("\n");
    serial_write("ACPI_MADT_READY\n");
    serial_write("[BOOT] PHASE 2/5 DONE: ACPI AND INTERRUPT TOPOLOGY\n");

    serial_write("\n[BOOT] PHASE 3/5 START: PCI DEVICE DISCOVERY\n");
    if (pci_init() != 0) {
        serial_write("PCI_INIT_FAILED\n");
        for (;;) __asm__ volatile ("cli; hlt");
    }
    const struct pci_scan_info *pci_info = pci_get_scan_info();
    serial_write("PCI_SCAN_READY devices=");
    serial_hex(pci_info->device_count);
    serial_write(" network_controllers=");
    serial_hex(pci_info->network_controller_count);
    serial_write(" virtio_net=");
    serial_hex(pci_info->virtio_network_count);
    serial_write(" storage_controllers=");
    serial_hex(pci_info->storage_controller_count);
    serial_write(" virtio_block=");
    serial_hex(pci_info->virtio_block_count);
    serial_write(" ahci=");
    serial_hex(pci_info->ahci_controller_count);
    serial_write("\n");
    serial_write("[BOOT] PHASE 3/5 DONE: PCI DEVICE DISCOVERY\n");
    serial_write("[BOOT] PHASE 4/5 START: STORAGE DEVICE DISCOVERY\n");
    if (pci_info->has_virtio_block) {
        const struct pci_device_info *block = &pci_info->first_virtio_block;
        serial_write("VIRTIO_BLOCK_FOUND BDF=");
        serial_hex(((uint64_t)block->bus << 8) |
                   ((uint64_t)block->device << 3) | block->function);
        serial_write(" vendor=");
        serial_hex(block->vendor_id);
        serial_write(" device=");
        serial_hex(block->device_id);
        serial_write(" class=");
        serial_hex(((uint64_t)block->class_code << 16) |
                   ((uint64_t)block->subclass << 8) |
                   block->programming_interface);
        serial_write("\n");
    } else {
        serial_write("VIRTIO_BLOCK_NOT_FOUND\n");
    }
    if (pci_info->has_ahci_controller) {
        const struct pci_device_info *ahci = &pci_info->first_ahci_controller;
        serial_write("AHCI_CONTROLLER_FOUND BDF=");
        serial_hex(((uint64_t)ahci->bus << 8) |
                   ((uint64_t)ahci->device << 3) | ahci->function);
        serial_write(" vendor=");
        serial_hex(ahci->vendor_id);
        serial_write(" device=");
        serial_hex(ahci->device_id);
        serial_write("\n");
    } else {
        serial_write("AHCI_CONTROLLER_NOT_FOUND\n");
    }
    if (pci_info->has_virtio_network) {
        const struct pci_device_info *net = &pci_info->first_virtio_network;
        serial_write("VIRTIO_NET_FOUND BDF=");
        serial_hex(((uint64_t)net->bus << 8) |
                   ((uint64_t)net->device << 3) | net->function);
        serial_write(" vendor=");
        serial_hex(net->vendor_id);
        serial_write(" device=");
        serial_hex(net->device_id);
        serial_write(" class=");
        serial_hex(((uint64_t)net->class_code << 16) |
                   ((uint64_t)net->subclass << 8) |
                   net->programming_interface);
        serial_write("\n");
    } else {
        serial_write("VIRTIO_NET_NOT_FOUND\n");
    }

    if (pci_info->has_virtio_block) {
        int block_result = virtio_blk_init(&pci_info->first_virtio_block,
                                           hhdm_request.response->offset);
        if (block_result == 0) {
            const struct virtio_blk_info *block = virtio_blk_get_info();
            serial_write("VIRTIO_BLOCK_READY IO_BASE=");
            serial_hex(block->io_base);
            serial_write(" QUEUE=");
            serial_hex(block->queue_size);
            serial_write(" CAPACITY_SECTORS=");
            serial_hex(block->capacity_sectors);
            serial_write("\n");
            static uint8_t storage_probe[512];
            static uint8_t storage_probe_lba1[512];
            int read_result = virtio_blk_read_sector(0, storage_probe);
            int read_lba1_result = virtio_blk_read_sector(1, storage_probe_lba1);
            if (read_result == 0) {
                uint32_t nonzero = 0;
                for (uint32_t i = 0; i < sizeof(storage_probe); ++i)
                    if (storage_probe[i] != 0) ++nonzero;
                serial_write("VIRTIO_BLOCK_LBA0_READ_OK bytes=0x200 nonzero=");
                serial_hex(nonzero);
                serial_write("\n");
                if (read_lba1_result == 0) {
                    struct disk_inventory inventory;
                    if (disk_inventory_analyze(storage_probe, storage_probe_lba1,
                                               block->capacity_sectors,
                                               &inventory) == 0) {
                        serial_disk_inventory("virtio-blk", 0u, &inventory);
                    }
                } else {
                    serial_write("VIRTIO_BLOCK_LBA1_READ_FAILED code=");
                    serial_hex((uint64_t)(uint32_t)(-read_lba1_result));
                    serial_write("\n");
                }
            } else {
                serial_write("VIRTIO_BLOCK_LBA0_READ_FAILED code=");
                serial_hex((uint64_t)(uint32_t)(-read_result));
                serial_write("\n");
            }
        } else {
            serial_write("VIRTIO_BLOCK_INIT_FAILED code=");
            serial_hex((uint64_t)(uint32_t)(-block_result));
            serial_write("\n");
        }
    }

    if (pci_info->has_ahci_controller) {
        int ahci_result = ahci_init(&pci_info->first_ahci_controller,
                                    hhdm_request.response->offset);
        if (ahci_result == 0) {
            const struct ahci_controller_info *ahci = ahci_get_info();
            serial_write("AHCI_READY version=");
            serial_hex(ahci->version);
            serial_write(" implemented_ports=");
            serial_hex(ahci->implemented_ports);
            serial_write(" detected_sata=");
            serial_hex(ahci->detected_ports);
            serial_write(" identified=");
            serial_hex(ahci->identified_ports);
            serial_write("\n");
            static uint8_t ahci_inventory_lba0[512];
            static uint8_t ahci_inventory_lba1[512];
            for (uint32_t i = 0; i < AHCI_MAX_PORTS; ++i) {
                const struct ahci_port_info *port = &ahci->ports[i];
                if (!port->present) continue;
                serial_write("AHCI_PORT port=");
                serial_hex(port->port_number);
                serial_write(" identified=");
                serial_hex(port->identified);
                serial_write(" sectors=");
                serial_hex(port->capacity_sectors);
                serial_write(" model=");
                serial_write(port->model);
                serial_write(" serial=");
                serial_write(port->serial);
                serial_write("\n");

                /*
                 * Inventory every identified AHCI disk, not just port 0.
                 * This is strictly read-only: only LBA 0 and LBA 1 are read.
                 * An unpartitioned result is not evidence that any other
                 * sector is unused or safe for a journal.
                 */
                if (port->identified && port->capacity_sectors > 1u) {
                    int lba0_result = ahci_read_sector(
                        port->port_number, 0u, ahci_inventory_lba0);
                    int lba1_result = ahci_read_sector(
                        port->port_number, 1u, ahci_inventory_lba1);
                    if (lba0_result == 0 && lba1_result == 0) {
                        struct disk_inventory inventory;
                        if (disk_inventory_analyze(
                                ahci_inventory_lba0, ahci_inventory_lba1,
                                port->capacity_sectors, &inventory) == 0) {
                            serial_disk_inventory("ahci", port->port_number,
                                                  &inventory);
                        }
                    } else {
                        serial_write("AHCI_DISK_INVENTORY_READ_FAILED port=");
                        serial_hex(port->port_number);
                        serial_write(" lba0=");
                        serial_hex((uint64_t)(uint32_t)(-lba0_result));
                        serial_write(" lba1=");
                        serial_hex((uint64_t)(uint32_t)(-lba1_result));
                        serial_write("\n");
                    }
                }
            }
            static uint8_t ahci_probe[512];
            static uint8_t ahci_lba0[512];
            static uint8_t ahci_lba1[512];
            int ahci_lba0_result = ahci_read_sector(0u, 0u, ahci_lba0);
            int ahci_lba1_result = ahci_read_sector(0u, 1u, ahci_lba1);
            if (ahci_lba0_result == 0 && ahci_lba1_result == 0) {
                struct disk_inventory inventory;
                if (disk_inventory_analyze(ahci_lba0, ahci_lba1,
                                           ahci->ports[0].capacity_sectors,
                                           &inventory) == 0) {
                    serial_disk_inventory("ahci", 0u, &inventory);
                }
            } else {
                serial_write("AHCI_DISK_INVENTORY_READ_FAILED lba0=");
                serial_hex((uint64_t)(uint32_t)(-ahci_lba0_result));
                serial_write(" lba1=");
                serial_hex((uint64_t)(uint32_t)(-ahci_lba1_result));
                serial_write("\n");
            }
            int ahci_read_result = ahci_read_sector(0u, 7u, ahci_probe);
            static const char ahci_expected[] = "P141_AHCI_LBA7_READ_TEST";
#if defined(P141_ENABLE_AHCI_WRITE_TEST)
            static const char ahci_guard[] = "P141_AHCI_WRITE_TEST_GUARD";
#endif
            uint32_t ahci_marker_ok = (ahci_read_result == 0);
            for (uint32_t j = 0; ahci_marker_ok &&
                 j < sizeof(ahci_expected) - 1u; ++j) {
                if (ahci_probe[j] != (uint8_t)ahci_expected[j])
                    ahci_marker_ok = 0;
            }
            if (ahci_marker_ok) {
                serial_write("AHCI_LBA7_READ_OK bytes=0x200 marker=1\\n");
            } else {
                serial_write("AHCI_LBA7_READ_UNMARKED read_code=");
                serial_hex((uint64_t)(uint32_t)(-ahci_read_result));
                serial_write(" marker=0 write_test=skipped\\n");
            }
#if defined(P141_ENABLE_AHCI_WRITE_TEST)
            /*
             * This code exists only in an explicitly requested test build.
             * The disposable QEMU fixture must carry both signatures before
             * the known test sector LBA 8 can be overwritten.
             */
            uint32_t ahci_guard_ok = ahci_marker_ok;
            for (uint32_t j = 0; ahci_guard_ok &&
                 j < sizeof(ahci_guard) - 1u; ++j) {
                if (ahci_probe[128u + j] != (uint8_t)ahci_guard[j])
                    ahci_guard_ok = 0;
            }
            if (ahci_guard_ok) {
#if defined(P141_ENABLE_STORAGE_JOURNAL_TEST)
                run_storage_journal_test(0u);
#endif
                static uint8_t write_pattern[512];
                for (uint32_t j = 0; j < sizeof(write_pattern); ++j)
                    write_pattern[j] = (uint8_t)(0xa5u ^ (uint8_t)j);
                int write_result = ahci_write_sector(0u, 8u, write_pattern);
                int verify_result = (write_result == 0)
                    ? ahci_read_sector(0u, 8u, ahci_probe) : -99;
                uint32_t matches = (verify_result == 0);
                for (uint32_t j = 0; matches && j < sizeof(write_pattern); ++j) {
                    if (ahci_probe[j] != write_pattern[j]) matches = 0;
                }
                if (matches) {
                    serial_write("AHCI_LBA8_WRITE_READ_OK bytes=0x200\n");
                } else {
                    serial_write("AHCI_LBA8_WRITE_READ_FAILED write_code=");
                    serial_hex((uint64_t)(uint32_t)(-write_result));
                    serial_write(" verify_code=");
                    serial_hex((uint64_t)(uint32_t)(-verify_result));
                    serial_write("\n");
                }
            } else {
                serial_write("AHCI_WRITE_TEST_SKIPPED reason=no-disposable-image-guard\n");
            }
#else
            serial_write("AHCI_WRITE_TEST_SKIPPED reason=build-disabled\n");
#endif
        } else {
            serial_write("AHCI_INIT_FAILED code=");
            serial_hex((uint64_t)(uint32_t)(-ahci_result));
            serial_write("\n");
        }
    } else {
        serial_write("AHCI_NOT_FOUND\n");
    }

    serial_write("[BOOT] PHASE 4/5 DONE: STORAGE DEVICE DISCOVERY\n");
    serial_write("[BOOT] PHASE 5/5 START: NETWORK, OLLAMA AND AGENT\n");
    if (pci_info->has_virtio_network) {
        int net_result = virtio_net_init(&pci_info->first_virtio_network,
                                        hhdm_request.response->offset);
        if (net_result == 0) {
            const struct virtio_net_info *net = virtio_net_get_info();
            serial_write("VIRTIO_NET_TRANSPORT_READY IO_BASE=");
            serial_hex(net->io_base);
            serial_write(" MAC=");
            for (uint32_t i = 0; i < 6; ++i) {
                if (i != 0) serial_write(":");
                serial_hex(net->mac[i]);
            }
            serial_write(" HOST_FEATURES=");
            serial_hex(net->host_features);
            serial_write("\n");
            serial_write("VIRTIO_NET_QUEUES_READY RX=");
            serial_hex(net->rx_queue_size);
            serial_write(" TX=");
            serial_hex(net->tx_queue_size);
            serial_write("\n");
            network_dhcp_start();
        } else {
            serial_write("VIRTIO_NET_INIT_FAILED code=");
            serial_hex((uint64_t)(uint32_t)(-net_result));
            serial_write("\n");
        }
    }

    if (heap_init() != 0) {
        serial_write("HEAP_INIT_FAILED\n");
        for (;;) __asm__ volatile ("cli; hlt");
    }
    serial_write("HEAP_READY total_bytes=");
    serial_hex(heap_total_bytes());
    serial_write(" free_bytes=");
    serial_hex(heap_free_bytes());
    serial_write("\n");

    uint8_t *heap_a = (uint8_t *)kmalloc(127);
    uint8_t *heap_b = (uint8_t *)kmalloc(233);
    uint8_t *heap_c = (uint8_t *)kmalloc(63);
    if (heap_a == 0 || heap_b == 0 || heap_c == 0 ||
        ((uintptr_t)heap_a & 15U) != 0 ||
        ((uintptr_t)heap_b & 15U) != 0 ||
        ((uintptr_t)heap_c & 15U) != 0) {
        serial_write("HEAP_SELFTEST_FAILED\n");
        for (;;) __asm__ volatile ("cli; hlt");
    }
    heap_a[0] = 0x41; heap_a[126] = 0x4a;
    heap_b[0] = 0x42; heap_b[232] = 0x4b;
    heap_c[0] = 0x43; heap_c[62] = 0x4c;
    if (heap_a[0] != 0x41 || heap_a[126] != 0x4a ||
        heap_b[0] != 0x42 || heap_b[232] != 0x4b ||
        heap_c[0] != 0x43 || heap_c[62] != 0x4c ||
        !kfree(heap_b) || kfree(heap_b) ||
        !kfree(heap_a)) {
        serial_write("HEAP_SELFTEST_FAILED\n");
        for (;;) __asm__ volatile ("cli; hlt");
    }

    uint8_t *heap_d = (uint8_t *)kmalloc(300);
    uint8_t *heap_large = (uint8_t *)kmalloc(70000);
    if (heap_d == 0 || heap_large == 0 ||
        ((uintptr_t)heap_d & 15U) != 0 ||
        ((uintptr_t)heap_large & 15U) != 0) {
        serial_write("HEAP_SELFTEST_FAILED\n");
        for (;;) __asm__ volatile ("cli; hlt");
    }
    heap_d[0] = 0x5d; heap_d[299] = 0x5e;
    heap_large[0] = 0x6d; heap_large[69999] = 0x6e;
    if (heap_d[0] != 0x5d || heap_d[299] != 0x5e ||
        heap_large[0] != 0x6d || heap_large[69999] != 0x6e ||
        !kfree(heap_d) || !kfree(heap_large) || !kfree(heap_c) ||
        kfree(0) || kmalloc(0) != 0 ||
        kmalloc(HEAP_MAX_BYTES) != 0 ||
        heap_free_bytes() < 60000) {
        serial_write("HEAP_SELFTEST_FAILED\n");
        for (;;) __asm__ volatile ("cli; hlt");
    }
    serial_write("HEAP_SELFTEST_OK\n");


    if (fb_console_init()) {
        framebuffer_active = 1;
        fb_show_boot_info();
        fb_progress_init();
        console_message("SELECT AI PROVIDER - LOCAL OLLAMA IS NOT THE DEFAULT");
        console_draw_prompt();
        ai_provider_selection_active = 1;
        ai_provider_selected_index = 0;
        ai_provider_menu_redraw();
        serial_write("AI_PROVIDER_MENU_READY count=6 default=NONE\n");
        serial_write("FRAMEBUFFER_CONSOLE_OK\n");
    } else {
        serial_write("FRAMEBUFFER_UNAVAILABLE\n");
    }

    serial_write("============================================================\n");
    serial_write("PROJECT141 BOOT | kernel entered | architecture=x86_64\n");
    serial_write("============================================================\n");
    serial_write("[BOOT] Limine handoff: OK\n");
    serial_write("PROJECT141_BOOT_OK\n");
    pic_remap_and_unmask();
    pit_init_100hz();
    serial_write("PIC_IRQ0_IRQ1_READY; PIT=100Hz; PS2 keyboard IRQ enabled\n");
    serial_write("Kernel interactive console active; CPU exceptions and legacy IRQ0/IRQ1 installed.\n");

    __asm__ volatile ("sti");
    uint8_t pit_irq_reported = 0;
    for (;;) {
        if (!pit_irq_reported && timer_ticks != 0) {
            pit_irq_reported = 1;
            serial_write("PIT_IRQ0_DELIVERED\n");
        }
        keyboard_poll();
        network_poll();
        if (framebuffer_active) cursor_blink_poll();
        __asm__ volatile ("pause");
    }
}
