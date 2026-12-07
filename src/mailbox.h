/* mailbox.h — mailbox bornée d'acteur et registre des acteurs (CP-16).
 *
 * Modèle acteur pur (DISCOVERY.md §15) : chaque acteur possède sa
 * propre mailbox privée, alimentée par deep-copy de messages (CP-18) ;
 * aucun mutex, aucun flag de thread, aucune mémoire partagée. Toute la
 * mémoire vient de l'arène du propriétaire (make check-alloc).
 */
#ifndef SP_MAILBOX_H
#define SP_MAILBOX_H

#include <stdbool.h>
#include <stddef.h>

#include "arena.h"
#include "config.h"
#include "value.h"

/* Identifiant d'acteur (adresse façon PID) ; 0 = aucun. */
typedef size_t SpActorId;
#define SP_ACTOR_ID_NONE ((SpActorId)0)

/* Acteur (défini en CP-17, src/actor.h) : déclaration anticipée. */
typedef struct SpActor SpActor;

/* Mailbox FIFO bornée : ring buffer de SpValue alloué dans l'arène. */
typedef struct SpMailbox {
    SpValue *slots;     /* SP_MAILBOX_CAP entrées, alloué dans l'arène */
    size_t cap;
    size_t head;        /* index du plus ancien message */
    size_t len;
} SpMailbox;

/* Registre superviseur : table bornée id -> acteur. */
typedef struct SpRegistry {
    struct {
        bool used;
        SpActor *actor;
    } slots[SP_ACTOR_MAX];
    size_t count;
} SpRegistry;

/* Initialise une mailbox de capacité `cap` (<= SP_MAILBOX_CAP) dans
 * l'arène `a`. Retourne false si l'allocation échoue (OOM). */
bool sp_mailbox_init(SpMailbox *mb, SpArena *a, size_t cap);

/* No-op sûr et idempotent : la mémoire est rendue par l'arène. */
void sp_mailbox_destroy(SpMailbox *mb);

/* Dépose un message en queue. Retourne false si la mailbox est pleine
 * (SP_ERR_MAILBOX_FULL côté appelant). */
bool sp_mailbox_push(SpMailbox *mb, SpValue v);

/* CP-53 : dépose un message en TÊTE (re-jeu après yield IO). Retourne
 * false si la mailbox est pleine. */
bool sp_mailbox_push_front(SpMailbox *mb, SpValue v);

/* Retire le plus ancien message. Retourne false si vide. */
bool sp_mailbox_pop(SpMailbox *mb, SpValue *out);

bool sp_mailbox_is_empty(const SpMailbox *mb);
bool sp_mailbox_is_full(const SpMailbox *mb);
size_t sp_mailbox_len(const SpMailbox *mb);
size_t sp_mailbox_cap(const SpMailbox *mb);

/* Registre : init (aucune allocation, table embarquée), ajout (retourne
 * l'id attribué, ou SP_ACTOR_ID_NONE si SP_ACTOR_MAX atteint), lookup,
 * retrait. */
void sp_registry_init(SpRegistry *r);
SpActorId sp_registry_add(SpRegistry *r, SpActor *actor);
SpActor *sp_registry_get(const SpRegistry *r, SpActorId id);
void sp_registry_remove(SpRegistry *r, SpActorId id);
size_t sp_registry_count(const SpRegistry *r);

#endif /* SP_MAILBOX_H */
