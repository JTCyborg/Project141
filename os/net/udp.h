#ifndef PROJECT141_UDP_H
#define PROJECT141_UDP_H

#include <stdint.h>

int network_udp_send(const uint8_t destination_mac[6],
                     const uint8_t source_ip[4],
                     const uint8_t destination_ip[4],
                     uint16_t source_port, uint16_t destination_port,
                     const uint8_t *payload, uint16_t payload_length,
                     uint16_t identification);

/* Parse a UDP datagram from an IPv4 payload. Returns 1 when valid. */
int network_udp_process(const uint8_t source_ip[4],
                        const uint8_t destination_ip[4],
                        const uint8_t *datagram, uint16_t datagram_length,
                        uint16_t *source_port, uint16_t *destination_port,
                        const uint8_t **payload, uint16_t *payload_length);

#endif
