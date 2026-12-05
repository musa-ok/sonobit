/* frame.c - çerçeve kodlama / çözme */
#include "frame.h"

#include "crc.h"
#include "fec.h"

#include <string.h>

size_t frame_body_coded_len(int len, int fec)
{
    size_t raw = (size_t)len + 4;
    if (!fec)
        return raw;
    raw = (raw + 3) & ~(size_t)3; /* 4 bayt -> 8 bayt kod: serpiştirme bloğunu doldur */
    return 2 * raw;
}

static void header_bytes(const am_frame *f, uint8_t h[4])
{
    h[0] = (uint8_t)(f->type << 4 | (f->flags & 0x0F));
    h[1] = f->seq;
    h[2] = f->len;
    h[3] = crc8(h, 3);
}

static uint32_t body_crc(const am_frame *f)
{
    uint8_t h[4];
    header_bytes(f, h);
    uint32_t c = crc32_update(0, h, 3);
    return crc32_update(c, f->payload, f->len);
}

size_t frame_encode(const am_frame *f, uint8_t *out)
{
    uint8_t h[4];
    header_bytes(f, h);
    fec_encode(h, 4, out);
    interleave8(out);

    uint8_t raw[AM_MAX_PAYLOAD + 8] = {0};
    memcpy(raw, f->payload, f->len);
    uint32_t c = body_crc(f);
    raw[f->len + 0] = (uint8_t)(c >> 24);
    raw[f->len + 1] = (uint8_t)(c >> 16);
    raw[f->len + 2] = (uint8_t)(c >> 8);
    raw[f->len + 3] = (uint8_t)c;

    int fec = f->flags & AM_FF_FEC;
    size_t body = frame_body_coded_len(f->len, fec);
    uint8_t *b = out + AM_HDR_CODED;
    if (fec) {
        fec_encode(raw, body / 2, b);
        for (size_t i = 0; i < body; i += 8)
            interleave8(b + i);
    } else {
        memcpy(b, raw, body);
    }
    return AM_HDR_CODED + body;
}

int frame_decode_header(const uint8_t *coded, am_frame *f, int *corrected)
{
    uint8_t blk[8], h[4];
    memcpy(blk, coded, 8);
    interleave8(blk);
    if (fec_decode(blk, 8, h, corrected) != 0)
        return -1;
    if (crc8(h, 3) != h[3])
        return -1;
    int type = h[0] >> 4;
    if (type != AM_FT_DATA && type != AM_FT_ACK && type != AM_FT_START)
        return -1;
    f->type  = (uint8_t)type;
    f->flags = h[0] & 0x0F;
    f->seq   = h[1];
    f->len   = h[2];
    return 0;
}

int frame_decode_body(const uint8_t *coded, am_frame *f, int *corrected)
{
    int fec = f->flags & AM_FF_FEC;
    size_t body = frame_body_coded_len(f->len, fec);
    uint8_t raw[AM_BODY_MAX_CODED];

    if (fec) {
        uint8_t tmp[AM_BODY_MAX_CODED];
        memcpy(tmp, coded, body);
        for (size_t i = 0; i < body; i += 8)
            interleave8(tmp + i);
        if (fec_decode(tmp, body, raw, corrected) != 0)
            return -1;
    } else {
        memcpy(raw, coded, body);
    }
    memcpy(f->payload, raw, f->len);
    const uint8_t *p = raw + f->len;
    uint32_t got = (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
    return got == body_crc(f) ? 0 : -1;
}

int frame_equal(const am_frame *a, const am_frame *b)
{
    return a->type == b->type && a->flags == b->flags && a->seq == b->seq && a->len == b->len
        && memcmp(a->payload, b->payload, a->len) == 0;
}

const char *frame_type_name(int type)
{
    switch (type) {
    case AM_FT_DATA:  return "DATA";
    case AM_FT_ACK:   return "ACK";
    case AM_FT_START: return "START";
    default:          return "?";
    }
}
