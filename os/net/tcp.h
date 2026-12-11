#ifndef PROJECT141_TCP_H
#define PROJECT141_TCP_H

#include <stdint.h>

#define NETWORK_TCP_FIN 0x01u
#define NETWORK_TCP_SYN 0x02u
#define NETWORK_TCP_RST 0x04u
#define NETWORK_TCP_PSH 0x08u
#define NETWORK_TCP_ACK 0x10u

int network_tcp_send(const uint8_t destination_mac[6],
                     const uint8_t source_ip[4],
                     const uint8_t destination_ip[4],
                     uint16_t source_port, uint16_t destination_port,
                     uint32_t sequence, uint32_t acknowledgement,
                     uint8_t flags, uint16_t window,
                     const uint8_t *payload, uint16_t payload_length,
                     uint16_t identification);

int network_tcp_send_stream(const uint8_t destination_mac[6],
                            const uint8_t source_ip[4],
                            const uint8_t destination_ip[4],
                            uint16_t source_port, uint16_t destination_port,
                            uint32_t sequence, uint32_t acknowledgement,
                            uint8_t flags, uint16_t window,
                            const uint8_t *payload, uint16_t payload_length,
                            uint16_t identification);

int network_tcp_process(const uint8_t source_ip[4],
                        const uint8_t destination_ip[4],
                        const uint8_t *segment, uint16_t segment_length,
                        uint16_t *source_port, uint16_t *destination_port,
                        uint32_t *sequence, uint32_t *acknowledgement,
                        uint8_t *flags, const uint8_t **payload,
                        uint16_t *payload_length);

#endif
