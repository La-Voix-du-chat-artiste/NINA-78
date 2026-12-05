/* scheduler.c — ordonnancement coopératif déterministe (CP-19). */
#include "scheduler.h"

SpSchedStatus sp_scheduler_run(SpActorSystem *sys, SpActorStepFn step)
{
    size_t turn;
    bool progress;

    if (sys == NULL || sys->pool == NULL || step == NULL) {
        return SP_SCHED_LIMIT;
    }

    for (turn = 0; turn < SP_SCHED_TURN_MAX; turn++) {
        progress = false;
        /* Un tour = un pas par acteur prêt, par id croissant. */
        SpActorId id;
        for (id = 1; id <= SP_ACTOR_MAX; id++) {
            SpActor *a = sp_registry_get(&sys->reg, id);
            SpValue msg;

            if (a == NULL || a->state != SP_ACTOR_RUNNING) {
                continue;
            }
            if (!sp_mailbox_pop(&a->mailbox, &msg)) {
                continue; /* mailbox vide : acteur bloqué pour ce tour */
            }
            progress = true;
            if (!step(sys, a, msg)) {
                SpErrorCode code = a->vm.diag.has_error
                                       ? a->vm.diag.code
                                       : SP_ERR_INTERNAL;
                sp_actor_crash(sys, a, code);
            } else {
                /* méthode terminée normalement : l'acteur est DEAD */
                sp_actor_destroy(sys, a);
            }
        }
        if (!progress) {
            break; /* plus aucun message en attente */
        }
    }

    if (sys->has_crash) {
        return SP_SCHED_CRASH;
    }
    if (turn >= SP_SCHED_TURN_MAX) {
        return SP_SCHED_LIMIT;
    }
    /* Acteur encore RUNNING avec une mailbox vide = bloqué en fin de
     * run -> SP_ERR_LIMIT (docs/grammar.md §8). */
    {
        SpActorId id;
        for (id = 1; id <= SP_ACTOR_MAX; id++) {
            SpActor *a = sp_registry_get(&sys->reg, id);
            if (a != NULL && a->state == SP_ACTOR_RUNNING) {
                return SP_SCHED_LIMIT;
            }
        }
    }
    return SP_SCHED_OK;
}
