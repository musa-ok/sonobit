/* arq.c - Durdur-ve-Bekle ARQ durum makineleri */
#include "arq.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ---------------- Gönderici ---------------- */

static void build_start(arq_sender *s)
{
    am_frame *f = &s->cur;
    memset(f, 0, sizeof *f);
    f->type = AM_FT_START;
    f->seq = 0;
    f->flags = (uint8_t)((s->fec ? AM_FF_FEC : 0) | (s->len == 0 ? AM_FF_LAST : 0));
    uint32_t sz = (uint32_t)s->len;
    f->payload[0] = (uint8_t)(sz >> 24);
    f->payload[1] = (uint8_t)(sz >> 16);
    f->payload[2] = (uint8_t)(sz >> 8);
    f->payload[3] = (uint8_t)sz;
    size_t nl = strlen(s->name);
    memcpy(f->payload + 4, s->name, nl);
    f->len = (uint8_t)(4 + nl);
}

static void build_data(arq_sender *s, uint8_t seq)
{
    am_frame *f = &s->cur;
    size_t n = s->len - s->acked;
    if (n > (size_t)s->chunk)
        n = (size_t)s->chunk;
    f->type = AM_FT_DATA;
    f->seq = seq;
    f->len = (uint8_t)n;
    f->flags = (uint8_t)((s->fec ? AM_FF_FEC : 0) | (s->acked + n == s->len ? AM_FF_LAST : 0));
    memcpy(f->payload, s->data + s->acked, n);
}

void arq_sender_init(arq_sender *s, const uint8_t *data, size_t len, const char *name, int chunk,
                     int fec, int max_tries)
{
    memset(s, 0, sizeof *s);
    s->data = data;
    s->len = len;
    s->chunk = chunk < 1 ? 1 : (chunk > AM_MAX_PAYLOAD ? AM_MAX_PAYLOAD : chunk);
    s->fec = fec;
    s->max_tries = max_tries < 1 ? 1 : max_tries;
    arq_safe_name(name ? name : "veri.bin", s->name, sizeof s->name); /* 4 + 63 <= yük sınırı */
    build_start(s);
}

const am_frame *arq_sender_current(const arq_sender *s)
{
    return (s->done || s->failed) ? NULL : &s->cur;
}

int arq_sender_on_frame(arq_sender *s, const am_frame *rx)
{
    if (s->done || s->failed || rx->type != AM_FT_ACK || rx->seq != s->cur.seq)
        return 0;
    s->tries = 0;
    if (s->cur.flags & AM_FF_LAST) {
        if (s->cur.type == AM_FT_DATA)
            s->acked += s->cur.len;
        s->done = 1;
        return 1;
    }
    if (s->cur.type == AM_FT_DATA)
        s->acked += s->cur.len;
    build_data(s, (uint8_t)(s->cur.seq + 1));
    return 1;
}

int arq_sender_on_timeout(arq_sender *s)
{
    s->timeouts++;
    if (++s->tries >= s->max_tries) {
        s->failed = 1;
        return -1;
    }
    return 0;
}

/* ---------------- Alıcı ---------------- */

void arq_receiver_init(arq_receiver *r) { memset(r, 0, sizeof *r); }

void arq_receiver_free(arq_receiver *r)
{
    free(r->data);
    memset(r, 0, sizeof *r);
}

static int append(arq_receiver *r, const uint8_t *p, size_t n)
{
    if (r->len + n > r->cap) {
        size_t cap = r->cap ? r->cap * 2 : 1024;
        while (cap < r->len + n)
            cap *= 2;
        uint8_t *d = realloc(r->data, cap);
        if (!d)
            return -1;
        r->data = d;
        r->cap = cap;
    }
    memcpy(r->data + r->len, p, n);
    r->len += n;
    return 0;
}

static void make_ack(const am_frame *in, am_frame *ack)
{
    memset(ack, 0, sizeof *ack);
    ack->type = AM_FT_ACK;
    ack->flags = in->flags & AM_FF_FEC;
    ack->seq = in->seq;
    ack->len = 0;
}

int arq_receiver_on_frame(arq_receiver *r, const am_frame *in, am_frame *ack)
{
    if (in->type == AM_FT_START) {
        if (!r->started && in->len >= 4) {
            r->started = 1;
            r->expect = 1;
            r->expected_size = (uint32_t)in->payload[0] << 24 | (uint32_t)in->payload[1] << 16
                             | (uint32_t)in->payload[2] << 8 | in->payload[3];
            char raw[AM_NAME_MAX] = {0};
            size_t nl = in->len - 4u;
            if (nl >= sizeof raw)
                nl = sizeof raw - 1;
            memcpy(raw, in->payload + 4, nl);
            arq_safe_name(raw, r->name, sizeof r->name);
            r->accepted++;
            if (in->flags & AM_FF_LAST)
                r->done = 1;
        } else {
            r->duplicates++;
        }
        make_ack(in, ack);
        return 1;
    }
    if (in->type != AM_FT_DATA || !r->started)
        return 0;

    if (in->seq == r->expect && !r->done) {
        if (append(r, in->payload, in->len) != 0)
            return 0;
        r->expect++;
        r->accepted++;
        if (in->flags & AM_FF_LAST)
            r->done = 1;
    } else if (in->seq == (uint8_t)(r->expect - 1)) {
        r->duplicates++; /* ACK kaybolmuş: aynı çerçeve tekrar geldi, yeniden onayla */
    } else {
        return 0;
    }
    make_ack(in, ack);
    return 1;
}

void arq_safe_name(const char *in, char *out, size_t outlen)
{
    const char *base = in;
    for (const char *p = in; *p; p++)
        if (*p == '/' || *p == '\\')
            base = p + 1;
    size_t k = 0;
    for (const char *p = base; *p && k + 1 < outlen; p++) {
        unsigned char ch = (unsigned char)*p;
        out[k++] = (ch < 0x20 || ch == ':') ? '_' : (char)ch;
    }
    out[k] = '\0';
    if (k == 0 || !strcmp(out, ".") || !strcmp(out, ".."))
        snprintf(out, outlen, "veri.bin");
    if (out[0] == '.')
        out[0] = '_';
}
