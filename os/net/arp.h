#ifndef PROJECT141_ARP_H
#define PROJECT141_ARP_H

#include <stdint.h>

/* Send an Ethernet ARP request for target_ip using the configured local IP. */
int network_arp_request(const uint8_t local_ip[4], const uint8_t target_ip[4]);

/* Return 1 for a valid ARP reply addressed to local_ip; copy sender identity. */
int network_arp_process(const uint8_t *frame, uint32_t length,
                        const uint8_t local_ip[4],
                        uint8_t sender_mac[6], uint8_t sender_ip[4]);

#endif
