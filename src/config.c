/* config.c - modem yapılandırması ve doğrulaması */
#include "amodem.h"

#include <math.h>
#include <stdio.h>

void am_config_default(am_config *c)
{
    c->sample_rate = 48000;
    c->baud        = 100;
    c->m           = 4;
    c->f_base      = 1500.0;
    c->f_spacing   = 200.0;
    c->amplitude   = 0.6;
    c->preamble    = 24;
    c->fec         = 1;
    c->phases      = 8;
    c->guard       = 0.0;
}

int am_bits_per_symbol(const am_config *c)
{
    switch (c->m) {
    case 2:  return 1;
    case 4:  return 2;
    case 16: return 4;
    default: return 0;
    }
}

int am_samples_per_symbol(const am_config *c) { return c->sample_rate / c->baud; }

double am_tone_freq(const am_config *c, int sym) { return c->f_base + sym * c->f_spacing; }

double am_bitrate(const am_config *c) { return (double)c->baud * am_bits_per_symbol(c); }

int am_effective_phases(const am_config *c)
{
    /* sembol uzunluğunu tam bölen, istenen değeri aşmayan en büyük faz sayısı */
    int N = am_samples_per_symbol(c), p = c->phases;
    while (p > 1 && N % p != 0)
        p--;
    return p;
}

static int is_multiple(double x, int of) { return fabs(x / of - floor(x / of + 0.5)) < 1e-9; }

int am_config_check(const am_config *c, char *err, size_t n)
{
    if (am_bits_per_symbol(c) == 0) {
        snprintf(err, n, "M 2, 4 veya 16 olmalı (verilen: %d)", c->m);
        return -1;
    }
    if (c->baud <= 0 || c->sample_rate <= 0 || c->sample_rate % c->baud != 0) {
        snprintf(err, n, "örnekleme frekansı (%d) baud hızının (%d) tam katı olmalı",
                 c->sample_rate, c->baud);
        return -1;
    }
    /* Dikgenlik (orthogonality) için tonlar 1/T = baud'un tam katlarında olmalı. */
    if (c->f_base <= 0 || !is_multiple(c->f_base, c->baud) || !is_multiple(c->f_spacing, c->baud)
        || c->f_spacing < c->baud) {
        snprintf(err, n, "taban frekans ve ton aralığı baud'un (%d) tam katı, aralık >= baud olmalı",
                 c->baud);
        return -1;
    }
    if (am_tone_freq(c, c->m - 1) >= c->sample_rate / 2.0) {
        snprintf(err, n, "en yüksek ton (%.0f Hz) Nyquist sınırını (%d Hz) aşıyor",
                 am_tone_freq(c, c->m - 1), c->sample_rate / 2);
        return -1;
    }
    if (c->phases < 1 || c->phases > AM_MAX_PHASES) {
        snprintf(err, n, "faz sayısı 1..%d arasında olmalı", AM_MAX_PHASES);
        return -1;
    }
    if (c->guard < 0.0 || c->guard > 0.5) {
        snprintf(err, n, "koruma oranı 0..0.5 arasında olmalı");
        return -1;
    }
    if (c->amplitude <= 0.0 || c->amplitude > 1.0) {
        snprintf(err, n, "genlik 0..1 arasında olmalı");
        return -1;
    }
    if (c->preamble < 8) {
        snprintf(err, n, "önsöz en az 8 sembol olmalı");
        return -1;
    }
    return 0;
}
