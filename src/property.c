/* property.c — voir property.h (CP-64). Fichier = "PRP1" + MasgPack
 * (CP-63) ; lecture/écriture façon fn_read_file/fn_write_file
 * (builtins.c) : tampon de chemin sur la pile, contenu en arène. */
#include "property.h"

#include <stdio.h>
#include <string.h>

#include "masgpack.h"
#include "object.h"

SpProperty *sp_property_new(SpArena *a, SpString *path)
{
    SpProperty *p;
    SpHash *h;

    if (a == NULL || path == NULL) {
        return NULL;
    }
    h = sp_hash_new(a);
    p = sp_arena_alloc(a, sizeof(SpProperty));
    if (h == NULL || p == NULL) {
        return NULL;
    }
    p->path = path;
    p->data = h;
    p->in_tx = false;
    return p;
}

/* Lit tout le fichier dans l'arène ; *out = octets (SpString), *len.
 * Retourne false si introuvable (errno distingué par l'appelant :
 * absent = store vide, présent mais illisible = IO). */
static bool read_whole_file(SpArena *a, const char *cpath,
                            SpString **out, bool *exists)
{
    FILE *f;
    char *buf;
    size_t len = 0, cap = 65536;

    *exists = true;
    f = fopen(cpath, "rb");
    if (f == NULL) {
        *exists = false;
        return true; /* absent : pas une erreur */
    }
    buf = sp_arena_alloc(a, cap);
    if (buf == NULL) {
        (void)fclose(f);
        return false;
    }
    for (;;) {
        size_t n;

        if (len + 1 >= cap) {
            char *nb = sp_arena_alloc(a, cap * 2);

            if (nb == NULL) {
                (void)fclose(f);
                return false;
            }
            memcpy(nb, buf, len);
            buf = nb;
            cap *= 2;
        }
        n = fread(buf + len, 1, cap - len - 1, f);
        len += n;
        if (n == 0) {
            break;
        }
    }
    (void)fclose(f);
    return sp_string_from_bytes(a, buf, len, out);
}

SpPropStatus sp_property_load(SpArena *a, SpString *path,
                              SpProperty **out)
{
    char pbuf[4096];
    SpString *content = NULL;
    bool exists = false;
    SpProperty *p;
    SpValue v;
    SpHash *h;
    SpMpStatus st;

    if (a == NULL || path == NULL || out == NULL) {
        return SP_PROP_IO;
    }
    if (path->len >= sizeof(pbuf)) {
        return SP_PROP_IO;
    }
    memcpy(pbuf, path->bytes, path->len);
    pbuf[path->len] = '\0';
    if (!read_whole_file(a, pbuf, &content, &exists)) {
        return SP_PROP_OOM;
    }
    p = sp_property_new(a, path);
    if (p == NULL) {
        return SP_PROP_OOM;
    }
    if (!exists) {
        *out = p; /* fichier absent : store vide */
        return SP_PROP_OK;
    }
    if (content->len < SP_PROPERTY_MAGIC_LEN ||
        memcmp(content->bytes, SP_PROPERTY_MAGIC, SP_PROPERTY_MAGIC_LEN) !=
            0) {
        return SP_PROP_IO; /* en-tête invalide : fichier corrompu */
    }
    st = sp_mp_decode(a, content->bytes + SP_PROPERTY_MAGIC_LEN,
                      content->len - SP_PROPERTY_MAGIC_LEN, &v);
    if (st != SP_MP_OK) {
        return st == SP_MP_UNSUPPORTED ? SP_PROP_UNSUPPORTED
             : st == SP_MP_LIMIT       ? SP_PROP_LIMIT
                                       : SP_PROP_IO;
    }
    if (!sp_value_as_hash(v, &h) || h == NULL) {
        return SP_PROP_IO; /* le contenu doit être un Hash */
    }
    p->data = h;
    *out = p;
    return SP_PROP_OK;
}

SpPropStatus sp_property_save(SpArena *a, const SpProperty *p)
{
    SpString *body = NULL, *full = NULL;
    char pbuf[4096], tbuf[4100];
    FILE *f;
    SpMpStatus st;
    size_t total = 0;

    if (a == NULL || p == NULL || p->path == NULL || p->data == NULL) {
        return SP_PROP_IO;
    }
    st = sp_mp_encode(a, sp_value_hash(p->data), &body);
    if (st != SP_MP_OK) {
        return st == SP_MP_UNSUPPORTED ? SP_PROP_UNSUPPORTED
             : st == SP_MP_LIMIT       ? SP_PROP_LIMIT
                                       : SP_PROP_OOM;
    }
    if (!sp_string_from_bytes(a, SP_PROPERTY_MAGIC, SP_PROPERTY_MAGIC_LEN,
                              &full)) {
        return SP_PROP_OOM;
    }
    if (!sp_string_append(a, full, body->bytes, body->len)) {
        return SP_PROP_OOM;
    }
    if (p->path->len >= sizeof(pbuf)) {
        return SP_PROP_IO;
    }
    memcpy(pbuf, p->path->bytes, p->path->len);
    pbuf[p->path->len] = '\0';
    {
        int n = snprintf(tbuf, sizeof(tbuf), "%s.tmp", pbuf);

        if (n < 0 || (size_t)n >= sizeof(tbuf)) {
            return SP_PROP_IO;
        }
    }
    f = fopen(tbuf, "wb");
    if (f == NULL) {
        return SP_PROP_IO;
    }
    while (total < full->len) {
        size_t n = fwrite(full->bytes + total, 1, full->len - total, f);

        if (n == 0) {
            (void)fclose(f);
            return SP_PROP_IO;
        }
        total += n;
    }
    if (fclose(f) != 0) {
        return SP_PROP_IO;
    }
    if (rename(tbuf, pbuf) != 0) {
        return SP_PROP_IO;
    }
    return SP_PROP_OK;
}
