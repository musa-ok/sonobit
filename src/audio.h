/* audio.h - PortAudio üzerinden yarı çift yönlü (half-duplex) hoparlör/mikrofon erişimi */
#ifndef AM_AUDIO_H
#define AM_AUDIO_H

#include <stddef.h>

typedef struct am_audio am_audio;

/* Varsayılan giriş/çıkış aygıtlarını açar. *sample_rate desteklenmezse 44100 denenir
 * ve gerçek değer *sample_rate'e yazılır. */
am_audio *audio_open(int *sample_rate, char *err, size_t errlen);
void      audio_close(am_audio *a);

/* Yakalanan örnekleri bloklamadan okur; okunan örnek sayısını döndürür. */
size_t audio_read(am_audio *a, float *dst, size_t max);

/* Örnekleri çalar ve bitene kadar bekler. Çalma süresince ve ardından kısa bir
 * "yankı kuyruğu" boyunca mikrofon susturulur (kendi sesimizi çözmeyelim). */
int audio_play(am_audio *a, const float *x, size_t n);

void audio_sleep_ms(int ms);
void audio_list_devices(void);

#endif
