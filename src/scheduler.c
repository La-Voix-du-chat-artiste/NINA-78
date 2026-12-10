/* scheduler.c — ordonnancement coopératif déterministe (CP-19). */
#include "scheduler.h"

#include "graph.h" /* CP-66 : checkpoint des graphes persistants */
#include <poll.h>
#include <pthread.h>
#include <sched.h>
#include <stdlib.h>

/* CP-53 : au moins un acteur est-il suspendu sur IO ? */
static bool reactor_has_waiting(SpActorSystem *sys)
{
    SpActorId id;
    for (id = 1; id <= SP_ACTOR_MAX; id++) {
        SpActor *a = sp_registry_get(&sys->reg, id);
        if (a != NULL && a->state == SP_ACTOR_RUNNING && a->wait_fd >= 0) {
            return true;
        }
    }
    return false;
}

/* CP-53 (--io=reactor) : poll() de tous les acteurs suspendus sur IO.
 * Retourne true si au moins un fd est prêt (le message en attente de
 * l'acteur est remis en tête de mailbox). */
static bool reactor_poll_once(SpActorSystem *sys)
{
    struct pollfd pfds[SP_ACTOR_MAX];
    SpActor *owners[SP_ACTOR_MAX];
    size_t n = 0;
    size_t i;
    int rc;
    bool ready = false;
    SpActorId id;

    for (id = 1; id <= SP_ACTOR_MAX && n < SP_ACTOR_MAX; id++) {
        SpActor *a = sp_registry_get(&sys->reg, id);
        if (a != NULL && a->state == SP_ACTOR_RUNNING && a->wait_fd >= 0) {
            pfds[n].fd = a->wait_fd;
            pfds[n].events = a->wait_events;
            pfds[n].revents = 0;
            owners[n] = a;
            n++;
        }
    }
    if (n == 0) {
        return false;
    }
    rc = poll(pfds, (nfds_t)n, 250);
    if (rc <= 0) {
        return false; /* timeout ou EINTR : aucun progrès ce tour */
    }
    for (i = 0; i < n; i++) {
        if (pfds[i].revents != 0 && owners[i]->has_pending) {
            (void)sp_mailbox_push_front(&owners[i]->mailbox,
                                        owners[i]->pending_msg);
            owners[i]->has_pending = false;
            owners[i]->wait_fd = -1;
            owners[i]->wait_events = 0;
            ready = true;
        }
    }
    return ready;
}

/* CP-54 step 4 : pool de workers OS (--threads=N). Chaque worker
 * dépile un message sous le mutex, exécute le pas HORS mutex (arène
 * privée par acteur), puis détruit/crash sous mutex. L'AST partagé
 * reste read-only. Non déterministe (ordre = timing). */
typedef struct {
    SpActorSystem *sys;
    SpActorStepFn step;
} SpWorkerArg;

static void *worker_main(void *p)
{
    SpWorkerArg *w = p;
    SpActorSystem *sys = w->sys;

    for (;;) {
        SpActor *a = NULL;
        SpValue msg;
        SpActorId id;

        pthread_mutex_lock(&sys->lock);
        for (id = 1; id <= SP_ACTOR_MAX; id++) {
            SpActor *cand = sp_registry_get(&sys->reg, id);
            if (cand != NULL && cand->state == SP_ACTOR_RUNNING &&
                sp_mailbox_pop(&cand->mailbox, &msg)) {
                a = cand;
                break;
            }
        }
        if (a == NULL) {
            /* plus de message : terminé si plus aucun acteur vivant */
            bool alive = false;
            for (id = 1; id <= SP_ACTOR_MAX; id++) {
                SpActor *cand = sp_registry_get(&sys->reg, id);
                if (cand != NULL && cand->state == SP_ACTOR_RUNNING) {
                    alive = true;
                    break;
                }
            }
            pthread_mutex_unlock(&sys->lock);
            if (!alive) {
                break;
            }
            sched_yield();
            continue;
        }
        pthread_mutex_unlock(&sys->lock);

        if (!w->step(sys, a, msg)) {
            SpErrorCode code;
            pthread_mutex_lock(&sys->lock);
            code = a->vm.diag.has_error ? a->vm.diag.code : SP_ERR_INTERNAL;
            if (sys->io_reactor && a->state == SP_ACTOR_RUNNING &&
                code == SP_ERR_WOULDBLOCK && a->wait_fd >= 0) {
                a->pending_msg = msg;
                a->has_pending = true;
                a->vm.diag.has_error = false;
                a->vm.diag.code = SP_ERR_NONE;
                pthread_mutex_unlock(&sys->lock);
                continue;
            }
            sp_actor_crash(sys, a, code);
            pthread_mutex_unlock(&sys->lock);
        } else {
            pthread_mutex_lock(&sys->lock);
            sp_actor_destroy(sys, a);
            pthread_mutex_unlock(&sys->lock);
        }
    }
    return NULL;
}

static SpSchedStatus scheduler_run_parallel(SpActorSystem *sys,
                                            SpActorStepFn step)
{
    size_t n = sys->threads;
    size_t i;
    pthread_t *tids;
    SpWorkerArg arg;
    SpSchedStatus rc = SP_SCHED_OK;

    if (n <= 1) {
        return SP_SCHED_LIMIT; /* appelant retombe sur le séquentiel */
    }
    /* CP-54 : pas de malloc hors arène (make check-alloc) — le tableau
     * des tids vit dans l'arène du superviseur. */
    tids = sp_arena_alloc_array(&sys->supervisor_vm->arena, n,
                                sizeof(pthread_t));
    if (tids == NULL) {
        return SP_SCHED_LIMIT;
    }
    arg.sys = sys;
    arg.step = step;
    for (i = 0; i < n; i++) {
        if (pthread_create(&tids[i], NULL, worker_main, &arg) != 0) {
            n = i;
            break;
        }
    }
    for (i = 0; i < n; i++) {
        (void)pthread_join(tids[i], NULL);
    }
    sp_graph_checkpoint_all(); /* CP-66 */
    if (sys->has_crash) {
        rc = SP_SCHED_CRASH;
    } else {
        SpActorId id;
        for (id = 1; id <= SP_ACTOR_MAX; id++) {
            SpActor *a = sp_registry_get(&sys->reg, id);
            if (a != NULL && a->state == SP_ACTOR_RUNNING) {
                rc = SP_SCHED_LIMIT;
                break;
            }
        }
    }
    return rc;
}

SpSchedStatus sp_scheduler_run(SpActorSystem *sys, SpActorStepFn step)
{
    if (sys != NULL && sys->threads > 1) {
        return scheduler_run_parallel(sys, step); /* CP-54 step 4 */
    }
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
                /* CP-53 : yield coopératif (--io=reactor) — l'acteur
                 * n'est PAS crashé : son message est mis de côté et
                 * re-joué quand son fd sera prêt (reactor_poll_once). */
                if (sys->io_reactor && a->state == SP_ACTOR_RUNNING &&
                    a->vm.diag.has_error &&
                    a->vm.diag.code == SP_ERR_WOULDBLOCK &&
                    a->wait_fd >= 0) {

                    a->pending_msg = msg;
                    a->has_pending = true;
                    a->vm.diag.has_error = false;
                    a->vm.diag.code = SP_ERR_NONE;
                    continue;
                }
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
            /* CP-53 : aucun message en attente — si des acteurs sont
             * suspendus sur IO (reacteur), attendre leurs fds ; un
             * timeout poll() n'arrête pas la boucle (TURN_MAX borne). */
            if (sys->io_reactor && reactor_has_waiting(sys)) {
                (void)reactor_poll_once(sys);
                continue;
            }
            break; /* plus aucun message en attente */
        }
        /* CP-57 phase 2 : cycle GC de l'arène JEUNE par acteur, en fin
         * de tour. Sûr uniquement si la mailbox de l'acteur est vide
         * (les messages non consommés pointent dans l'arène jeune) et
         * qu'aucun message n'est en attente de re-jeu (reactor). */
        for (id = 1; id <= SP_ACTOR_MAX; id++) {
            SpActor *a = sp_registry_get(&sys->reg, id);
            if (a != NULL && a->state == SP_ACTOR_RUNNING &&
                sp_mailbox_is_empty(&a->mailbox) && !a->has_pending) {
                if (sp_arena_used_bytes(&a->young) >= a->gc_threshold) {
                    a->gc_freed_bytes += sp_arena_used_bytes(&a->young);
                    a->gc_cycles++;
                    sp_arena_destroy(&a->young);
                    (void)sp_arena_init(&a->young, a->gc_threshold);
                }
                /* CP-57 phase 3 : mark-sweep conservateur de l'arène
                 * PRINCIPALE de l'acteur (mailbox vide = point sûr,
                 * hors pas d'évaluation). Racines externes : source
                 * et slots de mailbox (structures hors arène). */
                if (sp_arena_used_bytes(&a->vm.arena) >= a->gc_threshold) {
                    const void *roots[2];
                    roots[0] = a->vm.source;
                    roots[1] = a->mailbox.slots;
                    a->gc_freed_bytes += sp_arena_gc(&a->vm.arena, roots, 2);
                    a->gc_cycles++;
                }
            }
        }
    }

    /* CP-66 : dernier acteur terminé -> checkpoint des graphes
     * persistants dirty (snapshot + WAL tronqué). */
    sp_graph_checkpoint_all();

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
