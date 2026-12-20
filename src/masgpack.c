/* masgpack.c — encodeur/décodeur MessagePack-like (CP-63).
 * 100 % arène : l'encodeur écrit dans un buffer extensible (cap x2). */
#include "masgpack.h"

#include <string.h>

#include "config.h"
#include "decimal.h"
#include "hash.h"
#include "object.h"
#include "vector.h"

#define SP_MP_EXT_DECIMAL 0x01
#define SP_MP_EXT_VECTOR  0x02 /* CP-78 : u32 len + len float64 (big-endian) */

typedef struct {
    SpArena *a;
    char *buf;
    size_t len;
    size_t cap;
    SpMpStatus err;
} Enc;

static bool enc_reserve(Enc *e, size_t n)
{
    if (e->len + n <= e->cap) {
        return true;
    }
    {
        size_t ncap = e->cap == 0 ? 64 : e->cap;

        while (ncap < e->len + n) {
            ncap *= 2;
        }
        {
            char *nb = sp_arena_alloc(e->a, ncap);

            if (nb == NULL) {
                e->err = SP_MP_OOM;
                return false;
            }
            if (e->buf != NULL) {
                memcpy(nb, e->buf, e->len);
            }
            e->buf = nb;
            e->cap = ncap;
        }
    }
    return true;
}

static void enc_u8(Enc *e, uint8_t v)
{
    if (!enc_reserve(e, 1)) {
        return;
    }
    e->buf[e->len++] = (char)v;
}

static void enc_bytes(Enc *e, const void *p, size_t n)
{
    if (!enc_reserve(e, n)) {
        return;
    }
    memcpy(e->buf + e->len, p, n);
    e->len += n;
}

static void enc_u16(Enc *e, uint16_t v)
{
    uint8_t b[2];

    b[0] = (uint8_t)(v & 0xFFu);
    b[1] = (uint8_t)(v >> 8);
    enc_bytes(e, b, 2);
}

static void enc_u32(Enc *e, uint32_t v)
{
    uint8_t b[4];
    int i;

    for (i = 0; i < 4; i++) {
        b[i] = (uint8_t)(v >> (8 * i));
    }
    enc_bytes(e, b, 4);
}

static void enc_u64(Enc *e, uint64_t v)
{
    uint8_t b[8];
    int i;

    for (i = 0; i < 8; i++) {
        b[i] = (uint8_t)(v >> (8 * i));
    }
    enc_bytes(e, b, 8);
}

static SpMpStatus enc_value(Enc *e, SpValue v, size_t depth)
{
    if (depth > SP_COPY_DEPTH_MAX) {
        return SP_MP_LIMIT;
    }
    switch (v.tag) {
    case SP_VAL_NIL:
        enc_u8(e, 0xc0);
        return e->err;
    case SP_VAL_BOOL:
        enc_u8(e, v.as.boolean ? 0xc3 : 0xc2);
        return e->err;
    case SP_VAL_INT: {
        int64_t x = v.as.integer;

        if (x >= 0 && x < 128) {
            enc_u8(e, (uint8_t)x); /* positive fixint */
        } else {
            enc_u8(e, 0xd3); /* int64 */
            enc_u64(e, (uint64_t)x);
        }
        return e->err;
    }
    case SP_VAL_FLOAT: {
        uint64_t bits;

        memcpy(&bits, &v.as.floating, sizeof(bits));
        enc_u8(e, 0xcb); /* float64 */
        enc_u64(e, bits);
        return e->err;
    }
    case SP_VAL_DECIMAL:
        enc_u8(e, 0xd8); /* ext8 */
        enc_u8(e, 8);
        enc_u8(e, SP_MP_EXT_DECIMAL);
        enc_u64(e, (uint64_t)v.as.decimal);
        return e->err;
    case SP_VAL_STRING: {
        size_t n = v.as.string->len;

        if (n < 32) {
            enc_u8(e, (uint8_t)(0xa0u | n)); /* fixstr */
        } else if (n <= 0xFFu) {
            enc_u8(e, 0xd9); /* str8 */
            enc_u8(e, (uint8_t)n);
        } else if (n <= 0xFFFFu) {
            enc_u8(e, 0xda); /* str16 */
            enc_u16(e, (uint16_t)n);
        } else {
            enc_u8(e, 0xdb); /* str32 */
            enc_u32(e, (uint32_t)n);
        }
        enc_bytes(e, v.as.string->bytes, n);
        return e->err;
    }
    case SP_VAL_ARRAY: {
        size_t i, n = v.as.array->len;

        if (n < 16) {
            enc_u8(e, (uint8_t)(0x90u | n)); /* fixarray */
        } else if (n <= 0xFFFFu) {
            enc_u8(e, 0xdc); /* array16 */
            enc_u16(e, (uint16_t)n);
        } else {
            enc_u8(e, 0xdd); /* array32 */
            enc_u32(e, (uint32_t)n);
        }
        if (e->err != SP_MP_OK) {
            return e->err;
        }
        for (i = 0; i < n; i++) {
            SpMpStatus st = enc_value(e, v.as.array->items[i], depth + 1);

            if (st != SP_MP_OK) {
                return st;
            }
        }
        return e->err;
    }
    case SP_VAL_HASH: {
        SpHashNode *hn;
        size_t n = sp_hash_length(v.as.hash);

        if (n < 16) {
            enc_u8(e, (uint8_t)(0x80u | n)); /* fixmap */
        } else if (n <= 0xFFFFu) {
            enc_u8(e, 0xde); /* map16 */
            enc_u16(e, (uint16_t)n);
        } else {
            enc_u8(e, 0xdf); /* map32 */
            enc_u32(e, (uint32_t)n);
        }
        if (e->err != SP_MP_OK) {
            return e->err;
        }
        for (hn = v.as.hash->head; hn != NULL; hn = hn->order_next) {
            SpMpStatus st;

            st = enc_value(e, sp_value_string(hn->key), depth + 1);
            if (st != SP_MP_OK) {
                return st;
            }
            st = enc_value(e, hn->value, depth + 1);
            if (st != SP_MP_OK) {
                return st;
            }
        }
        return e->err;
    }
    case SP_VAL_VECTOR: { /* CP-78 : ext8/ext16/ext32, type 0x02 */
        size_t i, n = v.as.vector->len;
        uint64_t payload = 4u + 8u * (uint64_t)n;

        if (payload <= 0xFFu) {
            enc_u8(e, 0xd8); /* ext8 */
            enc_u8(e, (uint8_t)payload);
        } else if (payload <= 0xFFFFu) {
            enc_u8(e, 0xc8); /* ext16 */
            enc_u16(e, (uint16_t)payload);
        } else {
            enc_u8(e, 0xc9); /* ext32 */
            enc_u32(e, (uint32_t)payload);
        }
        enc_u8(e, SP_MP_EXT_VECTOR);
        enc_u32(e, (uint32_t)n);
        for (i = 0; i < n; i++) {
            uint64_t bits;

            memcpy(&bits, &v.as.vector->data[i], sizeof(bits));
            enc_u64(e, bits);
        }
        return e->err;
    }
    case SP_VAL_BYTES:
    case SP_VAL_GFX_SESSION:
    case SP_VAL_GRAPH:
    case SP_VAL_PROPERTY:
    case SP_VAL_OBJECT:
    case SP_VAL_CLASS:
    case SP_VAL_BLOCK:
        /* Frozen policy: no native pointer or graphics buffer is put on
         * the wire without a versioned format. */
        return SP_MP_UNSUPPORTED;
    default:
        return SP_MP_UNSUPPORTED;
    }
}

SpMpStatus sp_mp_encode(SpArena *a, SpValue v, SpString **out)
{
    Enc e;
    SpMpStatus st;

    memset(&e, 0, sizeof(e));
    e.a = a;
    st = enc_value(&e, v, 0);
    if (st == SP_MP_OK) {
        st = e.err;
    }
    if (st != SP_MP_OK) {
        return st;
    }
    if (!sp_string_from_bytes(a, e.buf, e.len, out)) {
        return SP_MP_OOM;
    }
    return SP_MP_OK;
}

/* ---- décodeur ------------------------------------------------------ */

typedef struct {
    const char *p;
    size_t left;
} Dec;

static bool dec_need(Dec *d, size_t n)
{
    return d->left >= n;
}

static uint8_t dec_u8(Dec *d, bool *ok)
{
    if (!dec_need(d, 1)) {
        *ok = false;
        return 0;
    }
    {
        uint8_t v = (uint8_t)d->p[0];

        d->p += 1;
        d->left -= 1;
        return v;
    }
}

static uint16_t dec_u16(Dec *d, bool *ok)
{
    if (!dec_need(d, 2)) {
        *ok = false;
        return 0;
    }
    {
        uint16_t v = (uint16_t)((uint8_t)d->p[0] |
                                ((uint16_t)(uint8_t)d->p[1] << 8));

        d->p += 2;
        d->left -= 2;
        return v;
    }
}

static uint32_t dec_u32(Dec *d, bool *ok)
{
    uint32_t v = 0;
    int i;

    if (!dec_need(d, 4)) {
        *ok = false;
        return 0;
    }
    for (i = 0; i < 4; i++) {
        v |= (uint32_t)(uint8_t)d->p[i] << (8 * i);
    }
    d->p += 4;
    d->left -= 4;
    return v;
}

static uint64_t dec_u64(Dec *d, bool *ok)
{
    uint64_t v = 0;
    int i;

    if (!dec_need(d, 8)) {
        *ok = false;
        return 0;
    }
    for (i = 0; i < 8; i++) {
        v |= (uint64_t)(uint8_t)d->p[i] << (8 * i);
    }
    d->p += 8;
    d->left -= 8;
    return v;
}

/* CP-78 : décode un payload ext Vector (u32 len + len float64 BE). */
static SpMpStatus dec_vector(SpArena *a, Dec *d, uint32_t payload,
                              SpValue *out)
{
    bool ok = true; /* dec_u32/dec_u64 ne posent *ok=true qu'en échec */
    uint32_t n, i;
    SpVector *v;

    if (payload < 4u || (payload - 4u) % 8u != 0u) {
        return SP_MP_IO;
    }
    n = dec_u32(d, &ok);
    if (!ok || !dec_need(d, 8u * (size_t)n)) {
        return SP_MP_IO;
    }
    if ((uint64_t)n * 8u + 4u != (uint64_t)payload) {
        return SP_MP_IO;
    }
    v = sp_vector_new(a, n);
    if (v == NULL) {
        return SP_MP_OOM;
    }
    for (i = 0; i < n; i++) {
        uint64_t bits = dec_u64(d, &ok);
        double f;

        if (!ok) {
            return SP_MP_IO;
        }
        memcpy(&f, &bits, sizeof(f));
        v->data[i] = f;
    }
    *out = sp_value_vector(v);
    return SP_MP_OK;
}

static SpMpStatus dec_value(Dec *d, SpArena *a, size_t depth, SpValue *out)
{
    bool ok = true;
    uint8_t tag;

    if (depth > SP_COPY_DEPTH_MAX) {
        return SP_MP_LIMIT;
    }
    tag = dec_u8(d, &ok);
    if (!ok) {
        return SP_MP_IO;
    }
    if (tag < 0x80u) { /* positive fixint */
        *out = sp_value_int((int64_t)tag);
        return SP_MP_OK;
    }
    if (tag >= 0xa0u && tag < 0xc0u) { /* fixstr */
        size_t n = tag & 0x1Fu;
        SpString *s = NULL;

        if (!dec_need(d, n) ||
            !sp_string_from_bytes(a, d->p, n, &s)) {
            return SP_MP_IO;
        }
        d->p += n;
        d->left -= n;
        *out = sp_value_string(s);
        return SP_MP_OK;
    }
    if (tag >= 0x90u && tag < 0xa0u) { /* fixarray */
        uint32_t n = tag & 0x0Fu, i;
        SpArray *arr = sp_array_new(a);

        if (arr == NULL) {
            return SP_MP_OOM;
        }
        for (i = 0; i < n; i++) {
            SpValue item;
            SpMpStatus st = dec_value(d, a, depth + 1, &item);

            if (st != SP_MP_OK) {
                return st;
            }
            if (!sp_array_push(a, arr, item)) {
                return SP_MP_OOM;
            }
        }
        *out = sp_value_array(arr);
        return SP_MP_OK;
    }
    if (tag >= 0x80u && tag < 0x90u) { /* fixmap */
        uint32_t n = tag & 0x0Fu, i;
        SpHash *h = sp_hash_new(a);

        if (h == NULL) {
            return SP_MP_OOM;
        }
        for (i = 0; i < n; i++) {
            SpValue k, v;
            SpMpStatus st = dec_value(d, a, depth + 1, &k);

            if (st != SP_MP_OK) {
                return st;
            }
            st = dec_value(d, a, depth + 1, &v);
            if (st != SP_MP_OK) {
                return st;
            }
            if (k.tag != SP_VAL_STRING ||
                !sp_hash_set(a, h, k.as.string, v)) {
                return k.tag != SP_VAL_STRING ? SP_MP_IO : SP_MP_OOM;
            }
        }
        *out = sp_value_hash(h);
        return SP_MP_OK;
    }
    switch (tag) {
    case 0xc0:
        *out = sp_value_nil();
        return SP_MP_OK;
    case 0xc2:
        *out = sp_value_bool(false);
        return SP_MP_OK;
    case 0xc3:
        *out = sp_value_bool(true);
        return SP_MP_OK;
    case 0xd3:
        *out = sp_value_int((int64_t)dec_u64(d, &ok));
        return ok ? SP_MP_OK : SP_MP_IO;
    case 0xcb: {
        uint64_t bits = dec_u64(d, &ok);
        double f;

        if (!ok) {
            return SP_MP_IO;
        }
        memcpy(&f, &bits, sizeof(f));
        *out = sp_value_float(f);
        return SP_MP_OK;
    }
    case 0xd8: { /* ext8 */
        uint8_t len = dec_u8(d, &ok);
        uint8_t type;

        if (!ok) {
            return SP_MP_IO;
        }
        type = dec_u8(d, &ok);
        if (!ok) {
            return SP_MP_IO;
        }
        if (type == SP_MP_EXT_DECIMAL && len == 8) {
            *out = sp_value_decimal((int64_t)dec_u64(d, &ok));
            return ok ? SP_MP_OK : SP_MP_IO;
        }
        if (type == SP_MP_EXT_VECTOR) { /* CP-78 */
            return dec_vector(a, d, len, out);
        }
        /* ext inconnu : on saute les données */
        if (!dec_need(d, len)) {
            return SP_MP_IO;
        }
        d->p += len;
        d->left -= len;
        return SP_MP_IO; /* type ext non supporté -> io/corrompu */
    }
    case 0xc8: { /* ext16 */
        uint16_t len = dec_u16(d, &ok);
        uint8_t type;

        if (!ok) {
            return SP_MP_IO;
        }
        type = dec_u8(d, &ok);
        if (!ok) {
            return SP_MP_IO;
        }
        if (type == SP_MP_EXT_VECTOR) {
            return dec_vector(a, d, len, out);
        }
        if (!dec_need(d, len)) {
            return SP_MP_IO;
        }
        d->p += len;
        d->left -= len;
        return SP_MP_IO;
    }
    case 0xc9: { /* ext32 */
        uint32_t len = dec_u32(d, &ok);
        uint8_t type;

        if (!ok) {
            return SP_MP_IO;
        }
        type = dec_u8(d, &ok);
        if (!ok) {
            return SP_MP_IO;
        }
        if (type == SP_MP_EXT_VECTOR) {
            return dec_vector(a, d, len, out);
        }
        if (!dec_need(d, len)) {
            return SP_MP_IO;
        }
        d->p += len;
        d->left -= len;
        return SP_MP_IO;
    }
    case 0xd9: { /* str8 */
        uint8_t n = dec_u8(d, &ok);
        SpString *s = NULL;

        if (!ok || !dec_need(d, n) ||
            !sp_string_from_bytes(a, d->p, n, &s)) {
            return SP_MP_IO;
        }
        d->p += n;
        d->left -= n;
        *out = sp_value_string(s);
        return SP_MP_OK;
    }
    case 0xda: { /* str16 */
        uint16_t n = dec_u16(d, &ok);
        SpString *s = NULL;

        if (!ok || !dec_need(d, n) ||
            !sp_string_from_bytes(a, d->p, n, &s)) {
            return SP_MP_IO;
        }
        d->p += n;
        d->left -= n;
        *out = sp_value_string(s);
        return SP_MP_OK;
    }
    case 0xdb: { /* str32 */
        uint32_t n = dec_u32(d, &ok);
        SpString *s = NULL;

        if (!ok || !dec_need(d, n) ||
            !sp_string_from_bytes(a, d->p, n, &s)) {
            return SP_MP_IO;
        }
        d->p += n;
        d->left -= n;
        *out = sp_value_string(s);
        return SP_MP_OK;
    }
    case 0xdc: { /* array16 */
        uint16_t n = dec_u16(d, &ok);
        uint32_t i;
        SpArray *arr = sp_array_new(a);

        if (!ok) {
            return SP_MP_IO;
        }
        if (arr == NULL) {
            return SP_MP_OOM;
        }
        for (i = 0; i < n; i++) {
            SpValue item;
            SpMpStatus st = dec_value(d, a, depth + 1, &item);

            if (st != SP_MP_OK) {
                return st;
            }
            if (!sp_array_push(a, arr, item)) {
                return SP_MP_OOM;
            }
        }
        *out = sp_value_array(arr);
        return SP_MP_OK;
    }
    case 0xdd: { /* array32 */
        uint32_t n = dec_u32(d, &ok), i;
        SpArray *arr = sp_array_new(a);

        if (!ok) {
            return SP_MP_IO;
        }
        if (arr == NULL) {
            return SP_MP_OOM;
        }
        for (i = 0; i < n; i++) {
            SpValue item;
            SpMpStatus st = dec_value(d, a, depth + 1, &item);

            if (st != SP_MP_OK) {
                return st;
            }
            if (!sp_array_push(a, arr, item)) {
                return SP_MP_OOM;
            }
        }
        *out = sp_value_array(arr);
        return SP_MP_OK;
    }
    case 0xde: { /* map16 */
        uint16_t n = dec_u16(d, &ok);
        uint32_t i;
        SpHash *h = sp_hash_new(a);

        if (!ok) {
            return SP_MP_IO;
        }
        if (h == NULL) {
            return SP_MP_OOM;
        }
        for (i = 0; i < n; i++) {
            SpValue k, v;
            SpMpStatus st = dec_value(d, a, depth + 1, &k);

            if (st != SP_MP_OK) {
                return st;
            }
            st = dec_value(d, a, depth + 1, &v);
            if (st != SP_MP_OK) {
                return st;
            }
            if (k.tag != SP_VAL_STRING ||
                !sp_hash_set(a, h, k.as.string, v)) {
                return k.tag != SP_VAL_STRING ? SP_MP_IO : SP_MP_OOM;
            }
        }
        *out = sp_value_hash(h);
        return SP_MP_OK;
    }
    case 0xdf: { /* map32 */
        uint32_t n = dec_u32(d, &ok), i;
        SpHash *h = sp_hash_new(a);

        if (!ok) {
            return SP_MP_IO;
        }
        if (h == NULL) {
            return SP_MP_OOM;
        }
        for (i = 0; i < n; i++) {
            SpValue k, v;
            SpMpStatus st = dec_value(d, a, depth + 1, &k);

            if (st != SP_MP_OK) {
                return st;
            }
            st = dec_value(d, a, depth + 1, &v);
            if (st != SP_MP_OK) {
                return st;
            }
            if (k.tag != SP_VAL_STRING ||
                !sp_hash_set(a, h, k.as.string, v)) {
                return k.tag != SP_VAL_STRING ? SP_MP_IO : SP_MP_OOM;
            }
        }
        *out = sp_value_hash(h);
        return SP_MP_OK;
    }
    default:
        return SP_MP_IO; /* tag inconnu (inclut int8/16/32, fixext...) */
    }
}

SpMpStatus sp_mp_decode(SpArena *a, const char *buf, size_t len,
                        SpValue *out)
{
    Dec d;

    d.p = buf;
    d.left = len;
    return dec_value(&d, a, 0, out);
}
