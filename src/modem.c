/*
 * modem.c - sürekli fazlı M-FSK (CPFSK) modülasyon ve çok fazlı Goertzel demodülasyonu.
 *
 * Alıcı, sembol sınırını bilmediği için P adet zamanlama hipotezini (faz) paralel
 * çalıştırır: her N/P örnekte bir, son N örneklik pencere Goertzel ile çözülür ve
 * sıradaki fazın bit kaydına eklenir. Senkron kelimesini <= 2 bit hatayla yakalayan
 * faz başlığı ve gövdeyi okur; CRC'yi ilk geçen faz çerçeveyi teslim eder.
 */
#include "modem.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

/* ------------------------------------------------------------------ */
/* Modülatör                                                          */
/* ------------------------------------------------------------------ */

static size_t burst_symbols(const am_config *c, size_t nbytes)
{
    int bps = am_bits_per_symbol(c);
    return (size_t)c->preamble + AM_SYNC_BITS / bps + nbytes * 8 / bps + AM_TAIL_SYMS;
}

size_t mod_burst_len(const am_config *c, size_t nbytes)
{
    return burst_symbols(c, nbytes) * (size_t)am_samples_per_symbol(c);
}

static size_t bytes_to_symbols(const uint8_t *b, size_t n, int bps, int *syms)
{
    size_t k = 0;
    int mask = (1 << bps) - 1;
    for (size_t i = 0; i < n; i++)
        for (int sh = 8 - bps; sh >= 0; sh -= bps)
            syms[k++] = (b[i] >> sh) & mask;
    return k;
}

void mod_symbols(const am_config *c, double *phase, const int *syms, size_t n, float *out)
{
    int N = am_samples_per_symbol(c);
    double ph = *phase;
    for (size_t i = 0; i < n; i++) {
        double w = 2.0 * M_PI * am_tone_freq(c, syms[i]) / c->sample_rate;
        for (int k = 0; k < N; k++) {
            *out++ = (float)(c->amplitude * sin(ph));
            ph += w;
        }
        ph = fmod(ph, 2.0 * M_PI); /* faz sürekliliği: tıklama ve spektral yayılma yok */
    }
    *phase = ph;
}

size_t mod_burst(const am_config *c, const uint8_t *bytes, size_t nbytes, float *out)
{
    int bps = am_bits_per_symbol(c), N = am_samples_per_symbol(c);
    size_t nsym = burst_symbols(c, nbytes);
    int *syms = malloc(sizeof(int) * nsym);
    if (!syms)
        return 0;

    size_t k = 0;
    for (int i = 0; i < c->preamble; i++)
        syms[k++] = (i & 1) ? c->m - 1 : 0; /* 0, M-1, 0, M-1 ... */
    const uint8_t sw[4] = {AM_SYNC_WORD >> 24, (AM_SYNC_WORD >> 16) & 0xFF,
                           (AM_SYNC_WORD >> 8) & 0xFF, AM_SYNC_WORD & 0xFF};
    k += bytes_to_symbols(sw, 4, bps, syms + k);
    k += bytes_to_symbols(bytes, nbytes, bps, syms + k);
    for (int i = 0; i < AM_TAIL_SYMS; i++)
        syms[k++] = 0;

    double ph = 0.0;
    mod_symbols(c, &ph, syms, k, out);
    free(syms);

    /* 5 ms yükseltilmiş kosinüs rampa: hoparlörde "pat" sesi olmasın */
    size_t n = k * (size_t)N;
    int r = c->sample_rate / 200;
    if (r > N)
        r = N;
    for (int i = 0; i < r; i++) {
        float g = (float)(0.5 - 0.5 * cos(M_PI * i / r));
        out[i] *= g;
        out[n - 1 - i] *= g;
    }
    return n;
}

float *mod_frame(const am_config *c, const am_frame *f, size_t *nsamples)
{
    uint8_t bytes[AM_FRAME_MAX_CODED];
    size_t nb = frame_encode(f, bytes);
    float *out = malloc(sizeof(float) * mod_burst_len(c, nb));
    if (!out)
        return NULL;
    *nsamples = mod_burst(c, bytes, nb, out);
    return out;
}

double mod_frame_duration(const am_config *c, int payload_len, int fec)
{
    size_t nb = AM_HDR_CODED + frame_body_coded_len(payload_len, fec);
    return (double)burst_symbols(c, nb) / c->baud;
}

/* ------------------------------------------------------------------ */
/* Goertzel ton dedektörü                                             */
/* ------------------------------------------------------------------ */

void detector_init(am_detector *d, const am_config *c)
{
    d->m = c->m;
    for (int t = 0; t < c->m; t++)
        d->coef[t] = 2.0 * cos(2.0 * M_PI * am_tone_freq(c, t) / c->sample_rate);
}

int detector_run(const am_detector *d, const float *x, int n, double *e)
{
    double s1[AM_MAX_TONES] = {0}, s2[AM_MAX_TONES] = {0};
    for (int i = 0; i < n; i++) {
        double v = x[i];
        for (int t = 0; t < d->m; t++) {
            double s0 = v + d->coef[t] * s1[t] - s2[t];
            s2[t] = s1[t];
            s1[t] = s0;
        }
    }
    int best = 0;
    for (int t = 0; t < d->m; t++) {
        e[t] = s1[t] * s1[t] + s2[t] * s2[t] - d->coef[t] * s1[t] * s2[t];
        if (e[t] > e[best])
            best = t;
    }
    return best;
}

/* ------------------------------------------------------------------ */
/* Akışlı demodülatör                                                 */
/* ------------------------------------------------------------------ */

typedef enum { PH_SEARCH, PH_HEADER, PH_BODY } ph_state;

typedef struct {
    ph_state st;
    uint32_t shift;   /* senkron arama kaydırma yazmacı */
    int      nshift;  /* kayda girmiş bit sayısı (<= 32) */
    uint32_t acc;
    int      nacc;
    uint8_t  buf[AM_FRAME_MAX_CODED];
    size_t   have, need;
    am_frame f;
    int      corrected;
    double   snr_acc;
    int      snr_n;
} phase_dec;

struct am_demod {
    am_config      c;
    am_detector    det;
    int            N, G, bps, P, step;
    float         *ring; /* 2N uzunluğunda çift yazımlı halka tampon */
    int            pos;
    uint64_t       t;
    phase_dec      ph[AM_MAX_PHASES];
    am_frame_fn    fn;
    void          *user;
    am_demod_stats st;
};

static void phase_clear(phase_dec *q)
{
    q->st = PH_SEARCH;
    q->shift = 0;
    q->nshift = 0;
    q->acc = 0;
    q->nacc = 0;
    q->have = q->need = 0;
    q->corrected = 0;
    q->snr_acc = 0;
    q->snr_n = 0;
}

am_demod *demod_new(const am_config *c, am_frame_fn fn, void *user)
{
    am_demod *d = calloc(1, sizeof *d);
    if (!d)
        return NULL;
    d->c = *c;
    d->N = am_samples_per_symbol(c);
    d->G = (int)(c->guard * d->N);
    d->bps = am_bits_per_symbol(c);
    d->P = am_effective_phases(c);
    d->step = d->N / d->P;
    d->ring = calloc(2 * (size_t)d->N, sizeof(float));
    if (!d->ring) {
        free(d);
        return NULL;
    }
    detector_init(&d->det, c);
    d->fn = fn;
    d->user = user;
    demod_reset(d);
    return d;
}

void demod_free(am_demod *d)
{
    if (!d)
        return;
    free(d->ring);
    free(d);
}

void demod_reset(am_demod *d)
{
    for (int p = 0; p < d->P; p++)
        phase_clear(&d->ph[p]);
}

const am_demod_stats *demod_stats(const am_demod *d) { return &d->st; }

/* Toplanan baytlar tamamlandığında çağrılır. Çerçeve teslim edildiyse 1 döner. */
static int phase_complete(am_demod *d, int p)
{
    phase_dec *q = &d->ph[p];
    if (q->st == PH_HEADER) {
        if (frame_decode_header(q->buf, &q->f, &q->corrected) != 0) {
            d->st.header_fail++;
            phase_clear(q);
            return 0;
        }
        q->st = PH_BODY;
        q->have = 0;
        q->need = frame_body_coded_len(q->f.len, q->f.flags & AM_FF_FEC);
        return 0;
    }
    if (frame_decode_body(q->buf, &q->f, &q->corrected) != 0) {
        d->st.crc_fail++;
        phase_clear(q);
        return 0;
    }
    am_rxinfo info = {
        .corrected = q->corrected,
        .snr_db = q->snr_n ? q->snr_acc / q->snr_n : 0.0,
        .phase = p,
        .end_sample = d->t,
    };
    am_frame f = q->f;
    d->st.frames++;
    demod_reset(d); /* diğer fazlar aynı çerçeveyi tekrar teslim etmesin */
    if (d->fn)
        d->fn(&f, &info, d->user);
    return 1;
}

static void phase_feed(am_demod *d, int p, int sym, const double *e)
{
    phase_dec *q = &d->ph[p];

    if (q->st != PH_SEARCH) {
        double others = 0;
        for (int t = 0; t < d->c.m; t++)
            if (t != sym)
                others += e[t];
        others /= (d->c.m - 1);
        q->snr_acc += 10.0 * log10((e[sym] + 1e-12) / (others + 1e-12));
        q->snr_n++;
    }

    for (int b = d->bps - 1; b >= 0; b--) {
        int bit = (sym >> b) & 1;
        if (q->st == PH_SEARCH) {
            q->shift = q->shift << 1 | (uint32_t)bit;
            if (q->nshift < AM_SYNC_BITS)
                q->nshift++;
            /* senkron yalnızca sembol sınırında aranır */
            if (b == 0 && q->nshift == AM_SYNC_BITS
                && __builtin_popcount(q->shift ^ AM_SYNC_WORD) <= AM_SYNC_MAX_ERR) {
                d->st.syncs++;
                q->st = PH_HEADER;
                q->have = 0;
                q->need = AM_HDR_CODED;
                q->acc = 0;
                q->nacc = 0;
                q->corrected = 0;
                q->snr_acc = 0;
                q->snr_n = 0;
            }
            continue;
        }
        q->acc = q->acc << 1 | (uint32_t)bit;
        if (++q->nacc == 8) {
            q->buf[q->have++] = (uint8_t)q->acc;
            q->acc = 0;
            q->nacc = 0;
            if (q->have == q->need && phase_complete(d, p))
                return;
        }
    }
}

void demod_push(am_demod *d, const float *x, size_t n)
{
    double e[AM_MAX_TONES];
    for (size_t i = 0; i < n; i++) {
        d->ring[d->pos] = x[i];
        d->ring[d->pos + d->N] = x[i];
        if (++d->pos == d->N)
            d->pos = 0;
        d->t++;
        if (d->t >= (uint64_t)d->N && d->t % (uint64_t)d->step == 0) {
            int p = (int)((d->t / (uint64_t)d->step) % (uint64_t)d->P);
            /* ring[pos .. pos+N-1]: son N örnek, kronolojik sırada */
            int sym = detector_run(&d->det, d->ring + d->pos + d->G, d->N - d->G, e);
            phase_feed(d, p, sym, e);
        }
    }
}
