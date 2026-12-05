/*
 * main.c - amodem komut satırı arayüzü
 *
 *   amodem send   -i dosya | -m "metin"    hoparlörden ARQ ile gönder
 *   amodem recv   [-o dizin]               mikrofondan ARQ ile al
 *   amodem listen                          tüm çerçeveleri dinle (hata ayıklama)
 *   amodem encode -i dosya | -m metin -o çıktı.wav
 *   amodem decode -i girdi.wav [-o dizin]
 *   amodem bench  ber|fer|arq|echo [-o sonuç.csv]
 *   amodem devices
 */
#include "amodem.h"
#include "arq.h"
#include "audio.h"
#include "bench.h"
#include "channel.h"
#include "frame.h"
#include "modem.h"
#include "wav.h"

#include <getopt.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

typedef struct {
    am_config   cfg;
    const char *input, *output, *message;
    int         chunk, tries, trials, file_size;
    long        max_bits;
    uint64_t    seed;
    double      esn0;     /* encode: eklenecek gürültü (dB), <= -100 ise yok */
    int         rate_set; /* kullanıcı -r verdi mi */
} options;

static volatile sig_atomic_t g_stop;
static void on_sigint(int s) { (void)s; g_stop = 1; }

static double now_s(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec + ts.tv_nsec * 1e-9;
}

static void usage(void)
{
    puts("amodem " AM_VERSION " - ses dalgalarıyla güvenilir veri aktarımı (M-FSK + Hamming + ARQ)\n"
         "\n"
         "Kullanım: amodem <komut> [seçenekler]\n"
         "\n"
         "Komutlar:\n"
         "  send     -i DOSYA | -m METİN   hoparlörden Durdur-Bekle ARQ ile gönder\n"
         "  recv     [-o DİZİN]            mikrofondan al, ACK gönder, dosyayı kaydet\n"
         "  listen                         çözülen her çerçeveyi yazdır (ACK yok)\n"
         "  encode   -i DOSYA | -m METİN -o ÇIKTI.wav [--esn0 dB]\n"
         "  decode   -i GİRDİ.wav [-o DİZİN]\n"
         "  bench    ber|fer|arq|echo [-o SONUÇ.csv] [--trials N]\n"
         "  devices                        ses aygıtlarını listele\n"
         "\n"
         "Modem seçenekleri (iki tarafta aynı olmalı):\n"
         "  -M, --mfsk N      ton sayısı 2, 4, 16          (varsayılan 4)\n"
         "  -b, --baud N      sembol/saniye                 (varsayılan 100)\n"
         "  -f, --fbase HZ    ilk ton frekansı              (varsayılan 1500)\n"
         "  -s, --spacing HZ  ton aralığı                   (varsayılan 200)\n"
         "  -r, --rate HZ     örnekleme frekansı            (varsayılan 48000)\n"
         "  -p, --preamble N  önsöz sembol sayısı           (varsayılan 24)\n"
         "  -g, --guard X     yankı koruma oranı 0..0.5     (varsayılan 0)\n"
         "  -v, --volume X    genlik 0..1                   (varsayılan 0.6)\n"
         "      --nofec       Hamming(8,4) kodlamayı kapat\n"
         "\n"
         "Aktarım seçenekleri:\n"
         "  -c, --chunk N     çerçeve başına yük baytı      (varsayılan 32)\n"
         "  -t, --tries N     çerçeve başına deneme hakkı   (varsayılan 10)\n"
         "      --trials N    bench tekrar sayısı\n"
         "      --size N      bench arq dosya boyutu (bayt)\n"
         "      --seed N      rastgele tohum");
}

/* ------------------------------------------------------------------ */
/* Yardımcılar                                                        */
/* ------------------------------------------------------------------ */

static uint8_t *load_input(const options *o, size_t *len, const char **name)
{
    if (o->message) {
        *len = strlen(o->message);
        *name = "mesaj.txt";
        uint8_t *p = malloc(*len + 1);
        memcpy(p, o->message, *len + 1);
        return p;
    }
    if (!o->input) {
        fprintf(stderr, "hata: -i DOSYA veya -m METİN gerekli\n");
        return NULL;
    }
    FILE *f = fopen(o->input, "rb");
    if (!f) {
        perror(o->input);
        return NULL;
    }
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (sz < 0 || sz > 16 * 1024 * 1024) {
        fprintf(stderr, "hata: dosya boyutu desteklenmiyor\n");
        fclose(f);
        return NULL;
    }
    uint8_t *p = malloc((size_t)sz + 1);
    if (fread(p, 1, (size_t)sz, f) != (size_t)sz) {
        fprintf(stderr, "hata: dosya okunamadı\n");
        fclose(f);
        free(p);
        return NULL;
    }
    fclose(f);
    *len = (size_t)sz;
    *name = o->input;
    return p;
}

static int is_printable_text(const uint8_t *p, size_t n)
{
    for (size_t i = 0; i < n; i++)
        if (p[i] < 0x20 && p[i] != '\n' && p[i] != '\r' && p[i] != '\t')
            return 0;
    return 1;
}

static int save_received(const arq_receiver *r, const char *dir)
{
    char path[1024];
    snprintf(path, sizeof path, "%s/%s", dir ? dir : ".", r->name);
    FILE *f = fopen(path, "wb");
    if (!f) {
        perror(path);
        return -1;
    }
    fwrite(r->data, 1, r->len, f);
    fclose(f);
    printf("✔ %zu bayt alındı -> %s%s\n", r->len, path,
           r->len == r->expected_size ? "" : "  (UYARI: boyut uyuşmuyor)");
    if (r->len <= 1024 && is_printable_text(r->data, r->len))
        printf("  içerik: \"%.*s\"\n", (int)r->len, (const char *)r->data);
    return 0;
}

static void print_frame(const am_frame *f, const am_rxinfo *info)
{
    printf("  <- %-5s seq=%-3u len=%-3u %s%s  SNR~%.1f dB  FEC düzeltme=%d bit\n",
           frame_type_name(f->type), f->seq, f->len, (f->flags & AM_FF_FEC) ? "FEC " : "",
           (f->flags & AM_FF_LAST) ? "SON" : "", info->snr_db, info->corrected);
}

/* ------------------------------------------------------------------ */
/* Dosya (WAV) modları                                                */
/* ------------------------------------------------------------------ */

static int cmd_encode(options *o)
{
    if (!o->output) {
        fprintf(stderr, "hata: -o ÇIKTI.wav gerekli\n");
        return 1;
    }
    size_t len;
    const char *name;
    uint8_t *data = load_input(o, &len, &name);
    if (!data)
        return 1;

    am_config *c = &o->cfg;
    arq_sender s;
    arq_sender_init(&s, data, len, name, o->chunk, c->fec, 1);
    size_t gap = (size_t)(0.4 * c->sample_rate), cap = gap, n = gap;
    float *x = calloc(cap, sizeof(float));
    int frames = 0;
    const am_frame *f;
    /* ACK beklemeden tüm çerçeveleri arka arkaya diz (tek yönlü yayın) */
    while ((f = arq_sender_current(&s)) != NULL) {
        size_t bn;
        float *b = mod_frame(c, f, &bn);
        if (n + bn + gap > cap) {
            cap = (n + bn + gap) * 2;
            x = realloc(x, cap * sizeof(float));
        }
        memcpy(x + n, b, bn * sizeof(float));
        memset(x + n + bn, 0, gap * sizeof(float));
        n += bn + gap;
        free(b);
        frames++;
        am_frame ack = {.type = AM_FT_ACK, .seq = f->seq};
        arq_sender_on_frame(&s, &ack);
    }
    if (o->esn0 > -100) {
        am_rng r;
        rng_seed(&r, o->seed);
        am_channel ch = {.sigma = channel_sigma(c, o->esn0)};
        channel_apply(&ch, c->sample_rate, x, n, &r);
    }
    int rc = wav_write(o->output, x, n, c->sample_rate);
    if (rc == 0)
        printf("%d çerçeve, %zu bayt -> %s (%.1f s, %d-FSK, %d baud, %.0f bit/s ham)\n", frames,
               len, o->output, (double)n / c->sample_rate, c->m, c->baud, am_bitrate(c));
    else
        fprintf(stderr, "hata: %s yazılamadı\n", o->output);
    free(x);
    free(data);
    return rc ? 1 : 0;
}

typedef struct {
    arq_receiver rx;
    int          frames;
} decode_ctx;

static void on_decoded(const am_frame *f, const am_rxinfo *info, void *user)
{
    decode_ctx *d = user;
    am_frame ack;
    d->frames++;
    print_frame(f, info);
    arq_receiver_on_frame(&d->rx, f, &ack);
}

static int cmd_decode(options *o)
{
    if (!o->input) {
        fprintf(stderr, "hata: -i GİRDİ.wav gerekli\n");
        return 1;
    }
    char err[160];
    size_t n;
    int fs;
    float *x = wav_read(o->input, &n, &fs, err, sizeof err);
    if (!x) {
        fprintf(stderr, "hata: %s\n", err);
        return 1;
    }
    o->cfg.sample_rate = fs;
    if (am_config_check(&o->cfg, err, sizeof err) != 0) {
        fprintf(stderr, "hata: %s\n", err);
        free(x);
        return 1;
    }
    decode_ctx ctx = {0};
    arq_receiver_init(&ctx.rx);
    am_demod *d = demod_new(&o->cfg, on_decoded, &ctx);
    printf("%s: %.1f s, %d Hz\n", o->input, (double)n / fs, fs);
    demod_push(d, x, n);
    const am_demod_stats *st = demod_stats(d);
    printf("%d çerçeve çözüldü (senkron=%llu, başlık hatası=%llu, CRC hatası=%llu)\n", ctx.frames,
           (unsigned long long)st->syncs, (unsigned long long)st->header_fail,
           (unsigned long long)st->crc_fail);
    int rc = 0;
    if (ctx.rx.done)
        rc = save_received(&ctx.rx, o->output) ? 1 : 0;
    else if (ctx.rx.started)
        printf("aktarım eksik: %zu / %u bayt\n", ctx.rx.len, ctx.rx.expected_size);
    demod_free(d);
    arq_receiver_free(&ctx.rx);
    free(x);
    return rc;
}

/* ------------------------------------------------------------------ */
/* Canlı (hoparlör / mikrofon) modlar                                 */
/* ------------------------------------------------------------------ */

#define QMAX 8
typedef struct {
    am_frame  f[QMAX];
    am_rxinfo info[QMAX];
    int       n;
} frame_queue;

static void enqueue(const am_frame *f, const am_rxinfo *info, void *user)
{
    frame_queue *q = user;
    if (q->n < QMAX) {
        q->f[q->n] = *f;
        q->info[q->n] = *info;
        q->n++;
    }
}

/* timeout < 0: sonsuz. 1: çerçeve, 0: zaman aşımı, -1: Ctrl+C */
static int wait_frame(am_audio *a, am_demod *d, frame_queue *q, double timeout, am_frame *f,
                      am_rxinfo *info)
{
    static float buf[4096];
    double t0 = now_s();
    for (;;) {
        if (q->n) {
            *f = q->f[0];
            *info = q->info[0];
            memmove(q->f, q->f + 1, sizeof(am_frame) * (size_t)(q->n - 1));
            memmove(q->info, q->info + 1, sizeof(am_rxinfo) * (size_t)(q->n - 1));
            q->n--;
            return 1;
        }
        if (g_stop)
            return -1;
        size_t n = audio_read(a, buf, sizeof buf / sizeof buf[0]);
        if (n) {
            demod_push(d, buf, n);
            continue;
        }
        if (timeout >= 0 && now_s() - t0 > timeout)
            return 0;
        audio_sleep_ms(10);
    }
}

static void transmit(am_audio *a, am_demod *d, frame_queue *q, const am_config *c, const am_frame *f)
{
    size_t n;
    float *x = mod_frame(c, f, &n);
    audio_play(a, x, n);
    free(x);
    demod_reset(d);
    q->n = 0;
}

static am_audio *open_audio(options *o)
{
    char err[200];
    int fs = o->cfg.sample_rate;
    am_audio *a = audio_open(&fs, err, sizeof err);
    if (!a) {
        fprintf(stderr, "hata: %s\n", err);
        return NULL;
    }
    if (fs != o->cfg.sample_rate) {
        o->cfg.sample_rate = fs;
        if (am_config_check(&o->cfg, err, sizeof err) != 0) {
            fprintf(stderr, "hata (%d Hz): %s\n", fs, err);
            audio_close(a);
            return NULL;
        }
    }
    printf("ses aygıtı hazır: %d Hz, %d-FSK, %d baud, tonlar %.0f-%.0f Hz, FEC %s\n", fs, o->cfg.m,
           o->cfg.baud, am_tone_freq(&o->cfg, 0), am_tone_freq(&o->cfg, o->cfg.m - 1),
           o->cfg.fec ? "açık" : "kapalı");
    return a;
}

static int cmd_send(options *o)
{
    size_t len;
    const char *name;
    uint8_t *data = load_input(o, &len, &name);
    if (!data)
        return 1;
    am_audio *a = open_audio(o);
    if (!a) {
        free(data);
        return 1;
    }
    am_config *c = &o->cfg;
    frame_queue q = {0};
    am_demod *d = demod_new(c, enqueue, &q);
    arq_sender s;
    arq_sender_init(&s, data, len, name, o->chunk, c->fec, o->tries);

    double ack_air = mod_frame_duration(c, 0, c->fec);
    double timeout = AM_TURNAROUND_S + ack_air + AM_ACK_MARGIN_S + 0.5;
    double t0 = now_s();
    unsigned sent = 0;
    const am_frame *f;
    printf("gönderiliyor: %s (%zu bayt, %d bayt/çerçeve)\n", s.name, len, s.chunk);

    while (!g_stop && (f = arq_sender_current(&s)) != NULL) {
        am_frame tx = *f;
        printf("  -> %-5s seq=%-3u len=%-3u %s(deneme %d, %.1f s)\n", frame_type_name(tx.type),
               tx.seq, tx.len, (tx.flags & AM_FF_LAST) ? "SON " : "", s.tries + 1,
               mod_frame_duration(c, tx.len, c->fec));
        fflush(stdout);
        transmit(a, d, &q, c, &tx);
        sent++;

        int acked = 0;
        double deadline = now_s() + timeout;
        while (!acked && !g_stop) {
            double left = deadline - now_s();
            am_frame rx;
            am_rxinfo info;
            if (left <= 0 || wait_frame(a, d, &q, left, &rx, &info) != 1)
                break;
            print_frame(&rx, &info);
            acked = arq_sender_on_frame(&s, &rx);
        }
        if (!acked && !g_stop) {
            printf("  !! ACK gelmedi (zaman aşımı), tekrar gönderilecek\n");
            if (arq_sender_on_timeout(&s) < 0)
                printf("  !! deneme hakkı bitti, aktarım iptal\n");
        } else if (acked) {
            printf("     ilerleme: %zu / %zu bayt\n", s.acked, s.len);
        }
    }
    double dt = now_s() - t0;
    int ok = s.done;
    if (ok)
        printf("✔ aktarım tamam: %zu bayt, %.1f s, net hız %.1f bit/s, %u çerçeve (%u yeniden)\n",
               len, dt, len * 8.0 / dt, sent, s.timeouts);
    demod_free(d);
    audio_close(a);
    free(data);
    return ok ? 0 : 1;
}

static int cmd_recv(options *o, int ack_enabled)
{
    am_audio *a = open_audio(o);
    if (!a)
        return 1;
    am_config *c = &o->cfg;
    frame_queue q = {0};
    am_demod *d = demod_new(c, enqueue, &q);
    arq_receiver r;
    arq_receiver_init(&r);
    printf("dinleniyor... (çıkmak için Ctrl+C)\n");

    double linger_until = -1;
    int saved = 0;
    for (;;) {
        double to = linger_until > 0 ? linger_until - now_s() : -1;
        if (linger_until > 0 && to <= 0)
            break;
        am_frame f, ack;
        am_rxinfo info;
        int w = wait_frame(a, d, &q, to, &f, &info);
        if (w < 0)
            break;
        if (w == 0)
            continue;
        print_frame(&f, &info);
        if (!ack_enabled)
            continue;
        int was_done = r.done;
        if (arq_receiver_on_frame(&r, &f, &ack)) {
            audio_sleep_ms((int)(AM_TURNAROUND_S * 1000));
            printf("  -> ACK   seq=%u\n", ack.seq);
            transmit(a, d, &q, c, &ack);
        }
        if (r.done && !was_done) {
            save_received(&r, o->output);
            saved = 1;
            /* son ACK kaybolursa gönderici tekrar dener: bir süre daha cevap ver */
            linger_until = now_s() + 2.0 * mod_frame_duration(c, o->chunk, c->fec) + 4.0;
            printf("  (son ACK için %.0f s daha dinleniyor)\n", linger_until - now_s());
        }
    }
    if (ack_enabled && !saved && r.started)
        printf("aktarım tamamlanmadı: %zu / %u bayt\n", r.len, r.expected_size);
    demod_free(d);
    arq_receiver_free(&r);
    audio_close(a);
    return 0;
}

/* ------------------------------------------------------------------ */
/* Ölçümler                                                           */
/* ------------------------------------------------------------------ */

static int cmd_bench(options *o, const char *which)
{
    /* Eb/N0 tabanlı sonuçlar örnekleme hızından bağımsızdır; hız için 16 kHz kullan. */
    if (!o->rate_set)
        o->cfg.sample_rate = 16000;
    char err[160];
    if (am_config_check(&o->cfg, err, sizeof err) != 0) {
        fprintf(stderr, "hata: %s\n", err);
        return 1;
    }
    FILE *out = o->output ? fopen(o->output, "w") : stdout;
    if (!out) {
        perror(o->output);
        return 1;
    }
    int rc = 0;
    if (!strcmp(which, "ber"))
        rc = bench_ber(&o->cfg, out, o->max_bits, o->seed);
    else if (!strcmp(which, "fer"))
        rc = bench_fer(&o->cfg, out, o->trials, o->chunk, o->seed);
    else if (!strcmp(which, "arq"))
        rc = bench_arq(&o->cfg, out, o->trials, o->file_size, o->chunk, o->seed);
    else if (!strcmp(which, "echo"))
        rc = bench_echo(&o->cfg, out, o->trials, o->chunk, o->seed);
    else {
        fprintf(stderr, "hata: bilinmeyen deney '%s' (ber, fer, arq, echo)\n", which);
        rc = 1;
    }
    if (out != stdout)
        fclose(out);
    return rc;
}

/* ------------------------------------------------------------------ */

int main(int argc, char **argv)
{
    if (argc < 2 || !strcmp(argv[1], "-h") || !strcmp(argv[1], "--help") || !strcmp(argv[1], "help")) {
        usage();
        return argc < 2;
    }
    const char *cmd = argv[1];
    const char *sub = NULL;
    if (!strcmp(cmd, "bench")) {
        if (argc < 3 || argv[2][0] == '-') {
            fprintf(stderr, "hata: bench ber|fer|arq|echo\n");
            return 1;
        }
        sub = argv[2];
        argv++;
        argc--;
    }

    options o = {0};
    am_config_default(&o.cfg);
    o.chunk = 32;
    o.tries = 10;
    o.trials = 0;
    o.file_size = 256;
    o.max_bits = 400000;
    o.seed = 12345;
    o.esn0 = -1000;

    enum { OPT_NOFEC = 1000, OPT_TRIALS, OPT_SEED, OPT_ESN0, OPT_SIZE, OPT_BITS };
    static const struct option longopts[] = {
        {"input", required_argument, 0, 'i'},    {"output", required_argument, 0, 'o'},
        {"message", required_argument, 0, 'm'},  {"mfsk", required_argument, 0, 'M'},
        {"baud", required_argument, 0, 'b'},     {"fbase", required_argument, 0, 'f'},
        {"spacing", required_argument, 0, 's'},  {"rate", required_argument, 0, 'r'},
        {"preamble", required_argument, 0, 'p'}, {"guard", required_argument, 0, 'g'},
        {"volume", required_argument, 0, 'v'},   {"chunk", required_argument, 0, 'c'},
        {"tries", required_argument, 0, 't'},    {"nofec", no_argument, 0, OPT_NOFEC},
        {"trials", required_argument, 0, OPT_TRIALS}, {"seed", required_argument, 0, OPT_SEED},
        {"esn0", required_argument, 0, OPT_ESN0},     {"size", required_argument, 0, OPT_SIZE},
        {"bits", required_argument, 0, OPT_BITS},     {0, 0, 0, 0}};

    optind = 2;
    int ch;
    while ((ch = getopt_long(argc, argv, "i:o:m:M:b:f:s:r:p:g:v:c:t:", longopts, NULL)) != -1) {
        switch (ch) {
        case 'i': o.input = optarg; break;
        case 'o': o.output = optarg; break;
        case 'm': o.message = optarg; break;
        case 'M': o.cfg.m = atoi(optarg); break;
        case 'b': o.cfg.baud = atoi(optarg); break;
        case 'f': o.cfg.f_base = atof(optarg); break;
        case 's': o.cfg.f_spacing = atof(optarg); break;
        case 'r': o.cfg.sample_rate = atoi(optarg); o.rate_set = 1; break;
        case 'p': o.cfg.preamble = atoi(optarg); break;
        case 'g': o.cfg.guard = atof(optarg); break;
        case 'v': o.cfg.amplitude = atof(optarg); break;
        case 'c': o.chunk = atoi(optarg); break;
        case 't': o.tries = atoi(optarg); break;
        case OPT_NOFEC: o.cfg.fec = 0; break;
        case OPT_TRIALS: o.trials = atoi(optarg); break;
        case OPT_SEED: o.seed = strtoull(optarg, NULL, 10); break;
        case OPT_ESN0: o.esn0 = atof(optarg); break;
        case OPT_SIZE: o.file_size = atoi(optarg); break;
        case OPT_BITS: o.max_bits = atol(optarg); break;
        default: usage(); return 1;
        }
    }
    if (o.chunk < 1 || o.chunk > AM_MAX_PAYLOAD) {
        fprintf(stderr, "hata: --chunk 1..%d olmalı\n", AM_MAX_PAYLOAD);
        return 1;
    }

    char err[160];
    if (strcmp(cmd, "decode") && strcmp(cmd, "devices") && strcmp(cmd, "bench")
        && am_config_check(&o.cfg, err, sizeof err) != 0) {
        fprintf(stderr, "hata: %s\n", err);
        return 1;
    }
    signal(SIGINT, on_sigint);

    if (!strcmp(cmd, "encode")) return cmd_encode(&o);
    if (!strcmp(cmd, "decode")) return cmd_decode(&o);
    if (!strcmp(cmd, "send"))   return cmd_send(&o);
    if (!strcmp(cmd, "recv"))   return cmd_recv(&o, 1);
    if (!strcmp(cmd, "listen")) return cmd_recv(&o, 0);
    if (!strcmp(cmd, "devices")) { audio_list_devices(); return 0; }
    if (!strcmp(cmd, "bench")) {
        if (o.trials <= 0)
            o.trials = !strcmp(sub, "arq") ? 6 : 200;
        return cmd_bench(&o, sub);
    }
    fprintf(stderr, "hata: bilinmeyen komut '%s'\n\n", cmd);
    usage();
    return 1;
}
