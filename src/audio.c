/* audio.c - PortAudio sürücüsü. AM_NO_AUDIO tanımlıysa ses desteği olmadan derlenir. */
#include "audio.h"

#include <stdio.h>

#ifdef AM_NO_AUDIO

#include <time.h>

am_audio *audio_open(int *sample_rate, char *err, size_t errlen)
{
    (void)sample_rate;
    snprintf(err, errlen, "program ses desteği olmadan derlendi (NOAUDIO=1)");
    return NULL;
}
void   audio_close(am_audio *a) { (void)a; }
size_t audio_read(am_audio *a, float *dst, size_t max) { (void)a; (void)dst; (void)max; return 0; }
int    audio_play(am_audio *a, const float *x, size_t n) { (void)a; (void)x; (void)n; return -1; }
void   audio_sleep_ms(int ms)
{
    struct timespec ts = {ms / 1000, (long)(ms % 1000) * 1000000L};
    nanosleep(&ts, NULL);
}
void audio_list_devices(void) { puts("ses desteği yok (NOAUDIO=1)"); }

#else

#include <portaudio.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdlib.h>

#define RB_SIZE (1u << 21) /* ~43 s @ 48 kHz yakalama tamponu */
#define ECHO_TAIL_S 0.15   /* çalmadan sonra mikrofonun susturulduğu süre */

struct am_audio {
    PaStream        *stream;
    int              fs;
    float           *rb;          /* tek üretici / tek tüketici halka tampon */
    _Atomic size_t   rb_w, rb_r;
    const float     *tx;
    _Atomic size_t   tx_len, tx_pos;
    _Atomic uint64_t clock;       /* geri çağırmanın işlediği örnek sayısı */
    _Atomic uint64_t mute_until;  /* bu örneğe kadar yakalama yok sayılır  */
};

static int callback(const void *in, void *out, unsigned long frames,
                    const PaStreamCallbackTimeInfo *ti, PaStreamCallbackFlags fl, void *user)
{
    (void)ti;
    (void)fl;
    am_audio *a = user;
    float *o = out;
    const float *i = in;

    size_t len = atomic_load(&a->tx_len);
    size_t pos = atomic_load(&a->tx_pos);
    for (unsigned long k = 0; k < frames; k++)
        o[k] = (pos < len) ? a->tx[pos++] : 0.0f;
    if (len)
        atomic_store(&a->tx_pos, pos);

    uint64_t clk = atomic_load(&a->clock);
    uint64_t mute = atomic_load(&a->mute_until);
    size_t w = atomic_load(&a->rb_w), r = atomic_load(&a->rb_r);
    for (unsigned long k = 0; k < frames; k++) {
        if (clk + k < mute || w - r >= RB_SIZE)
            continue;
        a->rb[w & (RB_SIZE - 1)] = i ? i[k] : 0.0f;
        w++;
    }
    atomic_store(&a->rb_w, w);
    atomic_store(&a->clock, clk + frames);
    return paContinue;
}

am_audio *audio_open(int *sample_rate, char *err, size_t errlen)
{
    PaError e = Pa_Initialize();
    if (e != paNoError) {
        snprintf(err, errlen, "PortAudio başlatılamadı: %s", Pa_GetErrorText(e));
        return NULL;
    }
    am_audio *a = calloc(1, sizeof *a);
    if (!a || !(a->rb = malloc(sizeof(float) * RB_SIZE))) {
        free(a);
        Pa_Terminate();
        snprintf(err, errlen, "bellek yetersiz");
        return NULL;
    }
    const int rates[2] = {*sample_rate, 44100};
    for (int k = 0; k < 2; k++) {
        e = Pa_OpenDefaultStream(&a->stream, 1, 1, paFloat32, rates[k],
                                 paFramesPerBufferUnspecified, callback, a);
        if (e == paNoError) {
            a->fs = rates[k];
            break;
        }
    }
    if (e == paNoError)
        e = Pa_StartStream(a->stream);
    if (e != paNoError) {
        snprintf(err, errlen, "ses aygıtı açılamadı: %s", Pa_GetErrorText(e));
        if (a->stream)
            Pa_CloseStream(a->stream);
        free(a->rb);
        free(a);
        Pa_Terminate();
        return NULL;
    }
    *sample_rate = a->fs;
    return a;
}

void audio_close(am_audio *a)
{
    if (!a)
        return;
    Pa_StopStream(a->stream);
    Pa_CloseStream(a->stream);
    Pa_Terminate();
    free(a->rb);
    free(a);
}

size_t audio_read(am_audio *a, float *dst, size_t max)
{
    size_t w = atomic_load(&a->rb_w), r = atomic_load(&a->rb_r);
    size_t n = w - r;
    if (n > max)
        n = max;
    for (size_t k = 0; k < n; k++)
        dst[k] = a->rb[(r + k) & (RB_SIZE - 1)];
    atomic_store(&a->rb_r, r + n);
    return n;
}

int audio_play(am_audio *a, const float *x, size_t n)
{
    atomic_store(&a->mute_until, UINT64_MAX);
    a->tx = x;
    atomic_store(&a->tx_pos, 0);
    atomic_store(&a->tx_len, n);
    while (atomic_load(&a->tx_pos) < n)
        Pa_Sleep(5);
    const PaStreamInfo *si = Pa_GetStreamInfo(a->stream);
    if (si)
        Pa_Sleep((long)(si->outputLatency * 1000.0) + 5); /* DAC'deki son örnekler */
    atomic_store(&a->tx_len, 0);
    atomic_store(&a->mute_until, atomic_load(&a->clock) + (uint64_t)(ECHO_TAIL_S * a->fs));
    /* susturma öncesinde yakalanmış eski örnekleri at */
    atomic_store(&a->rb_r, atomic_load(&a->rb_w));
    return 0;
}

void audio_sleep_ms(int ms) { Pa_Sleep(ms); }

void audio_list_devices(void)
{
    if (Pa_Initialize() != paNoError) {
        puts("PortAudio başlatılamadı");
        return;
    }
    int n = Pa_GetDeviceCount();
    PaDeviceIndex din = Pa_GetDefaultInputDevice(), dout = Pa_GetDefaultOutputDevice();
    for (int i = 0; i < n; i++) {
        const PaDeviceInfo *d = Pa_GetDeviceInfo(i);
        printf("%c%c [%d] %-40s giriş:%d çıkış:%d  %.0f Hz\n", i == din ? 'I' : ' ',
               i == dout ? 'O' : ' ', i, d->name, d->maxInputChannels, d->maxOutputChannels,
               d->defaultSampleRate);
    }
    puts("(I = varsayılan giriş, O = varsayılan çıkış)");
    Pa_Terminate();
}

#endif
