/* bench.c - kanal simülatörü üzerinde ölçüm deneyleri (CSV çıktısı) */
#include "bench.h"

#include "arq.h"
#include "channel.h"
#include "modem.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

double mfsk_ber_theory(int m, double es)
{
    /* Ps = sum_{k=1}^{M-1} (-1)^{k+1} C(M-1,k) / (k+1) * exp(-k/(k+1) Es/N0) ;  Pb = M/(2(M-1)) Ps */
    double ps = 0.0, binom = 1.0;
    for (int k = 1; k <= m - 1; k++) {
        binom = binom * (m - k) / k;
        ps += ((k & 1) ? 1.0 : -1.0) * binom / (k + 1) * exp(-(double)k / (k + 1) * es);
    }
    return ps * (m / 2.0) / (m - 1);
}

int bench_ber(const am_config *base, FILE *out, long max_bits, uint64_t seed)
{
    static const int ms[] = {2, 4, 16};
    enum { BLOCK = 64 };
    am_rng rng;
    rng_seed(&rng, seed);
    fprintf(out, "m,ebn0_db,ber_sim,ber_theory,bits,errors\n");

    for (size_t mi = 0; mi < sizeof ms / sizeof ms[0]; mi++) {
        am_config c = *base;
        c.m = ms[mi];
        char err[128];
        if (am_config_check(&c, err, sizeof err) != 0) {
            fprintf(stderr, "M=%d atlandı: %s\n", c.m, err);
            continue;
        }
        int N = am_samples_per_symbol(&c), bps = am_bits_per_symbol(&c);
        am_detector det;
        detector_init(&det, &c);
        int syms[BLOCK];
        float *x = malloc(sizeof(float) * (size_t)N * BLOCK);
        double e[AM_MAX_TONES];

        for (int ebn0 = 0; ebn0 <= 16; ebn0++) {
            double esn0 = pow(10.0, ebn0 / 10.0) * bps;
            double sigma = channel_sigma(&c, 10.0 * log10(esn0));
            long bits = 0, errors = 0;
            double phase = 0.0;
            while (errors < 1000 && bits < max_bits) {
                for (int i = 0; i < BLOCK; i++)
                    syms[i] = (int)(rng_u64(&rng) % (uint64_t)c.m);
                mod_symbols(&c, &phase, syms, BLOCK, x);
                for (int i = 0; i < N * BLOCK; i++)
                    x[i] += (float)(sigma * rng_gauss(&rng));
                for (int i = 0; i < BLOCK; i++) {
                    int got = detector_run(&det, x + (size_t)i * N, N, e);
                    errors += __builtin_popcount((unsigned)(got ^ syms[i]));
                }
                bits += (long)BLOCK * bps;
            }
            double th = mfsk_ber_theory(c.m, esn0);
            fprintf(out, "%d,%d,%.6e,%.6e,%ld,%ld\n", c.m, ebn0, (double)errors / bits, th, bits,
                    errors);
            fflush(out);
            fprintf(stderr, "  BER  M=%-2d Eb/N0=%2d dB  benzetim=%.2e  kuram=%.2e\n", c.m, ebn0,
                    (double)errors / bits, th);
            if (errors == 0)
                break; /* ölçülebilir aralığın dışına çıkıldı */
        }
        free(x);
    }
    return 0;
}

/* ---- tek bir çerçeveyi kanaldan geçirip demodüle eden yardımcı ---- */

typedef struct {
    int      got;
    am_frame f;
} catcher;

static void catch_frame(const am_frame *f, const am_rxinfo *info, void *user)
{
    (void)info;
    catcher *c = user;
    if (!c->got) {
        c->got = 1;
        c->f = *f;
    }
}

/* 1: doğru çerçeve, 0: kayıp, -1: yanlış çerçeve kabul edildi (sezilemeyen hata) */
static int sim_burst(am_demod *d, catcher *cc, const am_config *c, const am_channel *ch,
                     const am_frame *f, am_rng *r)
{
    size_t n;
    float *burst = mod_frame(c, f, &n);
    size_t N = (size_t)am_samples_per_symbol(c);
    size_t lead = N + rng_u64(r) % (2 * N), trail = 4 * N, total = lead + n + trail;
    float *x = calloc(total, sizeof(float));
    memcpy(x + lead, burst, n * sizeof(float));
    channel_apply(ch, c->sample_rate, x, total, r);
    cc->got = 0;
    demod_reset(d);
    demod_push(d, x, total);
    free(x);
    free(burst);
    if (!cc->got)
        return 0;
    return frame_equal(&cc->f, f) ? 1 : -1;
}

int bench_fer(const am_config *base, FILE *out, int trials, int payload, uint64_t seed)
{
    static const char *scen[] = {"awgn", "burst"};
    am_rng rng;
    rng_seed(&rng, seed);
    catcher cc;
    fprintf(out, "scenario,esn0_db,fec,trials,fer,undetected,airtime_s,goodput_bps\n");

    for (int s = 0; s < 2; s++) {
        for (int fec = 0; fec <= 1; fec++) {
            am_config c = *base;
            c.fec = fec;
            am_demod *d = demod_new(&c, catch_frame, &cc);
            double air = mod_frame_duration(&c, payload, fec);
            for (int esn0 = 2; esn0 <= 18; esn0++) {
                am_channel ch = {0};
                ch.sigma = channel_sigma(&c, esn0);
                if (s == 1) { /* el çırpma / kapı çarpması benzeri kısa darbeler */
                    ch.burst_rate = 0.5;
                    ch.burst_len = 0.03;
                    ch.burst_sigma = 2.0 * c.amplitude;
                }
                int lost = 0, wrong = 0;
                for (int t = 0; t < trials; t++) {
                    am_frame f = {.type = AM_FT_DATA, .flags = fec ? AM_FF_FEC : 0,
                                  .seq = (uint8_t)t, .len = (uint8_t)payload};
                    for (int i = 0; i < payload; i++)
                        f.payload[i] = (uint8_t)rng_u64(&rng);
                    int res = sim_burst(d, &cc, &c, &ch, &f, &rng);
                    lost += res != 1;
                    wrong += res == -1;
                }
                double fer = (double)lost / trials;
                fprintf(out, "%s,%d,%d,%d,%.4f,%d,%.3f,%.2f\n", scen[s], esn0, fec, trials, fer,
                        wrong, air, payload * 8 * (1.0 - fer) / air);
                fflush(out);
                fprintf(stderr, "  FER  %-5s FEC=%d Es/N0=%2d dB  FER=%.3f\n", scen[s], fec, esn0,
                        fer);
            }
            demod_free(d);
        }
    }
    return 0;
}

/* Benzetilmiş zaman ekseninde tam bir dosya aktarımı. Başarıda 1. */
static int sim_transfer(const am_config *c, const am_channel *ch, int size, int chunk, am_rng *r,
                        am_demod *d, catcher *cc, double *time_s, unsigned *frames_tx)
{
    uint8_t *data = malloc((size_t)size + 1);
    for (int i = 0; i < size; i++)
        data[i] = (uint8_t)rng_u64(r);

    arq_sender snd;
    arq_receiver rcv;
    arq_sender_init(&snd, data, (size_t)size, "deney.bin", chunk, c->fec, 30);
    arq_receiver_init(&rcv);

    double ack_air = mod_frame_duration(c, 0, c->fec);
    double timeout = AM_TURNAROUND_S + ack_air + AM_ACK_MARGIN_S;
    double t = 0.0;
    const am_frame *f;
    while ((f = arq_sender_current(&snd)) != NULL) {
        am_frame tx = *f;
        (*frames_tx)++;
        t += mod_frame_duration(c, tx.len, c->fec);
        double t_sent = t;
        int acked = 0;
        sim_burst(d, cc, c, ch, &tx, r);
        am_frame ack;
        if (cc->got && arq_receiver_on_frame(&rcv, &cc->f, &ack)) {
            t += AM_TURNAROUND_S + ack_air;
            sim_burst(d, cc, c, ch, &ack, r);
            if (cc->got)
                acked = arq_sender_on_frame(&snd, &cc->f);
        }
        if (acked) {
            t += AM_TURNAROUND_S;
        } else {
            t = t_sent + timeout;
            if (arq_sender_on_timeout(&snd) < 0)
                break;
        }
    }
    int ok = snd.done && rcv.done && rcv.len == (size_t)size && !memcmp(rcv.data, data, size);
    *time_s = t;
    arq_receiver_free(&rcv);
    free(data);
    return ok;
}

int bench_arq(const am_config *base, FILE *out, int trials, int size, int chunk, uint64_t seed)
{
    am_rng rng;
    rng_seed(&rng, seed);
    catcher cc;
    fprintf(out, "esn0_db,fec,trials,success_rate,mean_time_s,goodput_bps,frames_per_transfer\n");
    for (int fec = 0; fec <= 1; fec++) {
        am_config c = *base;
        c.fec = fec;
        am_demod *d = demod_new(&c, catch_frame, &cc);
        for (int esn0 = 4; esn0 <= 18; esn0++) {
            am_channel ch = {0};
            ch.sigma = channel_sigma(&c, esn0);
            int ok = 0;
            double tsum = 0.0;
            unsigned frames = 0;
            for (int k = 0; k < trials; k++) {
                double ts;
                ok += sim_transfer(&c, &ch, size, chunk, &rng, d, &cc, &ts, &frames);
                tsum += ts;
            }
            double mean_t = tsum / trials;
            double goodput = ok ? (double)ok * size * 8 / tsum : 0.0;
            fprintf(out, "%d,%d,%d,%.3f,%.2f,%.2f,%.2f\n", esn0, fec, trials, (double)ok / trials,
                    mean_t, goodput, (double)frames / trials);
            fflush(out);
            fprintf(stderr, "  ARQ  FEC=%d Es/N0=%2d dB  başarı=%3.0f%%  süre=%6.1f s  net=%6.1f bit/s\n",
                    fec, esn0, 100.0 * ok / trials, mean_t, goodput);
        }
        demod_free(d);
    }
    return 0;
}

int bench_echo(const am_config *base, FILE *out, int trials, int payload, uint64_t seed)
{
    static const double guards[] = {0.0, 0.25};
    const double esn0_db = 14.0, g = 0.7;
    am_rng rng;
    rng_seed(&rng, seed);
    catcher cc;
    fprintf(out, "guard,delay_ms,echo_gain,esn0_db,trials,fer,min_tone_gain_db\n");

    for (size_t gi = 0; gi < sizeof guards / sizeof guards[0]; gi++) {
        am_config c = *base;
        c.fec = 1;
        c.guard = guards[gi];
        am_demod *d = demod_new(&c, catch_frame, &cc);
        for (int step = 0; step <= 20; step++) {
            double delay = step * 0.5e-3;
            am_channel ch = {0};
            ch.sigma = channel_sigma(&c, esn0_db);
            ch.echo_gain = g;
            ch.echo_delay = delay;
            /* yankının oluşturduğu tarak süzgecinde en çok zayıflayan tonun kazancı:
               |1 + g e^{-j 2 pi f d}| */
            double min_gain = 1e9;
            for (int t = 0; t < c.m; t++) {
                double a = sqrt(1 + g * g + 2 * g * cos(2 * M_PI * am_tone_freq(&c, t) * delay));
                if (a < min_gain)
                    min_gain = a;
            }
            int lost = 0;
            for (int t = 0; t < trials; t++) {
                am_frame f = {.type = AM_FT_DATA, .flags = AM_FF_FEC, .seq = (uint8_t)t,
                              .len = (uint8_t)payload};
                for (int i = 0; i < payload; i++)
                    f.payload[i] = (uint8_t)rng_u64(&rng);
                lost += sim_burst(d, &cc, &c, &ch, &f, &rng) != 1;
            }
            fprintf(out, "%.2f,%.1f,%.1f,%.0f,%d,%.4f,%.2f\n", c.guard, delay * 1e3, g, esn0_db,
                    trials, (double)lost / trials, 20 * log10(min_gain));
            fflush(out);
            fprintf(stderr, "  ECHO guard=%.2f gecikme=%4.1f ms  en zayıf ton=%6.1f dB  FER=%.3f\n",
                    c.guard, delay * 1e3, 20 * log10(min_gain), (double)lost / trials);
        }
        demod_free(d);
    }
    return 0;
}
