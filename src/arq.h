/*
 * arq.h - Durdur-ve-Bekle (Stop-and-Wait) ARQ ile dosya aktarımı.
 *
 * Gönderici ve alıcı, ses donanımından bağımsız durum makineleridir; aynı kod hem
 * canlı (hoparlör/mikrofon) sürücüde hem de kanal simülasyonunda kullanılır.
 *
 *   START(seq=0, yük = boyut[4] + dosya adı)  ->  ACK(0)
 *   DATA (seq=1..)                             ->  ACK(seq)
 *   DATA (seq=k, LAST)                         ->  ACK(k)
 */
#ifndef AM_ARQ_H
#define AM_ARQ_H

#include "frame.h"

#define AM_NAME_MAX 64

typedef struct {
    const uint8_t *data;
    size_t         len;
    size_t         acked;      /* alıcının onayladığı bayt sayısı */
    char           name[AM_NAME_MAX];
    int            chunk;
    int            fec;
    int            max_tries;
    int            tries;      /* mevcut çerçeve için zaman aşımı sayısı */
    int            done, failed;
    am_frame       cur;
    /* istatistik */
    unsigned       timeouts;
} arq_sender;

void            arq_sender_init(arq_sender *s, const uint8_t *data, size_t len, const char *name,
                                int chunk, int fec, int max_tries);
const am_frame *arq_sender_current(const arq_sender *s); /* gönderilecek çerçeve; bitti ise NULL */
int             arq_sender_on_frame(arq_sender *s, const am_frame *rx); /* 1: ACK ile ilerledi */
int             arq_sender_on_timeout(arq_sender *s);                   /* -1: deneme hakkı bitti */

typedef struct {
    int      started, done;
    uint8_t  expect;
    uint32_t expected_size;
    char     name[AM_NAME_MAX];
    uint8_t *data;
    size_t   len, cap;
    unsigned accepted, duplicates;
} arq_receiver;

void arq_receiver_init(arq_receiver *r);
void arq_receiver_free(arq_receiver *r);
/* Gelen çerçeveyi işler; ACK gönderilmesi gerekiyorsa *ack doldurulur ve 1 döner. */
int  arq_receiver_on_frame(arq_receiver *r, const am_frame *in, am_frame *ack);

/* Dosya adını güvenli hale getirir (dizin ayırıcıları ve ".." temizlenir). */
void arq_safe_name(const char *in, char *out, size_t outlen);

#endif
