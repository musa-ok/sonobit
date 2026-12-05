/* test_amodem.c - birim ve uçtan uca testler */
#include "../src/amodem.h"
#include "../src/arq.h"
#include "../src/bench.h"
#include "../src/channel.h"
#include "../src/crc.h"
#include "../src/fec.h"
#include "../src/frame.h"
#include "../src/modem.h"
#include "../src/wav.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int g_fail, g_pass;

#define CHECK(cond)                                                                    \
    do {                                                                               \
        if (cond) {                                                                    \
            g_pass++;                                                                  \
        } else {                                                                       \
            g_fail++;                                                                  \
            fprintf(stderr, "  BAŞARISIZ %s:%d: %s\n", __FILE__, __LINE__, #cond);     \
        }                                                                              \
    } while (0)

static void test_crc(void)
{
    const uint8_t v[] = "123456789";
    CHECK(crc32(v, 9) == 0xCBF43926u); /* standart kontrol değerleri */
    CHECK(crc8(v, 9) == 0xF4);
    CHECK(crc32_update(crc32_update(0, v, 4), v + 4, 5) == crc32(v, 9));
}

static void test_hamming(void)
{
    int ok = 1;
    for (int n = 0; n < 16; n++) {
        uint8_t cw = hamming84_encode((uint8_t)n), out;
        ok &= hamming84_decode(cw, &out) == 0 && out == n;
        for (int i = 0; i < 8; i++) { /* her tek bit hatası düzeltilmeli */
            ok &= hamming84_decode(cw ^ (1 << i), &out) == 1 && out == n;
            for (int j = i + 1; j < 8; j++) /* her çift bit hatası sezilmeli */
                ok &= hamming84_decode(cw ^ (1 << i) ^ (1 << j), &out) == -1;
        }
    }
    CHECK(ok);

    /* minimum uzaklık 4 */
    int dmin = 8;
    for (int a = 0; a < 16; a++)
        for (int b = a + 1; b < 16; b++) {
            int d = __builtin_popcount(hamming84_encode((uint8_t)a) ^ hamming84_encode((uint8_t)b));
            if (d < dmin)
                dmin = d;
        }
    CHECK(dmin == 4);
}

static void test_interleave(void)
{
    uint8_t a[8] = {1, 2, 3, 4, 250, 6, 7, 128}, b[8];
    memcpy(b, a, 8);
    interleave8(b);
    CHECK(memcmp(a, b, 8) != 0);
    interleave8(b);
    CHECK(memcmp(a, b, 8) == 0);

    /* 8 bitlik bir hata patlaması serpiştirme sonrası tamamen düzeltilmeli */
    uint8_t data[4] = {0xDE, 0xAD, 0xBE, 0xEF}, coded[8], out[4];
    fec_encode(data, 4, coded);
    interleave8(coded);
    coded[3] ^= 0x0F;
    coded[4] ^= 0xF0;
    interleave8(coded);
    int corr = 0;
    CHECK(fec_decode(coded, 8, out, &corr) == 0);
    CHECK(memcmp(out, data, 4) == 0 && corr == 8);
}

static void test_frame(void)
{
    for (int fec = 0; fec <= 1; fec++)
        for (int len = 0; len <= AM_MAX_PAYLOAD; len += 17) {
            am_frame f = {.type = AM_FT_DATA, .flags = fec ? AM_FF_FEC : 0, .seq = 7,
                          .len = (uint8_t)len};
            for (int i = 0; i < len; i++)
                f.payload[i] = (uint8_t)(i * 31 + 5);
            uint8_t buf[AM_FRAME_MAX_CODED];
            size_t n = frame_encode(&f, buf);
            CHECK(n == AM_HDR_CODED + frame_body_coded_len(len, fec));
            am_frame g;
            int corr = 0;
            CHECK(frame_decode_header(buf, &g, &corr) == 0);
            CHECK(frame_decode_body(buf + AM_HDR_CODED, &g, &corr) == 0);
            CHECK(frame_equal(&f, &g));
            /* yükte bir bit bozulursa: FEC varsa düzelir, yoksa CRC yakalar */
            if (len > 0) {
                buf[AM_HDR_CODED + 1] ^= 0x10;
                CHECK(frame_decode_header(buf, &g, &corr) == 0);
                CHECK((frame_decode_body(buf + AM_HDR_CODED, &g, &corr) == 0) == fec);
            }
        }
}

typedef struct {
    am_frame f[8];
    int      n;
} sink;

static void collect(const am_frame *f, const am_rxinfo *info, void *user)
{
    (void)info;
    sink *s = user;
    if (s->n < 8)
        s->f[s->n++] = *f;
}

/* Birden çok çerçeveyi gürültülü kanaldan geçirip çözer. */
static int loopback(am_config c, double esn0, int nframes, int payload, uint64_t seed)
{
    am_rng r;
    rng_seed(&r, seed);
    int N = am_samples_per_symbol(&c);
    am_frame tx[8];
    size_t cap = 0, n = 0;
    float *x = NULL;
    for (int k = 0; k < nframes; k++) {
        am_frame *f = &tx[k];
        *f = (am_frame){.type = AM_FT_DATA, .flags = c.fec ? AM_FF_FEC : 0, .seq = (uint8_t)k,
                        .len = (uint8_t)payload};
        for (int i = 0; i < payload; i++)
            f->payload[i] = (uint8_t)rng_u64(&r);
        size_t bn;
        float *b = mod_frame(&c, f, &bn);
        size_t lead = (size_t)N + rng_u64(&r) % (size_t)(3 * N);
        cap = n + lead + bn + 4 * (size_t)N;
        x = realloc(x, cap * sizeof(float));
        memset(x + n, 0, lead * sizeof(float));
        memcpy(x + n + lead, b, bn * sizeof(float));
        memset(x + n + lead + bn, 0, 4 * (size_t)N * sizeof(float));
        n = cap;
        free(b);
    }
    am_channel ch = {.sigma = esn0 > 90 ? 0 : channel_sigma(&c, esn0)};
    channel_apply(&ch, c.sample_rate, x, n, &r);

    sink s = {0};
    am_demod *d = demod_new(&c, collect, &s);
    /* gerçek zamanlı akışı taklit etmek için düzensiz parçalar halinde besle */
    for (size_t i = 0; i < n;) {
        size_t k = 1 + rng_u64(&r) % 3000;
        if (k > n - i)
            k = n - i;
        demod_push(d, x + i, k);
        i += k;
    }
    demod_free(d);
    free(x);

    int good = 0;
    for (int k = 0; k < s.n && k < nframes; k++)
        good += frame_equal(&s.f[k], &tx[k]);
    return s.n == nframes ? good : -1;
}

static void test_modem(void)
{
    am_config c;
    am_config_default(&c);
    char err[128];
    CHECK(am_config_check(&c, err, sizeof err) == 0);

    CHECK(loopback(c, 99, 3, 32, 1) == 3); /* gürültüsüz, 4-FSK */
    CHECK(loopback(c, 14, 3, 32, 2) == 3); /* Es/N0 = 14 dB */
    c.m = 2;
    CHECK(loopback(c, 12, 2, 20, 3) == 2);
    c.m = 16;
    CHECK(loopback(c, 16, 2, 64, 4) == 2);
    c.m = 4;
    c.fec = 0;
    CHECK(loopback(c, 99, 2, 255, 5) == 2);
    c.fec = 1;
    c.sample_rate = 44100; /* farklı ses kartı hızları: N = 441, 8 faz -> 7 faz */
    CHECK(am_effective_phases(&c) == 7);
    CHECK(am_config_check(&c, err, sizeof err) == 0);
    CHECK(loopback(c, 99, 2, 16, 6) == 2);
    c.sample_rate = 48000;
    c.phases = 8;
    c.guard = 0.25;
    CHECK(loopback(c, 99, 2, 16, 7) == 2);

    c.m = 3;
    CHECK(am_config_check(&c, err, sizeof err) != 0);
}

static void test_theory(void)
{
    /* uyumsuz BFSK: Pb = 0.5 exp(-Eb / 2N0) */
    double es = pow(10.0, 0.8);
    CHECK(fabs(mfsk_ber_theory(2, es) - 0.5 * exp(-es / 2)) < 1e-12);
}

static void test_arq(void)
{
    /* hatasız kanal: göndericinin her çerçevesi alıcıya, alıcının her ACK'i göndericiye */
    uint8_t data[300];
    for (int i = 0; i < 300; i++)
        data[i] = (uint8_t)(i ^ 0x5A);
    arq_sender s;
    arq_receiver r;
    arq_sender_init(&s, data, sizeof data, "../../etc/passwd", 64, 1, 5);
    arq_receiver_init(&r);
    CHECK(!strcmp(s.name, "passwd"));
    const am_frame *f;
    int rounds = 0, drop = 0;
    while ((f = arq_sender_current(&s)) != NULL && rounds < 100) {
        am_frame ack;
        rounds++;
        int got_ack = arq_receiver_on_frame(&r, f, &ack);
        if (got_ack && (++drop % 3 == 0)) { /* her 3 ACK'ten biri kaybolsun */
            arq_sender_on_timeout(&s);
            continue;
        }
        if (got_ack)
            arq_sender_on_frame(&s, &ack);
    }
    CHECK(s.done && r.done);
    CHECK(r.len == sizeof data && memcmp(r.data, data, sizeof data) == 0);
    CHECK(r.duplicates > 0);
    CHECK(!strcmp(r.name, "passwd"));
    arq_receiver_free(&r);

    char out[64];
    arq_safe_name("..", out, sizeof out);
    CHECK(!strcmp(out, "veri.bin"));
    arq_safe_name(".gizli", out, sizeof out);
    CHECK(out[0] != '.');
}

static void test_wav(void)
{
    float x[1000], *y;
    for (int i = 0; i < 1000; i++)
        x[i] = (float)sin(i * 0.05) * 0.5f;
    const char *path = "build/test.wav";
    CHECK(wav_write(path, x, 1000, 48000) == 0);
    size_t n = 0;
    int fs = 0;
    char err[128];
    y = wav_read(path, &n, &fs, err, sizeof err);
    CHECK(y && n == 1000 && fs == 48000);
    double maxe = 0;
    for (size_t i = 0; y && i < n; i++)
        maxe = fmax(maxe, fabs(x[i] - y[i]));
    CHECK(maxe < 1e-4);
    free(y);
    remove(path);
}

int main(void)
{
    test_crc();
    test_hamming();
    test_interleave();
    test_frame();
    test_theory();
    test_arq();
    test_wav();
    test_modem();
    printf("%d test geçti, %d başarısız\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
