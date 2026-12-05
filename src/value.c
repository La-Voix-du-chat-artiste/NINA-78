/* value.c — valeur taguée, vérité, égalité MVP (CP-04). */
#include "value.h"

#include <string.h>

#include "object.h"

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

SpValue sp_value_string(SpString *s)
{
    SpValue v = sp_value_nil();

    v.tag = SP_VAL_STRING;
    v.as.string = s;
    return v;
}

SpValue sp_value_array(SpArray *a)
{
    SpValue v = sp_value_nil();

    v.tag = SP_VAL_ARRAY;
    v.as.array = a;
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
    case SP_VAL_STRING:
        if (x.as.string == y.as.string) {
            return true;
        }
        return sp_string_equal(x.as.string, y.as.string);
    case SP_VAL_ARRAY:
        /* Identité : deux tableaux de mêmes éléments restent distincts. */
        return x.as.array == y.as.array;
    case SP_VAL_OBJECT:
        return x.as.object == y.as.object;
    case SP_VAL_CLASS:
        return x.as.klass == y.as.klass;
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
