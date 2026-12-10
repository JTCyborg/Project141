#include "arp.h"
#include "virtio_net.h"

#define ETH_HEADER_SIZE 14u
#define ARP_PACKET_SIZE 28u
#define ETHERTYPE_ARP 0x0806u
#define ARP_HTYPE_ETHERNET 1u
#define ARP_PTYPE_IPV4 0x0800u
#define ARP_REQUEST 1u
#define ARP_REPLY 2u

static void put_be16(uint8_t *p, uint16_t value) {
    p[0] = (uint8_t)(value >> 8);
    p[1] = (uint8_t)value;
}

static uint16_t get_be16(const uint8_t *p) {
    return (uint16_t)(((uint16_t)p[0] << 8) | p[1]);
}

int network_arp_request(const uint8_t local_ip[4], const uint8_t target_ip[4]) {
    const struct virtio_net_info *net = virtio_net_get_info();
    if (net == 0 || !net->queues_ready || local_ip == 0 || target_ip == 0)
        return -1;

    uint8_t frame[ETH_HEADER_SIZE + ARP_PACKET_SIZE];
    volatile uint8_t *clear = frame;
    for (uint32_t i = 0; i < sizeof(frame); ++i) clear[i] = 0;
    for (uint32_t i = 0; i < 6; ++i) {
        frame[i] = 0xff;
        frame[6 + i] = net->mac[i];
    }
    put_be16(&frame[12], ETHERTYPE_ARP);

    uint8_t *arp = frame + ETH_HEADER_SIZE;
    put_be16(&arp[0], ARP_HTYPE_ETHERNET);
    put_be16(&arp[2], ARP_PTYPE_IPV4);
    arp[4] = 6;
    arp[5] = 4;
    put_be16(&arp[6], ARP_REQUEST);
    for (uint32_t i = 0; i < 6; ++i) arp[8 + i] = net->mac[i];
    for (uint32_t i = 0; i < 4; ++i) {
        arp[14 + i] = local_ip[i];
        arp[24 + i] = target_ip[i];
    }
    return virtio_net_send(frame, sizeof(frame));
}

int network_arp_process(const uint8_t *frame, uint32_t length,
                        const uint8_t local_ip[4],
                        uint8_t sender_mac[6], uint8_t sender_ip[4]) {
    if (frame == 0 || local_ip == 0 || sender_mac == 0 || sender_ip == 0 ||
        length < ETH_HEADER_SIZE + ARP_PACKET_SIZE ||
        get_be16(&frame[12]) != ETHERTYPE_ARP)
        return 0;

    const uint8_t *arp = frame + ETH_HEADER_SIZE;
    if (get_be16(&arp[0]) != ARP_HTYPE_ETHERNET ||
        get_be16(&arp[2]) != ARP_PTYPE_IPV4 ||
        arp[4] != 6 || arp[5] != 4 ||
        get_be16(&arp[6]) != ARP_REPLY)
        return 0;

    for (uint32_t i = 0; i < 4; ++i)
        if (arp[24 + i] != local_ip[i]) return 0;

    for (uint32_t i = 0; i < 6; ++i) sender_mac[i] = arp[8 + i];
    for (uint32_t i = 0; i < 4; ++i) sender_ip[i] = arp[14 + i];
    return 1;
}
