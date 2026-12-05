/* channel.h - akustik kanal simülatörü (AWGN + darbe gürültüsü + yankı) */
#ifndef AM_CHANNEL_H
#define AM_CHANNEL_H

#include "amodem.h"

typedef struct {
    uint64_t s;
    int      have_spare;
    double   spare;
} am_rng;

void     rng_seed(am_rng *r, uint64_t seed);
uint64_t rng_u64(am_rng *r);
double   rng_uniform(am_rng *r); /* [0, 1) */
double   rng_gauss(am_rng *r);   /* N(0, 1) */

typedef struct {
    double sigma;       /* AWGN standart sapması (örnek başına)  */
    double burst_rate;  /* saniyedeki ortalama darbe gürültüsü    */
    double burst_len;   /* darbe süresi (s)                       */
    double burst_sigma; /* darbe süresince gürültü sapması        */
    double echo_gain;   /* tek yansıma kazancı                    */
    double echo_delay;  /* yansıma gecikmesi (s)                  */
} am_channel;

/* Es/N0 (dB) değerinden örnek başına gürültü sapması: sigma^2 = A^2 N / (4 Es/N0) */
double channel_sigma(const am_config *c, double esn0_db);
void   channel_apply(const am_channel *ch, int sample_rate, float *x, size_t n, am_rng *r);

#endif
