/* crc.c - CRC-8 ve tablo tabanlı CRC-32 */
#include "crc.h"

uint8_t crc8(const uint8_t *p, size_t n)
{
    uint8_t crc = 0;
    while (n--) {
        crc ^= *p++;
        for (int i = 0; i < 8; i++)
            crc = (uint8_t)((crc & 0x80) ? (crc << 1) ^ 0x07 : crc << 1);
    }
    return crc;
}

static uint32_t crc_table[256];
static int crc_table_ready;

static void crc32_init(void)
{
    for (uint32_t i = 0; i < 256; i++) {
        uint32_t c = i;
        for (int k = 0; k < 8; k++)
            c = (c & 1) ? 0xEDB88320u ^ (c >> 1) : c >> 1;
        crc_table[i] = c;
    }
    crc_table_ready = 1;
}

/* crc: önceki ara değer (ilk çağrıda 0). */
uint32_t crc32_update(uint32_t crc, const uint8_t *p, size_t n)
{
    if (!crc_table_ready)
        crc32_init();
    crc = ~crc;
    while (n--)
        crc = crc_table[(crc ^ *p++) & 0xFF] ^ (crc >> 8);
    return ~crc;
}

uint32_t crc32(const uint8_t *p, size_t n) { return crc32_update(0, p, n); }
