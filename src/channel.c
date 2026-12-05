/* channel.c - kanal modeli ve tekrarlanabilir rastgele sayı üreteci */
#include "channel.h"

#include <math.h>

void rng_seed(am_rng *r, uint64_t seed)
{
    r->s = seed ? seed : 0x9E3779B97F4A7C15ull;
    r->have_spare = 0;
}

uint64_t rng_u64(am_rng *r) /* xorshift64* */
{
    uint64_t x = r->s;
    x ^= x >> 12;
    x ^= x << 25;
    x ^= x >> 27;
    r->s = x;
    return x * 0x2545F4914F6CDD1Dull;
}

double rng_uniform(am_rng *r) { return (double)(rng_u64(r) >> 11) * (1.0 / 9007199254740992.0); }

double rng_gauss(am_rng *r) /* Marsaglia kutupsal yöntemi */
{
    if (r->have_spare) {
        r->have_spare = 0;
        return r->spare;
    }
    double u, v, s;
    do {
        u = 2.0 * rng_uniform(r) - 1.0;
        v = 2.0 * rng_uniform(r) - 1.0;
        s = u * u + v * v;
    } while (s >= 1.0 || s == 0.0);
    double m = sqrt(-2.0 * log(s) / s);
    r->spare = v * m;
    r->have_spare = 1;
    return u * m;
}

double channel_sigma(const am_config *c, double esn0_db)
{
    double es = pow(10.0, esn0_db / 10.0);
    return c->amplitude * sqrt(am_samples_per_symbol(c) / (4.0 * es));
}

void channel_apply(const am_channel *ch, int fs, float *x, size_t n, am_rng *r)
{
    if (ch->echo_gain != 0.0) {
        size_t d = (size_t)(ch->echo_delay * fs);
        for (size_t i = n; i-- > d && d > 0;)
            x[i] += (float)(ch->echo_gain * x[i - d]);
    }
    if (ch->burst_rate > 0.0 && ch->burst_len > 0.0) {
        double p = ch->burst_rate / fs; /* örnek başına darbe başlama olasılığı */
        size_t blen = (size_t)(ch->burst_len * fs);
        size_t i = 0;
        for (;;) {
            double gap = -log(1.0 - rng_uniform(r)) / p; /* üstel bekleme süresi */
            if (gap >= (double)(n - i))
                break;
            i += (size_t)gap;
            for (size_t k = 0; k < blen && i < n; k++, i++)
                x[i] += (float)(ch->burst_sigma * rng_gauss(r));
            if (i >= n)
                break;
        }
    }
    if (ch->sigma > 0.0)
        for (size_t i = 0; i < n; i++)
            x[i] += (float)(ch->sigma * rng_gauss(r));
}
