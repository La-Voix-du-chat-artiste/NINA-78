/* env.c — frames d'exécution et slots de variables (CP-08). */
#include "env.h"

#include <string.h>

bool sp_frame_new(SpArena *a, SpFrame *caller, SpObject *self,
                  size_t slot_count, SpFrame **out)
{
    SpFrame *f;
    SpValue *slots = NULL;
    size_t i;

    if (a == NULL || self == NULL || out == NULL) {
        return false;
    }
    if (slot_count > 0) {
        slots = sp_arena_alloc_array(a, slot_count, sizeof(SpValue));
        if (slots == NULL) {
            return false;
        }
    }
    f = sp_arena_alloc(a, sizeof(SpFrame));
    if (f == NULL) {
        return false;
    }
    f->caller = caller;
    f->self = self;
    f->slots = slots;
    f->slot_count = slot_count;
    for (i = 0; i < slot_count; i++) {
        slots[i] = sp_value_nil(); /* locales initialisées à nil */
    }
    *out = f;
    return true;
}

bool sp_frame_get(const SpFrame *f, size_t idx, SpValue *out)
{
    if (f == NULL || out == NULL || idx >= f->slot_count) {
        return false;
    }
    *out = f->slots[idx];
    return true;
}

bool sp_frame_set(SpFrame *f, size_t idx, SpValue v)
{
    if (f == NULL || idx >= f->slot_count) {
        return false;
    }
    f->slots[idx] = v;
    return true;
}
