#ifndef PROJECT141_DNS_H
#define PROJECT141_DNS_H

#include <stdint.h>

/* Returns 1 and copies the first IN/A answer, 0 for no A answer, -1 malformed. */
int network_dns_parse_a(const uint8_t *message, uint16_t length,
                        uint16_t expected_id, uint8_t address[4]);

#endif
