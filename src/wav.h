/* wav.h - basit RIFF/WAVE okuma-yazma */
#ifndef AM_WAV_H
#define AM_WAV_H

#include <stddef.h>

/* 16 bit PCM, mono yazar. Başarıda 0. */
int wav_write(const char *path, const float *x, size_t n, int sample_rate);

/* PCM 8/16/24/32 bit ve 32 bit float okur, kanalları mono'ya indirir.
 * Dönen tampon malloc ile ayrılır; hata durumunda NULL ve err doldurulur. */
float *wav_read(const char *path, size_t *n, int *sample_rate, char *err, size_t errlen);

#endif
