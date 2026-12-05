/* bench.h - Monte Carlo deneyleri: BER, çerçeve hata oranı ve ARQ verimi */
#ifndef AM_BENCH_H
#define AM_BENCH_H

#include "amodem.h"

#include <stdio.h>

#define AM_TURNAROUND_S 0.30 /* alıcı yanıt vermeden önce bekleme süresi */
#define AM_ACK_MARGIN_S 0.80 /* ACK zaman aşımı payı                     */

/* Uyumsuz (noncoherent) M-FSK için kuramsal bit hata olasılığı. */
double mfsk_ber_theory(int m, double esn0_linear);

/* M = 2, 4, 16 için Eb/N0'a karşı BER (benzetim + kuram). */
int bench_ber(const am_config *base, FILE *out, long max_bits, uint64_t seed);

/* AWGN ve darbe gürültüsü altında FEC açık/kapalı çerçeve hata oranı. */
int bench_fer(const am_config *base, FILE *out, int trials, int payload, uint64_t seed);

/* Durdur-ve-Bekle ARQ ile dosya aktarımı: FEC açık/kapalı net veri hızı. */
int bench_arq(const am_config *base, FILE *out, int trials, int file_size, int chunk,
              uint64_t seed);

/* Tek yansımalı yankı altında koruma aralığının (guard) çerçeve hata oranına etkisi. */
int bench_echo(const am_config *base, FILE *out, int trials, int payload, uint64_t seed);

#endif
