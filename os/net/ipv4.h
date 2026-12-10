#ifndef PROJECT141_IPV4_H
#define PROJECT141_IPV4_H

#include <stdint.h>

/* Send an IPv4 packet in an Ethernet frame. Payload is not modified. */
int network_ipv4_send(const uint8_t destination_mac[6],
                      const uint8_t source_ip[4],
                      const uint8_t destination_ip[4],
                      uint8_t protocol, const uint8_t *payload,
                      uint16_t payload_length, uint16_t identification);

/* Validate and expose an IPv4 packet carried by an Ethernet frame.
   Returns 1 for a valid packet, 0 for unrelated/invalid frames. */
int network_ipv4_process(const uint8_t *frame, uint32_t frame_length,
                         uint8_t source_ip[4], uint8_t destination_ip[4],
                         uint8_t *protocol, const uint8_t **payload,
                         uint16_t *payload_length);

#endif
