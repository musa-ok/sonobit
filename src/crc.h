/* crc.h - hata sezme kodları */
#ifndef AM_CRC_H
#define AM_CRC_H

#include <stddef.h>
#include <stdint.h>

/* CRC-8/SMBUS: polinom x^8+x^2+x+1 (0x07), başlangıç 0. Başlık için. */
uint8_t crc8(const uint8_t *p, size_t n);

/* CRC-32 (IEEE 802.3, yansıtılmış 0xEDB88320). Çerçeve gövdesi için. */
uint32_t crc32_update(uint32_t crc, const uint8_t *p, size_t n);
uint32_t crc32(const uint8_t *p, size_t n);

#endif
