/* value.c — valeur taguée, vérité, égalité MVP (CP-04). */
#include "value.h"

#include <string.h>

#include "config.h"
#include "aot.h"
#include "decimal.h"
#include "hash.h"
#include "object.h"
#include "vector.h"

SpValue sp_value_nil(void)
{
    SpValue v;

    memset(&v, 0, sizeof(v));
    v.tag = SP_VAL_NIL;
    return v;
}

SpValue sp_value_bool(bool b)
{
    SpValue v = sp_value_nil();

    v.tag = SP_VAL_BOOL;
    v.as.boolean = b;
    return v;
}

SpValue sp_value_int(int64_t i)
{
    SpValue v = sp_value_nil();

    v.tag = SP_VAL_INT;
    v.as.integer = i;
    return v;
}

SpValue sp_value_decimal(int64_t mantissa) /* CP-48 */
{
    SpValue v = sp_value_nil();

    v.tag = SP_VAL_DECIMAL;
    v.as.decimal = mantissa;
    return v;
}

SpValue sp_value_float(double d) /* CP-60 */
{
    SpValue v = sp_value_nil();

    v.tag = SP_VAL_FLOAT;
    v.as.floating = d;
    return v;
}

SpValue sp_value_string(SpString *s)
{
    SpValue v = sp_value_nil();

    v.tag = SP_VAL_STRING;
    v.as.string = s;
    return v;
}

SpValue sp_value_graph(SpGraph *g) /* CP-62 */
{
    SpValue v = sp_value_nil();

    v.tag = SP_VAL_GRAPH;
    v.as.graph = g;
    return v;
}

SpValue sp_value_property(SpProperty *p) /* CP-64 */
{
    SpValue v = sp_value_nil();

    v.tag = SP_VAL_PROPERTY;
    v.as.property = p;
    return v;
}

SpValue sp_value_vector(SpVector *v) /* CP-78 */
{
    SpValue out = sp_value_nil();

    out.tag = SP_VAL_VECTOR;
    out.as.vector = v;
    return out;
}

SpValue sp_value_bytes(SpBytes *b)
{
    SpValue out = sp_value_nil();

    out.tag = SP_VAL_BYTES;
    out.as.bytes = b;
    sp_aot_note_graphics_value();
    return out;
}

SpValue sp_value_gfx_session(SpGfxSession *s)
{
    SpValue out = sp_value_nil();

    out.tag = SP_VAL_GFX_SESSION;
    out.as.gfx_session = s;
    sp_aot_note_graphics_value();
    return out;
}

SpValue sp_value_array(SpArray *a)
{
    SpValue v = sp_value_nil();

    v.tag = SP_VAL_ARRAY;
    v.as.array = a;
    return v;
}

SpValue sp_value_hash(SpHash *h) /* CP-49 */
{
    SpValue v = sp_value_nil();

    v.tag = SP_VAL_HASH;
    v.as.hash = h;
    return v;
}

SpValue sp_value_object(SpObject *o)
{
    SpValue v = sp_value_nil();

    v.tag = SP_VAL_OBJECT;
    v.as.object = o;
    return v;
}

SpValue sp_value_class(SpClass *k)
{
    SpValue v = sp_value_nil();

    v.tag = SP_VAL_CLASS;
    v.as.klass = k;
    return v;
}

SpValue sp_value_block(SpBlock *b) /* CP-25 */
{
    SpValue v = sp_value_nil();

    v.tag = SP_VAL_BLOCK;
    v.as.block = b;
    return v;
}

bool sp_value_truthy(SpValue v)
{
    if (v.tag == SP_VAL_NIL) {
        return false;
    }
    if (v.tag == SP_VAL_BOOL) {
        return v.as.boolean;
    }
    return true; /* 0, "" et [] sont vrais (docs/contracts.md) */
}

bool sp_value_equal(SpValue x, SpValue y)
{
    /* CP-48 : int et décimal sont comparables numériquement
     * (1 == 1.0). */
    if ((x.tag == SP_VAL_INT && y.tag == SP_VAL_DECIMAL) ||
        (x.tag == SP_VAL_DECIMAL && y.tag == SP_VAL_INT)) {
        __int128 xm = x.tag == SP_VAL_DECIMAL
                          ? (__int128)x.as.decimal
                          : (__int128)x.as.integer * SP_DEC_SCALE;
        __int128 ym = y.tag == SP_VAL_DECIMAL
                          ? (__int128)y.as.decimal
                          : (__int128)y.as.integer * SP_DEC_SCALE;

        return xm == ym;
    }
    /* CP-60 : float est comparable numériquement à int et décimal
     * (1 == 1.0f), par conversion en double. */
    if (x.tag == SP_VAL_FLOAT || y.tag == SP_VAL_FLOAT) {
        double xd, yd;

        if (x.tag == SP_VAL_FLOAT) {
            xd = x.as.floating;
        } else if (x.tag == SP_VAL_INT) {
            xd = (double)x.as.integer;
        } else if (x.tag == SP_VAL_DECIMAL) {
            xd = (double)x.as.decimal / (double)SP_DEC_SCALE;
        } else {
            return false;
        }
        if (y.tag == SP_VAL_FLOAT) {
            yd = y.as.floating;
        } else if (y.tag == SP_VAL_INT) {
            yd = (double)y.as.integer;
        } else if (y.tag == SP_VAL_DECIMAL) {
            yd = (double)y.as.decimal / (double)SP_DEC_SCALE;
        } else {
            return false;
        }
        return xd == yd;
    }
    if (x.tag != y.tag) {
        return false; /* nil != false, int != bool, ... */
    }
    switch (x.tag) {
    case SP_VAL_NIL:
        return true;
    case SP_VAL_BOOL:
        return x.as.boolean == y.as.boolean;
    case SP_VAL_INT:
        return x.as.integer == y.as.integer;
    case SP_VAL_DECIMAL: /* CP-48 */
        return x.as.decimal == y.as.decimal;
    case SP_VAL_FLOAT: /* CP-60 : égalité IEEE (nan != nan) */
        return x.as.floating == y.as.floating;
    case SP_VAL_STRING:
        if (x.as.string == y.as.string) {
            return true;
        }
        return sp_string_equal(x.as.string, y.as.string);
    case SP_VAL_ARRAY:
        /* Identité : deux tableaux de mêmes éléments restent distincts. */
        return x.as.array == y.as.array;
    case SP_VAL_HASH: /* CP-49 : identité, comme Array */
        return x.as.hash == y.as.hash;
    case SP_VAL_GRAPH: /* CP-62 : identité */
        return x.as.graph == y.as.graph;
    case SP_VAL_PROPERTY: /* CP-64 : identité */
        return x.as.property == y.as.property;
    case SP_VAL_VECTOR: /* CP-78 : identité */
        return x.as.vector == y.as.vector;
    case SP_VAL_BYTES:
        return x.as.bytes == y.as.bytes;
    case SP_VAL_GFX_SESSION:
        return x.as.gfx_session == y.as.gfx_session;
    case SP_VAL_OBJECT:
        return x.as.object == y.as.object;
    case SP_VAL_CLASS:
        return x.as.klass == y.as.klass;
    case SP_VAL_BLOCK: /* CP-25 : identité (pointeur arène) */
        return x.as.block == y.as.block;
    default:
        return false;
    }
}

bool sp_value_as_bool(SpValue v, bool *out)
{
    if (v.tag != SP_VAL_BOOL || out == NULL) {
        return false;
    }
    *out = v.as.boolean;
    return true;
}

bool sp_value_as_int(SpValue v, int64_t *out)
{
    if (v.tag != SP_VAL_INT || out == NULL) {
        return false;
    }
    *out = v.as.integer;
    return true;
}

bool sp_value_as_decimal(SpValue v, int64_t *out) /* CP-48 */
{
    if (v.tag != SP_VAL_DECIMAL || out == NULL) {
        return false;
    }
    *out = v.as.decimal;
    return true;
}

bool sp_value_as_float(SpValue v, double *out) /* CP-60 */
{
    if (v.tag != SP_VAL_FLOAT || out == NULL) {
        return false;
    }
    *out = v.as.floating;
    return true;
}

bool sp_value_as_graph(SpValue v, SpGraph **out) /* CP-62 */
{
    if (v.tag != SP_VAL_GRAPH || out == NULL) {
        return false;
    }
    *out = v.as.graph;
    return true;
}

bool sp_value_as_property(SpValue v, SpProperty **out) /* CP-64 */
{
    if (v.tag != SP_VAL_PROPERTY || out == NULL) {
        return false;
    }
    *out = v.as.property;
    return true;
}

bool sp_value_as_vector(SpValue v, SpVector **out) /* CP-78 */
{
    if (v.tag != SP_VAL_VECTOR || out == NULL) {
        return false;
    }
    *out = v.as.vector;
    return true;
}

bool sp_value_as_bytes(SpValue v, SpBytes **out)
{
    if (v.tag != SP_VAL_BYTES || out == NULL) {
        return false;
    }
    *out = v.as.bytes;
    return true;
}

bool sp_value_as_gfx_session(SpValue v, SpGfxSession **out)
{
    if (v.tag != SP_VAL_GFX_SESSION || out == NULL) {
        return false;
    }
    *out = v.as.gfx_session;
    return true;
}

bool sp_value_as_string(SpValue v, SpString **out)
{
    if (v.tag != SP_VAL_STRING || out == NULL) {
        return false;
    }
    *out = v.as.string;
    return true;
}

bool sp_value_as_array(SpValue v, SpArray **out)
{
    if (v.tag != SP_VAL_ARRAY || out == NULL) {
        return false;
    }
    *out = v.as.array;
    return true;
}

bool sp_value_as_hash(SpValue v, SpHash **out) /* CP-49 */
{
    if (v.tag != SP_VAL_HASH || out == NULL) {
        return false;
    }
    *out = v.as.hash;
    return true;
}

bool sp_value_as_object(SpValue v, SpObject **out)
{
    if (v.tag != SP_VAL_OBJECT || out == NULL) {
        return false;
    }
    *out = v.as.object;
    return true;
}

bool sp_value_as_class(SpValue v, SpClass **out)
{
    if (v.tag != SP_VAL_CLASS || out == NULL) {
        return false;
    }
    *out = v.as.klass;
    return true;
}

bool sp_value_as_block(SpValue v, SpBlock **out) /* CP-25 */
{
    if (v.tag != SP_VAL_BLOCK || out == NULL) {
        return false;
    }
    *out = v.as.block;
    return true;
}

/* CP-18 — deep-copy inter-arènes. */
SpCopyStatus sp_value_deep_copy(SpArena *dst, SpValue src, size_t depth,
                                SpValue *out)
{
    if (dst == NULL || out == NULL) {
        return SP_COPY_OOM;
    }
    if (depth > SP_COPY_DEPTH_MAX) {
        return SP_COPY_DEPTH;
    }
    switch (src.tag) {
    case SP_VAL_NIL:
        *out = sp_value_nil();
        return SP_COPY_OK;
    case SP_VAL_BOOL:
        *out = sp_value_bool(src.as.boolean);
        return SP_COPY_OK;
    case SP_VAL_INT:
        *out = sp_value_int(src.as.integer);
        return SP_COPY_OK;
    case SP_VAL_DECIMAL: /* CP-48 */
        *out = sp_value_decimal(src.as.decimal);
        return SP_COPY_OK;
    case SP_VAL_FLOAT: /* CP-60 : scalaire */
        *out = sp_value_float(src.as.floating);
        return SP_COPY_OK;
    case SP_VAL_STRING: {
        SpString *copy;

        if (src.as.string == NULL) {
            *out = sp_value_nil();
            return SP_COPY_OK;
        }
        if (!sp_string_from_bytes(dst, src.as.string->bytes,
                                  src.as.string->len, &copy)) {
            return SP_COPY_OOM;
        }
        *out = sp_value_string(copy);
        return SP_COPY_OK;
    }
    case SP_VAL_ARRAY: {
        SpArray *copy;
        size_t i;
        SpValue item;

        if (src.as.array == NULL) {
            *out = sp_value_nil();
            return SP_COPY_OK;
        }
        copy = sp_array_new(dst);
        if (copy == NULL) {
            return SP_COPY_OOM;
        }
        for (i = 0; i < src.as.array->len; i++) {
            SpCopyStatus st =
                sp_value_deep_copy(dst, src.as.array->items[i], depth + 1,
                                   &item);
            if (st != SP_COPY_OK) {
                return st;
            }
            if (!sp_array_push(dst, copy, item)) {
                return SP_COPY_OOM;
            }
        }
        *out = sp_value_array(copy);
        return SP_COPY_OK;
    }
    case SP_VAL_HASH: { /* CP-49 : copie en profondeur, ordre d'insertion
                         * préservé via la liste head/tail */
        SpHash *copy;
        SpHashNode *n;
        SpValue item;

        if (src.as.hash == NULL) {
            *out = sp_value_nil();
            return SP_COPY_OK;
        }
        copy = sp_hash_new(dst);
        if (copy == NULL) {
            return SP_COPY_OOM;
        }
        for (n = src.as.hash->head; n != NULL; n = n->order_next) {
            SpString *kcopy;
            SpCopyStatus st =
                sp_value_deep_copy(dst, n->value, depth + 1, &item);

            if (st != SP_COPY_OK) {
                return st;
            }
            if (!sp_string_from_bytes(dst, n->key->bytes, n->key->len,
                                      &kcopy)) {
                return SP_COPY_OOM;
            }
            if (!sp_hash_set(dst, copy, kcopy, item)) {
                return SP_COPY_OOM;
            }
        }
        *out = sp_value_hash(copy);
        return SP_COPY_OK;
    }
    case SP_VAL_GRAPH: /* CP-62 : pointeur mutable, jamais partagé */
    case SP_VAL_PROPERTY: /* CP-64 : idem (un propriétaire par fichier) */
    case SP_VAL_VECTOR: /* CP-78 : idem (buffer mutable, arène privée) */
    case SP_VAL_BYTES:
    case SP_VAL_GFX_SESSION:
    case SP_VAL_OBJECT:
    case SP_VAL_CLASS:
    case SP_VAL_BLOCK: /* CP-25 : un bloc ne se copie pas entre arènes */
        /* Jamais de pointeur partagé entre arènes : refus explicite. */
        return SP_COPY_UNSUPPORTED;
    }
    return SP_COPY_UNSUPPORTED;
}
