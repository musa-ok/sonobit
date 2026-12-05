/* modem.h - fiziksel katman: sürekli fazlı M-FSK modülatör ve Goertzel tabanlı demodülatör */
#ifndef AM_MODEM_H
#define AM_MODEM_H

#include "amodem.h"
#include "frame.h"

/* ---- Modülatör ---- */

size_t mod_burst_len(const am_config *c, size_t nbytes);
/* önsöz + senkron + bytes + kuyruk; out en az mod_burst_len() örnek tutmalı */
size_t mod_burst(const am_config *c, const uint8_t *bytes, size_t nbytes, float *out);
/* çerçeveyi kodlayıp modüle eder; dönen tampon malloc ile ayrılır */
float *mod_frame(const am_config *c, const am_frame *f, size_t *nsamples);
double mod_frame_duration(const am_config *c, int payload_len, int fec);
/* ham sembol dizisini modüle eder (BER ölçümü için); phase sürekliliği korur */
void mod_symbols(const am_config *c, double *phase, const int *syms, size_t n, float *out);

/* ---- Ton dedektörü (Goertzel bankası) ---- */

typedef struct {
    int    m;
    double coef[AM_MAX_TONES];
} am_detector;

void detector_init(am_detector *d, const am_config *c);
/* window uzunluğundaki pencerede en güçlü tonu döndürür; energy[] doldurulur */
int detector_run(const am_detector *d, const float *x, int window, double *energy);

/* ---- Akışlı demodülatör ---- */

typedef struct {
    int      corrected;  /* FEC'in düzelttiği bit sayısı              */
    double   snr_db;     /* tahmini ton/komşu-ton enerji oranı (dB)   */
    int      phase;      /* çerçeveyi yakalayan zamanlama hipotezi    */
    uint64_t end_sample; /* çerçevenin çözüldüğü örnek indeksi         */
} am_rxinfo;

typedef struct {
    uint64_t syncs, header_fail, crc_fail, frames;
} am_demod_stats;

typedef void (*am_frame_fn)(const am_frame *f, const am_rxinfo *info, void *user);

typedef struct am_demod am_demod;

am_demod             *demod_new(const am_config *c, am_frame_fn fn, void *user);
void                  demod_free(am_demod *d);
void                  demod_reset(am_demod *d);
void                  demod_push(am_demod *d, const float *x, size_t n);
const am_demod_stats *demod_stats(const am_demod *d);

#endif
