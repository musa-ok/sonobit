/* fec.c - genişletilmiş Hamming(8,4) SECDED kodu ve blok serpiştirici */
#include "fec.h"

#include <string.h>

/*
 * Kod kelimesi düzeni (MSB -> LSB): p1 p2 d1 p3 d2 d3 d4 p0
 *   p1 = d1^d2^d4, p2 = d1^d3^d4, p3 = d2^d3^d4  (klasik Hamming(7,4))
 *   p0 = ilk 7 bitin genel paritesi             (çift hata sezimi)
 */
uint8_t hamming84_encode(uint8_t nib)
{
    int d1 = (nib >> 3) & 1, d2 = (nib >> 2) & 1, d3 = (nib >> 1) & 1, d4 = nib & 1;
    int p1 = d1 ^ d2 ^ d4, p2 = d1 ^ d3 ^ d4, p3 = d2 ^ d3 ^ d4;
    uint8_t cw7 = (uint8_t)(p1 << 6 | p2 << 5 | d1 << 4 | p3 << 3 | d2 << 2 | d3 << 1 | d4);
    int p0 = __builtin_popcount(cw7) & 1;
    return (uint8_t)(cw7 << 1 | p0);
}

/* Sendrom tabanlı çözme. */
int hamming84_decode(uint8_t cw, uint8_t *nib)
{
    int b[8]; /* b[1..7] Hamming konumları, b[0] genel parite */
    for (int i = 1; i <= 7; i++)
        b[i] = (cw >> (8 - i)) & 1;
    b[0] = cw & 1;

    int s1 = b[1] ^ b[3] ^ b[5] ^ b[7];
    int s2 = b[2] ^ b[3] ^ b[6] ^ b[7];
    int s3 = b[4] ^ b[5] ^ b[6] ^ b[7];
    int syndrome = s1 | s2 << 1 | s3 << 2; /* hatalı bitin konumu (1..7) */
    int parity = __builtin_popcount(cw) & 1;

    int status = 0;
    if (syndrome && !parity)
        return -1;                 /* çift hata: sezildi, düzeltilemez */
    if (syndrome) {
        b[syndrome] ^= 1;          /* tek hata: düzelt */
        status = 1;
    } else if (parity) {
        status = 1;                /* hata yalnızca p0 bitinde */
    }
    *nib = (uint8_t)(b[3] << 3 | b[5] << 2 | b[6] << 1 | b[7]);
    return status;
}

void fec_encode(const uint8_t *in, size_t n, uint8_t *out)
{
    for (size_t i = 0; i < n; i++) {
        out[2 * i]     = hamming84_encode(in[i] >> 4);
        out[2 * i + 1] = hamming84_encode(in[i] & 0x0F);
    }
}

int fec_decode(const uint8_t *in, size_t n, uint8_t *out, int *corrected)
{
    int fixed = 0, bad = 0;
    for (size_t i = 0; i + 1 < n; i += 2) {
        uint8_t hi = 0, lo = 0;
        int a = hamming84_decode(in[i], &hi);
        int b = hamming84_decode(in[i + 1], &lo);
        if (a < 0 || b < 0)
            bad = 1;
        fixed += (a > 0) + (b > 0);
        out[i / 2] = (uint8_t)(hi << 4 | lo);
    }
    if (corrected)
        *corrected += fixed;
    return bad ? -1 : 0;
}

void interleave8(uint8_t blk[8])
{
    uint8_t t[8] = {0};
    for (int r = 0; r < 8; r++)
        for (int c = 0; c < 8; c++)
            if (blk[r] & (0x80 >> c))
                t[c] |= (uint8_t)(0x80 >> r);
    memcpy(blk, t, 8);
}
