/* wav.c - RIFF/WAVE dosya desteği (dış kaynaklı dosyalar için sınır denetimli) */
#include "wav.h"

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void put16(FILE *f, uint16_t v)
{
    fputc(v & 0xFF, f);
    fputc(v >> 8, f);
}

static void put32(FILE *f, uint32_t v)
{
    put16(f, (uint16_t)(v & 0xFFFF));
    put16(f, (uint16_t)(v >> 16));
}

int wav_write(const char *path, const float *x, size_t n, int fs)
{
    FILE *f = fopen(path, "wb");
    if (!f)
        return -1;
    uint32_t data = (uint32_t)(n * 2);
    fwrite("RIFF", 1, 4, f);
    put32(f, 36 + data);
    fwrite("WAVEfmt ", 1, 8, f);
    put32(f, 16);
    put16(f, 1);                  /* PCM   */
    put16(f, 1);                  /* mono  */
    put32(f, (uint32_t)fs);
    put32(f, (uint32_t)fs * 2);   /* bayt/s */
    put16(f, 2);                  /* blok   */
    put16(f, 16);                 /* bit    */
    fwrite("data", 1, 4, f);
    put32(f, data);
    for (size_t i = 0; i < n; i++) {
        float v = x[i];
        if (v > 1.0f) v = 1.0f;
        if (v < -1.0f) v = -1.0f;
        put16(f, (uint16_t)(int16_t)lrintf(v * 32767.0f));
    }
    int bad = ferror(f);
    return (fclose(f) != 0 || bad) ? -1 : 0;
}

static uint32_t rd16(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8; }
static uint32_t rd32(const uint8_t *p) { return rd16(p) | rd16(p + 2) << 16; }

static float sample_at(const uint8_t *p, int fmt, int bits)
{
    if (fmt == 3) {
        float v;
        uint32_t u = rd32(p);
        memcpy(&v, &u, 4);
        return v;
    }
    switch (bits) {
    case 8:  return (p[0] - 128) / 128.0f;
    case 16: return (int16_t)rd16(p) / 32768.0f;
    case 24: {
        int32_t v = (int32_t)(rd16(p) | (uint32_t)p[2] << 16);
        if (v & 0x800000)
            v -= 0x1000000;
        return v / 8388608.0f;
    }
    default: return (int32_t)rd32(p) / 2147483648.0f;
    }
}

float *wav_read(const char *path, size_t *n, int *fs, char *err, size_t errlen)
{
    FILE *f = fopen(path, "rb");
    if (!f) {
        snprintf(err, errlen, "dosya açılamadı: %s", path);
        return NULL;
    }
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (sz < 44 || sz > (1L << 30)) {
        fclose(f);
        snprintf(err, errlen, "geçersiz WAV boyutu");
        return NULL;
    }
    uint8_t *buf = malloc((size_t)sz);
    if (!buf || fread(buf, 1, (size_t)sz, f) != (size_t)sz) {
        fclose(f);
        free(buf);
        snprintf(err, errlen, "dosya okunamadı");
        return NULL;
    }
    fclose(f);

    float *out = NULL;
    if (memcmp(buf, "RIFF", 4) || memcmp(buf + 8, "WAVE", 4)) {
        snprintf(err, errlen, "RIFF/WAVE dosyası değil");
        goto done;
    }

    int fmt = 0, ch = 0, bits = 0, rate = 0;
    const uint8_t *data = NULL;
    size_t data_len = 0;
    size_t off = 12;
    while (off + 8 <= (size_t)sz) {
        const uint8_t *c = buf + off;
        size_t len = rd32(c + 4);
        if (len > (size_t)sz - off - 8)
            len = (size_t)sz - off - 8; /* kesik dosyalara tolerans */
        if (!memcmp(c, "fmt ", 4) && len >= 16) {
            fmt = (int)rd16(c + 8);
            ch = (int)rd16(c + 10);
            rate = (int)rd32(c + 12);
            bits = (int)rd16(c + 22);
            if (fmt == 0xFFFE && len >= 26)
                fmt = (int)rd16(c + 32); /* WAVE_FORMAT_EXTENSIBLE alt biçimi */
        } else if (!memcmp(c, "data", 4)) {
            data = c + 8;
            data_len = len;
        }
        off += 8 + len + (len & 1);
    }

    int ok_fmt = (fmt == 1 && (bits == 8 || bits == 16 || bits == 24 || bits == 32))
              || (fmt == 3 && bits == 32);
    if (!ok_fmt || ch < 1 || ch > 32 || rate <= 0 || !data) {
        snprintf(err, errlen, "desteklenmeyen WAV biçimi (fmt=%d, kanal=%d, bit=%d)", fmt, ch, bits);
        goto done;
    }

    size_t bpf = (size_t)ch * (size_t)(bits / 8);
    size_t frames = data_len / bpf;
    out = malloc(sizeof(float) * (frames ? frames : 1));
    if (!out) {
        snprintf(err, errlen, "bellek yetersiz");
        goto done;
    }
    for (size_t i = 0; i < frames; i++) {
        float acc = 0;
        for (int k = 0; k < ch; k++)
            acc += sample_at(data + i * bpf + (size_t)k * (bits / 8), fmt, bits);
        out[i] = acc / ch;
    }
    *n = frames;
    *fs = rate;

done:
    free(buf);
    return out;
}
