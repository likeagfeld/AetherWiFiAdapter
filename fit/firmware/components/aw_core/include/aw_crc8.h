/* CRC-8 of the wire protocol: polynomial 07h, start 00h, no reflection, no final XOR.
 * Check value: "123456789" -> F4h (docs/PROTOCOL-DRAFT.md section 3). */
#ifndef AW_CRC8_H
#define AW_CRC8_H
#include <stddef.h>
#include <stdint.h>

uint8_t aw_crc8(uint8_t crc, const uint8_t *p, size_t n);

#endif
