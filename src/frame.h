/*
 * frame.h - veri bağı katmanı çerçeve yapısı.
 *
 * Havadaki çerçeve (önsöz ve senkron kelimesinden sonra):
 *
 *   BAŞLIK (her zaman FEC'li, 8 bayt kod)      GÖVDE (FEC bayrağına göre)
 *   +-----------+-----+-----+------+          +-------------+--------+
 *   | tip|bayrak| sıra| uzun| CRC-8|          | yük (0..255)| CRC-32 |
 *   +-----------+-----+-----+------+          +-------------+--------+
 *       1 B       1 B   1 B   1 B                  len B        4 B
 *
 * CRC-32, başlığın ilk üç baytı ile yükü kapsar.
 */
#ifndef AM_FRAME_H
#define AM_FRAME_H

#include "amodem.h"

enum { AM_FT_DATA = 1, AM_FT_ACK = 2, AM_FT_START = 3 };

#define AM_FF_FEC  0x1 /* gövde Hamming(8,4) + serpiştirme ile kodlu */
#define AM_FF_LAST 0x2 /* aktarımın son çerçevesi                    */

#define AM_HDR_CODED       8
#define AM_BODY_MAX_CODED  (2 * (AM_MAX_PAYLOAD + 5))
#define AM_FRAME_MAX_CODED (AM_HDR_CODED + AM_BODY_MAX_CODED)

typedef struct {
    uint8_t type;
    uint8_t flags;
    uint8_t seq;
    uint8_t len;
    uint8_t payload[AM_MAX_PAYLOAD];
} am_frame;

size_t      frame_body_coded_len(int len, int fec);
size_t      frame_encode(const am_frame *f, uint8_t *out); /* havadaki bayt sayısını döndürür */
int         frame_decode_header(const uint8_t *coded, am_frame *f, int *corrected);
int         frame_decode_body(const uint8_t *coded, am_frame *f, int *corrected);
int         frame_equal(const am_frame *a, const am_frame *b);
const char *frame_type_name(int type);

#endif
