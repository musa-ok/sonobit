/*
 * amodem.h - Akustik modem: ortak sabitler ve modem yapılandırması.
 *
 * Proje: Ses Dalgaları Üzerinden Güvenilir Veri Aktarımı (M-FSK Akustik Modem)
 * Ders : Veri Haberleşmesi - İstanbul Arel Üniversitesi
 */
#ifndef AMODEM_H
#define AMODEM_H

#include <stddef.h>
#include <stdint.h>

#define AM_VERSION       "1.0"
#define AM_MAX_PAYLOAD   255
#define AM_SYNC_WORD     0x1ACFFC1Du /* CCSDS "attached sync marker" */
#define AM_SYNC_BITS     32
#define AM_SYNC_MAX_ERR  2           /* senkron kelimesinde tolere edilen bit hatası */
#define AM_TAIL_SYMS     2           /* çerçeve sonundaki kuyruk sembolleri */
#define AM_MAX_PHASES    16
#define AM_MAX_TONES     16

typedef struct {
    int    sample_rate; /* örnekleme frekansı (Hz)                          */
    int    baud;        /* saniyedeki sembol sayısı                         */
    int    m;           /* ton sayısı: 2, 4 veya 16 (M-FSK)                 */
    double f_base;      /* 0 numaralı tonun frekansı (Hz)                   */
    double f_spacing;   /* tonlar arası aralık (Hz)                         */
    double amplitude;   /* tepe genlik, 0..1                                */
    int    preamble;    /* önsöz (preamble) uzunluğu, sembol                */
    int    fec;         /* 1: gövdeye Hamming(8,4) + serpiştirme uygula     */
    int    phases;      /* alıcıdaki sembol-zamanlama hipotezi sayısı       */
    double guard;       /* sembol başında yok sayılan oran (yankı koruması) */
} am_config;

void   am_config_default(am_config *c);
int    am_config_check(const am_config *c, char *err, size_t errlen);
int    am_bits_per_symbol(const am_config *c);
int    am_samples_per_symbol(const am_config *c);
double am_tone_freq(const am_config *c, int sym);
double am_bitrate(const am_config *c);
int    am_effective_phases(const am_config *c); /* N'yi bölen faz sayısı */

#endif
