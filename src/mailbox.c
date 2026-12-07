/* mailbox.c — mailbox FIFO bornée et registre des acteurs (CP-16). */
#include "mailbox.h"

#include <string.h>

bool sp_mailbox_init(SpMailbox *mb, SpArena *a, size_t cap)
{
    if (mb == NULL || a == NULL || cap == 0 || cap > SP_MAILBOX_CAP) {
        return false;
    }
    mb->slots = sp_arena_alloc_array(a, cap, sizeof(SpValue));
    if (mb->slots == NULL) {
        return false;
    }
    mb->cap = cap;
    mb->head = 0;
    mb->len = 0;
    return true;
}

void sp_mailbox_destroy(SpMailbox *mb)
{
    /* La mémoire appartient à l'arène : rien à libérer ici. Idempotent. */
    if (mb != NULL) {
        mb->slots = NULL;
        mb->cap = 0;
        mb->head = 0;
        mb->len = 0;
    }
}

bool sp_mailbox_push(SpMailbox *mb, SpValue v)
{
    size_t tail;

    if (mb == NULL || mb->slots == NULL || sp_mailbox_is_full(mb)) {
        return false;
    }
    tail = (mb->head + mb->len) % mb->cap;
    mb->slots[tail] = v;
    mb->len++;
    return true;
}

bool sp_mailbox_push_front(SpMailbox *mb, SpValue v)
{
    if (mb == NULL || mb->slots == NULL || sp_mailbox_is_full(mb)) {
        return false;
    }
    mb->head = (mb->head + mb->cap - 1) % mb->cap;
    mb->slots[mb->head] = v;
    mb->len++;
    return true;
}

bool sp_mailbox_pop(SpMailbox *mb, SpValue *out)
{
    if (mb == NULL || mb->slots == NULL || sp_mailbox_is_empty(mb)) {
        return false;
    }
    if (out != NULL) {
        *out = mb->slots[mb->head];
    }
    mb->head = (mb->head + 1) % mb->cap;
    mb->len--;
    return true;
}

bool sp_mailbox_is_empty(const SpMailbox *mb)
{
    return mb == NULL || mb->len == 0;
}

bool sp_mailbox_is_full(const SpMailbox *mb)
{
    return mb != NULL && mb->len >= mb->cap;
}

size_t sp_mailbox_len(const SpMailbox *mb)
{
    return mb == NULL ? 0 : mb->len;
}

size_t sp_mailbox_cap(const SpMailbox *mb)
{
    return mb == NULL ? 0 : mb->cap;
}

void sp_registry_init(SpRegistry *r)
{
    if (r != NULL) {
        memset(r, 0, sizeof(*r));
    }
}

SpActorId sp_registry_add(SpRegistry *r, SpActor *actor)
{
    size_t i;

    if (r == NULL || actor == NULL || r->count >= SP_ACTOR_MAX) {
        return SP_ACTOR_ID_NONE;
    }
    for (i = 0; i < SP_ACTOR_MAX; i++) {
        if (!r->slots[i].used) {
            r->slots[i].used = true;
            r->slots[i].actor = actor;
            r->count++;
            return i + 1; /* id 1-based : 0 = SP_ACTOR_ID_NONE */
        }
    }
    return SP_ACTOR_ID_NONE;
}

SpActor *sp_registry_get(const SpRegistry *r, SpActorId id)
{
    if (r == NULL || id == SP_ACTOR_ID_NONE || id > SP_ACTOR_MAX) {
        return NULL;
    }
    if (!r->slots[id - 1].used) {
        return NULL;
    }
    return r->slots[id - 1].actor;
}

void sp_registry_remove(SpRegistry *r, SpActorId id)
{
    if (r == NULL || id == SP_ACTOR_ID_NONE || id > SP_ACTOR_MAX) {
        return;
    }
    if (r->slots[id - 1].used) {
        r->slots[id - 1].used = false;
        r->slots[id - 1].actor = NULL;
        r->count--;
    }
}

size_t sp_registry_count(const SpRegistry *r)
{
    return r == NULL ? 0 : r->count;
}
