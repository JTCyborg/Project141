#include "ipv4.h"
#include "virtio_net.h"

#define ETH_HEADER_SIZE 14u
#define IPV4_MIN_HEADER_SIZE 20u
#define ETHERTYPE_IPV4 0x0800u
#define IPV4_MAX_PAYLOAD 1480u

static void put_be16(uint8_t *p, uint16_t value) {
    p[0] = (uint8_t)(value >> 8);
    p[1] = (uint8_t)value;
}

static uint16_t get_be16(const uint8_t *p) {
    return (uint16_t)(((uint16_t)p[0] << 8) | p[1]);
}

static uint16_t checksum(const uint8_t *data, uint32_t length) {
    uint32_t sum = 0;
    for (uint32_t i = 0; i + 1 < length; i += 2)
        sum += ((uint32_t)data[i] << 8) | data[i + 1];
    if (length & 1u) sum += (uint32_t)data[length - 1] << 8;
    while (sum >> 16) sum = (sum & 0xffffu) + (sum >> 16);
    return (uint16_t)~sum;
}

int network_ipv4_send(const uint8_t destination_mac[6],
                      const uint8_t source_ip[4],
                      const uint8_t destination_ip[4],
                      uint8_t protocol, const uint8_t *payload,
                      uint16_t payload_length, uint16_t identification) {
    const struct virtio_net_info *net = virtio_net_get_info();
    if (net == 0 || !net->queues_ready || destination_mac == 0 ||
        source_ip == 0 || destination_ip == 0 ||
        (payload == 0 && payload_length != 0) ||
        payload_length > IPV4_MAX_PAYLOAD) return -1;

    uint8_t frame[ETH_HEADER_SIZE + IPV4_MIN_HEADER_SIZE + IPV4_MAX_PAYLOAD];
    volatile uint8_t *clear = frame;
    for (uint32_t i = 0; i < ETH_HEADER_SIZE + IPV4_MIN_HEADER_SIZE +
                              payload_length; ++i) clear[i] = 0;
    for (uint32_t i = 0; i < 6; ++i) {
        frame[i] = destination_mac[i];
        frame[6 + i] = net->mac[i];
    }
    put_be16(&frame[12], ETHERTYPE_IPV4);

    uint8_t *ip = frame + ETH_HEADER_SIZE;
    ip[0] = 0x45;
    put_be16(&ip[2], (uint16_t)(IPV4_MIN_HEADER_SIZE + payload_length));
    put_be16(&ip[4], identification);
    put_be16(&ip[6], 0x4000u); /* Don't fragment. */
    ip[8] = 64;
    ip[9] = protocol;
    for (uint32_t i = 0; i < 4; ++i) {
        ip[12 + i] = source_ip[i];
        ip[16 + i] = destination_ip[i];
    }
    put_be16(&ip[10], checksum(ip, IPV4_MIN_HEADER_SIZE));
    for (uint32_t i = 0; i < payload_length; ++i)
        ip[IPV4_MIN_HEADER_SIZE + i] = payload[i];

    return virtio_net_send(frame,
        (uint16_t)(ETH_HEADER_SIZE + IPV4_MIN_HEADER_SIZE + payload_length));
}

int network_ipv4_process(const uint8_t *frame, uint32_t frame_length,
                         uint8_t source_ip[4], uint8_t destination_ip[4],
                         uint8_t *protocol, const uint8_t **payload,
                         uint16_t *payload_length) {
    if (frame == 0 || source_ip == 0 || destination_ip == 0 ||
        protocol == 0 || payload == 0 || payload_length == 0 ||
        frame_length < ETH_HEADER_SIZE + IPV4_MIN_HEADER_SIZE ||
        get_be16(&frame[12]) != ETHERTYPE_IPV4) return 0;

    const uint8_t *ip = frame + ETH_HEADER_SIZE;
    if ((ip[0] >> 4) != 4) return 0;
    uint32_t header_length = (uint32_t)(ip[0] & 0x0fu) * 4u;
    if (header_length < IPV4_MIN_HEADER_SIZE || header_length > 60u ||
        frame_length < ETH_HEADER_SIZE + header_length) return 0;

    uint16_t total_length = get_be16(&ip[2]);
    if (total_length < header_length ||
        total_length > frame_length - ETH_HEADER_SIZE ||
        checksum(ip, header_length) != 0) return 0;

    uint16_t fragment = get_be16(&ip[6]);
    if ((fragment & 0x1fffu) != 0 || (fragment & 0x2000u) != 0)
        return 0;

    for (uint32_t i = 0; i < 4; ++i) {
        source_ip[i] = ip[12 + i];
        destination_ip[i] = ip[16 + i];
    }
    *protocol = ip[9];
    *payload = ip + header_length;
    *payload_length = (uint16_t)(total_length - header_length);
    return 1;
}
