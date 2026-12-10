#include "dns.h"

static uint16_t read_be16(const uint8_t *p) {
    return (uint16_t)(((uint16_t)p[0] << 8) | p[1]);
}

/* Skip a DNS name, including a compressed pointer. */
static int skip_name(const uint8_t *message, uint16_t length, uint16_t *offset) {
    uint16_t p = *offset;
    for (;;) {
        if (p >= length) return 0;
        uint8_t label = message[p++];
        if (label == 0) break;
        if ((label & 0xc0u) == 0xc0u) {
            if (p >= length) return 0;
            ++p;
            break;
        }
        if ((label & 0xc0u) != 0 || label > 63 ||
            (uint32_t)p + label > length) return 0;
        p = (uint16_t)(p + label);
    }
    *offset = p;
    return 1;
}

int network_dns_parse_a(const uint8_t *message, uint16_t length,
                        uint16_t expected_id, uint8_t address[4]) {
    if (message == 0 || address == 0 || length < 12 ||
        read_be16(&message[0]) != expected_id) return -1;
    uint16_t flags = read_be16(&message[2]);
    if ((flags & 0x8000u) == 0 || (flags & 0x7800u) != 0 ||
        (flags & 0x000fu) != 0) return -1;
    uint16_t questions = read_be16(&message[4]);
    uint16_t answers = read_be16(&message[6]);
    if (questions == 0) return -1;
    uint16_t offset = 12;
    for (uint16_t i = 0; i < questions; ++i) {
        if (!skip_name(message, length, &offset) ||
            (uint32_t)offset + 4u > length) return -1;
        offset = (uint16_t)(offset + 4u);
    }
    for (uint16_t i = 0; i < answers; ++i) {
        if (!skip_name(message, length, &offset) ||
            (uint32_t)offset + 10u > length) return -1;
        uint16_t type = read_be16(&message[offset]);
        uint16_t klass = read_be16(&message[offset + 2]);
        uint16_t data_length = read_be16(&message[offset + 8]);
        offset = (uint16_t)(offset + 10u);
        if ((uint32_t)offset + data_length > length) return -1;
        if (type == 1 && klass == 1 && data_length == 4) {
            for (uint32_t j = 0; j < 4; ++j) address[j] = message[offset + j];
            return 1;
        }
        offset = (uint16_t)(offset + data_length);
    }
    return 0;
}
