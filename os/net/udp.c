#include "udp.h"
#include "ipv4.h"

static uint16_t get_be16(const uint8_t *p) {
    return (uint16_t)(((uint16_t)p[0] << 8) | p[1]);
}
static void put_be16(uint8_t *p, uint16_t v) {
    p[0] = (uint8_t)(v >> 8);
    p[1] = (uint8_t)v;
}
static uint16_t udp_checksum(const uint8_t source[4],
                             const uint8_t destination[4],
                             const uint8_t *udp, uint16_t length) {
    uint32_t sum = 0;
    for (uint32_t i = 0; i < 4; i += 2) {
        sum += ((uint32_t)source[i] << 8) | source[i + 1];
        sum += ((uint32_t)destination[i] << 8) | destination[i + 1];
    }
    sum += 17u;
    sum += length;
    for (uint32_t i = 0; i + 1 < length; i += 2)
        sum += ((uint32_t)udp[i] << 8) | udp[i + 1];
    if (length & 1u) sum += (uint32_t)udp[length - 1] << 8;
    while (sum >> 16) sum = (sum & 0xffffu) + (sum >> 16);
    uint16_t result = (uint16_t)~sum;
    return result == 0 ? 0xffffu : result;
}

int network_udp_send(const uint8_t destination_mac[6],
                     const uint8_t source_ip[4],
                     const uint8_t destination_ip[4],
                     uint16_t source_port, uint16_t destination_port,
                     const uint8_t *payload, uint16_t payload_length,
                     uint16_t identification) {
    if ((payload == 0 && payload_length != 0) ||
        payload_length > 1472u) return -1;
    uint8_t datagram[1480];
    volatile uint8_t *clear = datagram;
    uint16_t length = (uint16_t)(8u + payload_length);
    for (uint32_t i = 0; i < length; ++i) clear[i] = 0;
    put_be16(&datagram[0], source_port);
    put_be16(&datagram[2], destination_port);
    put_be16(&datagram[4], length);
    for (uint32_t i = 0; i < payload_length; ++i)
        datagram[8 + i] = payload[i];
    /* IPv4 permits a zero UDP checksum; use it for the initial stack. */
    return network_ipv4_send(destination_mac, source_ip, destination_ip,
                             17, datagram, length, identification);
}

int network_udp_process(const uint8_t source_ip[4],
                        const uint8_t destination_ip[4],
                        const uint8_t *datagram, uint16_t datagram_length,
                        uint16_t *source_port, uint16_t *destination_port,
                        const uint8_t **payload, uint16_t *payload_length) {
    if (source_ip == 0 || destination_ip == 0 || datagram == 0 ||
        source_port == 0 || destination_port == 0 || payload == 0 ||
        payload_length == 0 || datagram_length < 8) return 0;
    uint16_t length = get_be16(&datagram[4]);
    if (length < 8 || length > datagram_length) return 0;
    uint16_t checksum = get_be16(&datagram[6]);
    if (checksum != 0 &&
        udp_checksum(source_ip, destination_ip, datagram, length) != 0xffffu)
        return 0;
    *source_port = get_be16(&datagram[0]);
    *destination_port = get_be16(&datagram[2]);
    *payload = datagram + 8;
    *payload_length = (uint16_t)(length - 8);
    return 1;
}
