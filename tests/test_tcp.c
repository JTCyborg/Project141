#include "tcp.h"

#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

/* tcp.c also contains transmit helpers; this test exercises its parser only. */
int network_ipv4_send(const uint8_t destination_mac[6],
                      const uint8_t source_ip[4],
                      const uint8_t destination_ip[4],
                      uint8_t protocol, const uint8_t *payload,
                      uint16_t payload_length, uint16_t identification) {
    (void)destination_mac; (void)source_ip; (void)destination_ip;
    (void)protocol; (void)payload; (void)payload_length;
    (void)identification;
    return -1;
}

static void put16(uint8_t *p, uint16_t value) {
    p[0] = (uint8_t)(value >> 8);
    p[1] = (uint8_t)value;
}

static uint32_t sum_words(uint32_t sum, const uint8_t *p, uint16_t length) {
    for (uint32_t i = 0; i + 1u < length; i += 2u)
        sum += ((uint32_t)p[i] << 8) | p[i + 1u];
    if ((length & 1u) != 0u) sum += (uint32_t)p[length - 1u] << 8;
    return sum;
}

static uint16_t checksum(const uint8_t source[4], const uint8_t destination[4],
                         const uint8_t *segment, uint16_t length) {
    uint32_t sum = sum_words(0u, source, 4u);
    sum = sum_words(sum, destination, 4u);
    sum += 6u;
    sum += length;
    sum = sum_words(sum, segment, length);
    while ((sum >> 16) != 0u) sum = (sum & 0xffffu) + (sum >> 16);
    return (uint16_t)~sum;
}

static uint16_t make_segment(uint8_t *segment, uint8_t data_offset_words,
                             uint8_t reserved_bits, uint8_t ns_bit,
                             const uint8_t source[4],
                             const uint8_t destination[4]) {
    static const uint8_t payload[] = { 't', 'c', 'p', '-', 'o', 'k' };
    uint16_t header_length = (uint16_t)data_offset_words * 4u;
    uint16_t length = (uint16_t)(header_length + sizeof(payload));
    memset(segment, 0, 80u);
    put16(&segment[0], 49152u);
    put16(&segment[2], 443u);
    segment[4] = 0x12; segment[5] = 0x34;
    segment[6] = 0x56; segment[7] = 0x78;
    segment[8] = 0x9a; segment[9] = 0xbc;
    segment[10] = 0xde; segment[11] = 0xf0;
    segment[12] = (uint8_t)((data_offset_words << 4) |
                            (reserved_bits & 0x0eu) | (ns_bit & 1u));
    segment[13] = NETWORK_TCP_ACK | NETWORK_TCP_PSH;
    put16(&segment[14], 4096u);
    for (uint16_t i = 0; i < sizeof(payload); ++i)
        segment[header_length + i] = payload[i];
    put16(&segment[16], checksum(source, destination, segment, length));
    return length;
}

static int parse(const uint8_t source[4], const uint8_t destination[4],
                 const uint8_t *segment, uint16_t length,
                 uint16_t *source_port, uint16_t *destination_port,
                 uint32_t *sequence, uint32_t *acknowledgement,
                 uint8_t *flags, const uint8_t **payload,
                 uint16_t *payload_length) {
    return network_tcp_process(source, destination, segment, length,
        source_port, destination_port, sequence, acknowledgement,
        flags, payload, payload_length);
}

int main(void) {
    const uint8_t source[4] = {192, 0, 2, 10};
    const uint8_t destination[4] = {198, 51, 100, 20};
    uint8_t segment[80];
    uint16_t source_port, destination_port, payload_length;
    uint32_t sequence, acknowledgement;
    uint8_t flags;
    const uint8_t *payload;

    uint16_t length = make_segment(segment, 5u, 0u, 0u, source, destination);
    assert(parse(source, destination, segment, length, &source_port,
                 &destination_port, &sequence, &acknowledgement,
                 &flags, &payload, &payload_length) == 1);
    assert(source_port == 49152u && destination_port == 443u);
    assert(sequence == 0x12345678u && acknowledgement == 0x9abcdef0u);
    assert(flags == (NETWORK_TCP_ACK | NETWORK_TCP_PSH));
    assert(payload_length == 6u && memcmp(payload, "tcp-ok", 6u) == 0);

    /* A valid TCP options area is included in the declared header length. */
    length = make_segment(segment, 6u, 0u, 1u, source, destination);
    assert(parse(source, destination, segment, length, &source_port,
                 &destination_port, &sequence, &acknowledgement,
                 &flags, &payload, &payload_length) == 1);
    assert(payload_length == 6u && payload == segment + 24u);

    /* Reject reserved bits, an undersized header, and a header past the end. */
    length = make_segment(segment, 5u, 2u, 0u, source, destination);
    assert(parse(source, destination, segment, length, &source_port,
                 &destination_port, &sequence, &acknowledgement,
                 &flags, &payload, &payload_length) == 0);
    length = make_segment(segment, 4u, 0u, 0u, source, destination);
    assert(parse(source, destination, segment, length, &source_port,
                 &destination_port, &sequence, &acknowledgement,
                 &flags, &payload, &payload_length) == 0);
    length = make_segment(segment, 6u, 0u, 0u, source, destination);
    assert(parse(source, destination, segment, 25u, &source_port,
                 &destination_port, &sequence, &acknowledgement,
                 &flags, &payload, &payload_length) == 0);

    /* A changed payload without a matching checksum must be rejected. */
    length = make_segment(segment, 5u, 0u, 0u, source, destination);
    segment[length - 1u] ^= 0x01u;
    assert(parse(source, destination, segment, length, &source_port,
                 &destination_port, &sequence, &acknowledgement,
                 &flags, &payload, &payload_length) == 0);

    puts("TCP parser tests: PASS");
    return 0;
}
