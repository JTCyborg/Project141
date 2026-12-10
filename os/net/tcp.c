#include "tcp.h"
#include "ipv4.h"

static uint16_t read_be16(const uint8_t *p) {
    return (uint16_t)(((uint16_t)p[0] << 8) | p[1]);
}
static uint32_t read_be32(const uint8_t *p) {
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
           ((uint32_t)p[2] << 8) | p[3];
}
static void write_be16(uint8_t *p, uint16_t v) {
    p[0] = (uint8_t)(v >> 8); p[1] = (uint8_t)v;
}
static void write_be32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)(v >> 24); p[1] = (uint8_t)(v >> 16);
    p[2] = (uint8_t)(v >> 8); p[3] = (uint8_t)v;
}
static uint32_t add_words(uint32_t sum, const uint8_t *p, uint16_t n) {
    for (uint32_t i = 0; i + 1 < n; i += 2)
        sum += ((uint32_t)p[i] << 8) | p[i + 1];
    if (n & 1u) sum += (uint32_t)p[n - 1] << 8;
    return sum;
}
static uint16_t tcp_checksum(const uint8_t src[4], const uint8_t dst[4],
                             const uint8_t *tcp, uint16_t length) {
    uint32_t sum = 0;
    sum = add_words(sum, src, 4);
    sum = add_words(sum, dst, 4);
    sum += 6u;
    sum += length;
    sum = add_words(sum, tcp, length);
    while (sum >> 16) sum = (sum & 0xffffu) + (sum >> 16);
    return (uint16_t)~sum;
}

int network_tcp_send(const uint8_t destination_mac[6],
                     const uint8_t source_ip[4],
                     const uint8_t destination_ip[4],
                     uint16_t source_port, uint16_t destination_port,
                     uint32_t sequence, uint32_t acknowledgement,
                     uint8_t flags, uint16_t window,
                     const uint8_t *payload, uint16_t payload_length,
                     uint16_t identification) {
    if (destination_mac == 0 || source_ip == 0 || destination_ip == 0 ||
        (payload == 0 && payload_length != 0) || payload_length > 1460u)
        return -1;
    uint8_t segment[1480];
    volatile uint8_t *clear = segment;
    uint16_t length = (uint16_t)(20u + payload_length);
    for (uint32_t i = 0; i < length; ++i) clear[i] = 0;
    write_be16(&segment[0], source_port);
    write_be16(&segment[2], destination_port);
    write_be32(&segment[4], sequence);
    write_be32(&segment[8], acknowledgement);
    segment[12] = 0x50; /* 20-byte header, no options */
    segment[13] = flags;
    write_be16(&segment[14], window);
    for (uint32_t i = 0; i < payload_length; ++i)
        segment[20 + i] = payload[i];
    write_be16(&segment[16],
               tcp_checksum(source_ip, destination_ip, segment, length));
    return network_ipv4_send(destination_mac, source_ip, destination_ip,
                             6, segment, length, identification);
}

int network_tcp_send_stream(const uint8_t destination_mac[6],
                            const uint8_t source_ip[4],
                            const uint8_t destination_ip[4],
                            uint16_t source_port, uint16_t destination_port,
                            uint32_t sequence, uint32_t acknowledgement,
                            uint8_t flags, uint16_t window,
                            const uint8_t *payload, uint16_t payload_length,
                            uint16_t identification) {
    if ((payload == 0 && payload_length != 0) ||
        (payload_length != 0 && (flags & NETWORK_TCP_SYN) != 0))
        return -1;

    if (payload_length == 0)
        return network_tcp_send(destination_mac, source_ip, destination_ip,
                                source_port, destination_port, sequence,
                                acknowledgement, flags, window, 0, 0,
                                identification);

    uint32_t offset = 0;
    uint16_t segment_index = 0;
    while (offset < payload_length) {
        uint16_t remaining = (uint16_t)(payload_length - offset);
        uint16_t chunk = remaining > 1460u ? 1460u : remaining;
        uint8_t segment_flags = flags;
        if (offset + chunk < payload_length)
            segment_flags = (uint8_t)(segment_flags &
                (uint8_t)~(NETWORK_TCP_PSH | NETWORK_TCP_FIN));

        int result = network_tcp_send(
            destination_mac, source_ip, destination_ip,
            source_port, destination_port, sequence + offset,
            acknowledgement, segment_flags, window, payload + offset,
            chunk, (uint16_t)(identification + segment_index));
        if (result <= 0) return -1;
        offset += chunk;
        ++segment_index;
    }
    return (int)payload_length;
}

int network_tcp_process(const uint8_t source_ip[4],
                        const uint8_t destination_ip[4],
                        const uint8_t *segment, uint16_t segment_length,
                        uint16_t *source_port, uint16_t *destination_port,
                        uint32_t *sequence, uint32_t *acknowledgement,
                        uint8_t *flags, const uint8_t **payload,
                        uint16_t *payload_length) {
    if (source_ip == 0 || destination_ip == 0 || segment == 0 ||
        source_port == 0 || destination_port == 0 || sequence == 0 ||
        acknowledgement == 0 || flags == 0 || payload == 0 ||
        payload_length == 0 || segment_length < 20) return 0;
    /* RFC 9293: data offset is at least five 32-bit words. Bits 1-3
       of the reserved field must be zero; NS (bit 0) remains permitted. */
    if ((segment[12] & 0x0eu) != 0u) return 0;
    uint16_t header_length = (uint16_t)((segment[12] >> 4) * 4u);
    if (header_length < 20u || header_length > segment_length) return 0;
    if (tcp_checksum(source_ip, destination_ip, segment, segment_length) != 0)
        return 0;
    *source_port = read_be16(&segment[0]);
    *destination_port = read_be16(&segment[2]);
    *sequence = read_be32(&segment[4]);
    *acknowledgement = read_be32(&segment[8]);
    *flags = segment[13];
    *payload = segment + header_length;
    *payload_length = (uint16_t)(segment_length - header_length);
    return 1;
}
