/* fec.h - ileri hata düzeltme: genişletilmiş Hamming(8,4) + 8x8 bit serpiştirici */
#ifndef AM_FEC_H
#define AM_FEC_H

#include <stddef.h>
#include <stdint.h>

/* 4 bitlik veriyi 8 bitlik SECDED kod kelimesine çevirir (d_min = 4). */
uint8_t hamming84_encode(uint8_t nibble);

/* 0: hatasız, 1: tek bit düzeltildi, -1: çift hata sezildi (düzeltilemez) */
int hamming84_decode(uint8_t cw, uint8_t *nibble);

/* n bayt -> 2n bayt kod kelimesi */
void fec_encode(const uint8_t *in, size_t n, uint8_t *out);

/* n (çift) bayt kod -> n/2 bayt veri. Düzeltilemeyen kelime varsa -1. */
int fec_decode(const uint8_t *in, size_t n, uint8_t *out, int *corrected);

/* 8 baytlık bloğu 8x8 bit matrisi olarak devrik alır; kendi tersidir.
 * Böylece havadaki ardışık bit hataları farklı kod kelimelerine dağılır. */
void interleave8(uint8_t blk[8]);

#endif
