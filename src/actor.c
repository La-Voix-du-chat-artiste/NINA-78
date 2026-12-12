/* actor.c — cycle de vie des acteurs (CP-17) et exécution (CP-20). */
#include "actor.h"

#include <string.h>

#include "bcvm.h"
#include "eval.h"
#include "graph.h" /* ISS-059 : unregister des graphes de l'arène acteur */

bool sp_actor_system_init(SpActorSystem *sys, SpVm *supervisor)
{
    size_t i;

    if (sys == NULL || supervisor == NULL) {
        return false;
    }
    sys->supervisor_vm = supervisor;
    sys->shared_ast = NULL; /* renseigné par embed.c après resolve (CP-51) */
    sys->shared_prog = NULL;
    sys->pool = sp_arena_alloc_array(&supervisor->arena, SP_ACTOR_MAX,
                                     sizeof(SpActor));
    if (sys->pool == NULL) {
        return false;
    }
    memset(sys->pool, 0, SP_ACTOR_MAX * sizeof(SpActor));
    for (i = 0; i < SP_ACTOR_MAX; i++) {
        sys->pool[i].id = SP_ACTOR_ID_NONE;
        sys->pool[i].state = SP_ACTOR_DEAD;
    }
    sp_registry_init(&sys->reg);
    if (!sp_mailbox_init(&sys->supervisor, &supervisor->arena,
                         SP_MAILBOX_CAP)) {
        return false;
    }
    sys->has_crash = false;
    sys->first_crash = SP_ERR_NONE;
    sys->io_reactor = supervisor->opts.io_reactor; /* CP-53 */
    sys->threads = supervisor->opts.threads;       /* CP-54 step 4 */
    if (pthread_mutex_init(&sys->lock, NULL) != 0) {
        return false;
    }
    return true;
}

/* CP-26 — partie commune des deux spawn : trouve un slot libre du
 * pool, initialise la VM + la mailbox privées, enregistre l'acteur.
 * Les champs de mode (classe/méthode ou bloc) sont remis à zéro ici. */
static SpActor *spawn_common(SpActorSystem *sys, const SpVmOptions *opts,
                             const char *source_path)
{
    size_t i;
    SpActor *a;

    if (sys == NULL || sys->pool == NULL || source_path == NULL) {
        return NULL;
    }
    for (i = 0; i < SP_ACTOR_MAX; i++) {
        a = &sys->pool[i];
        if (a->state == SP_ACTOR_DEAD && a->id == SP_ACTOR_ID_NONE) {
            /* CP-50 : arène privée de l'acteur limitée à
             * --actor-heap-bytes si positionné (DISCOVERY.md §24.6) */
            SpVmOptions aopts;
            const SpVmOptions *eff = opts;

            if (eff == NULL) {
                static const SpVmOptions k_defaults = {
                    SP_CONTRACTS_ALL, SP_DEFAULT_HEAP_BYTES,
                    SP_DEFAULT_HEAP_MAX_BYTES, 0, 0,
                    SP_DEFAULT_MAX_CALL_DEPTH, SP_DEFAULT_MAX_STEPS, false,
                    false, 1, 0, NULL, false
                };

                eff = &k_defaults;
            }
            aopts = *eff;
            if (aopts.actor_heap_bytes > 0) {
                aopts.heap_bytes = aopts.actor_heap_bytes;
                /* CP-64 : plafond strict par acteur (pas de croissance
                 * auto au-delà de --actor-heap-bytes). */
                aopts.heap_max_bytes = aopts.actor_heap_bytes;
            }
            /* CP-57 phase 2 : arène jeune de l'acteur (seuil GC). */
            a->gc_threshold = aopts.actor_gc_bytes > 0
                                  ? aopts.actor_gc_bytes
                                  : (size_t)1024 * 1024;
            if (a->gc_threshold > aopts.heap_bytes) {
                a->gc_threshold = aopts.heap_bytes;
            }
            a->gc_cycles = 0;
            a->gc_freed_bytes = 0;
            if (!sp_arena_init(&a->young, a->gc_threshold)) {
                return NULL;
            }
            if (!sp_vm_init(&a->vm, &aopts, source_path)) {
                sp_arena_destroy(&a->young);
                return NULL;
            }
            if (!sp_mailbox_init(&a->mailbox, &a->vm.arena,
                                 SP_MAILBOX_CAP)) {
                sp_vm_destroy(&a->vm);
                return NULL;
            }
            a->id = sp_registry_add(&sys->reg, a);
            if (a->id == SP_ACTOR_ID_NONE) {
                sp_mailbox_destroy(&a->mailbox);
                sp_vm_destroy(&a->vm);
                return NULL;
            }
            a->class_name[0] = '\0';
            a->method_name[0] = '\0';
            a->block_node = SP_NODE_INVALID;
            a->prepared = false;
            a->state = SP_ACTOR_RUNNING;
            a->wait_fd = -1; /* CP-53 */
            a->wait_events = 0;
            a->has_pending = false;
            a->msg_owned = false; /* CP-57 phase 1 */
            return a;
        }
    }
    return NULL; /* SP_ACTOR_MAX atteint */
}

SpActor *sp_actor_spawn(SpActorSystem *sys, const SpVmOptions *opts,
                        const char *source_path, const char *class_name,
                        const char *method_name)
{
    SpActor *a;

    if (class_name == NULL || method_name == NULL ||
        strlen(class_name) >= SP_ACTOR_NAME_MAX ||
        strlen(method_name) >= SP_ACTOR_NAME_MAX) {
        return NULL;
    }
    a = spawn_common(sys, opts, source_path);
    if (a == NULL) {
        return NULL;
    }
    (void)strcpy(a->class_name, class_name);
    (void)strcpy(a->method_name, method_name);
    /* message « start » : déclenche le premier tour du scheduler */
    if (!sp_mailbox_push(&a->mailbox, sp_value_int(0))) {
        sp_actor_destroy(sys, a);
        return NULL;
    }
    return a;
}

/* CP-26 — acteur-bloc : pas de message « start », le premier message
 * déposé (par Array#each) est le paramètre du bloc. */
SpActor *sp_actor_spawn_block(SpActorSystem *sys, const SpVmOptions *opts,
                              const char *source_path, SpNodeId block_node)
{
    SpActor *a;

    if (block_node == SP_NODE_INVALID) {
        return NULL;
    }
    a = spawn_common(sys, opts, source_path);
    if (a == NULL) {
        return NULL;
    }
    a->block_node = block_node;
    return a;
}

void sp_actor_destroy(SpActorSystem *sys, SpActor *actor)
{
    if (sys == NULL || actor == NULL || actor->state == SP_ACTOR_DEAD) {
        return;
    }
    sp_registry_remove(&sys->reg, actor->id);
    sp_mailbox_destroy(&actor->mailbox);
    sp_arena_destroy(&actor->young); /* CP-57 phase 2 */
    sp_graph_unregister_arena(&actor->vm.arena); /* ISS-059 */
    sp_vm_destroy(&actor->vm);
    actor->id = SP_ACTOR_ID_NONE;
    actor->state = SP_ACTOR_DEAD;
}

void sp_actor_crash(SpActorSystem *sys, SpActor *actor, SpErrorCode code)
{
    if (sys == NULL || actor == NULL || actor->state != SP_ACTOR_RUNNING) {
        return;
    }
    /* Conserve le diagnostic avant de détruire la VM. */
    actor->crash_diag = actor->vm.diag;
    if (!sys->has_crash) {
        sys->has_crash = true;
        sys->first_crash = code;
        sys->first_crash_diag = actor->crash_diag;
    }
    /* Notification au superviseur (mieux effort : mailbox pleine
     * n'empêche pas le crash). */
    (void)sp_mailbox_push(&sys->supervisor, sp_value_int((int64_t)code));
    sp_actor_destroy(sys, actor);
}

void sp_actor_system_destroy(SpActorSystem *sys)
{
    size_t i;

    if (sys == NULL || sys->pool == NULL) {
        return;
    }
    for (i = 0; i < SP_ACTOR_MAX; i++) {
        if (sys->pool[i].state == SP_ACTOR_RUNNING) {
            sp_actor_destroy(sys, &sys->pool[i]);
        }
    }
    sp_mailbox_destroy(&sys->supervisor);
    (void)pthread_mutex_destroy(&sys->lock); /* CP-54 */
    sys->pool = NULL;
}

/* CP-20 — hook du scheduler : prépare la VM de l'acteur une fois, puis
 * exécute sa méthode d'instance. */
bool sp_actor_step(SpActorSystem *sys, SpActor *actor, SpValue message)
{
    SpEvalLimits limits;

    (void)message; /* le message dépilé est le simple déclencheur */
    if (sys == NULL || actor == NULL || actor->state != SP_ACTOR_RUNNING) {
        return false;
    }
    /* CP-54 (step 1) : budget de pas PAR MESSAGE — un acteur ne peut pas
     * monopoliser le scheduler au-delà de SP_ACTOR_STEP_BUDGET pas, même
     * avec --max-steps=0 (illimité) au niveau programme. */
    if (actor->vm.opts.max_steps == 0 ||
        actor->vm.opts.max_steps > SP_ACTOR_STEP_BUDGET) {
        actor->vm.opts.max_steps = SP_ACTOR_STEP_BUDGET;
    }
    /* CP-43 : contexte bytecode attaché -> exécute le bytecode partagé
     * au lieu de re-parser la source dans la VM de l'acteur. */
    if (sp_bc_attached()) {
        limits.max_steps = actor->vm.opts.max_steps;
        limits.max_call_depth = actor->vm.opts.max_call_depth;
        limits.contracts_disabled =
            actor->vm.opts.contracts == SP_CONTRACTS_OFF;
        if (actor->block_node != SP_NODE_INVALID) {
            return sp_bc_run_block(&actor->vm.arena, &actor->vm.diag,
                                   sp_bc_current(), sp_bc_prog_current(),
                                   &limits, actor->block_node, message,
                                   sys, actor);
        }
        return sp_bc_run_actor(&actor->vm.arena, &actor->vm.diag,
                               sp_bc_current(), sp_bc_prog_current(),
                               &limits, actor->class_name,
                               actor->method_name, sys, actor);
    }
    /* CP-51 (DISCOVERY.md §25) : en mode AST, l'acteur partage l'AST et
     * le programme résolus du superviseur (read-only après resolve) au
     * lieu de re-parser la source dans son arène — gain mémoire majeur
     * sur les spawns massifs (each). Aucun acteur n'écrit dans l'AST. */
    if (sys->shared_ast != NULL && sys->shared_prog != NULL) {
        limits.max_steps = actor->vm.opts.max_steps;
        limits.max_call_depth = actor->vm.opts.max_call_depth;
        limits.contracts_disabled =
            actor->vm.opts.contracts == SP_CONTRACTS_OFF;
        actor->vm.actor_sys = sys;
        actor->vm.current_actor = actor;
        /* const cast : l'éval traite l'AST/programme comme read-only
         * (seul le resolver les mutute, exécuté une fois côté superviseur) */
        if (actor->block_node != SP_NODE_INVALID) {
            return sp_eval_run_block(&actor->vm.arena, &actor->vm.diag,
                                     (SpAst *)sys->shared_ast,
                                     (SpProgram *)sys->shared_prog,
                                     &limits, actor->block_node, message,
                                     sys, actor);
        }
        return sp_eval_run_actor(&actor->vm.arena, &actor->vm.diag,
                                 (SpAst *)sys->shared_ast,
                                 (SpProgram *)sys->shared_prog, &limits,
                                 actor->class_name, actor->method_name,
                                 sys, actor);
    }
    if (!actor->prepared) {
        if (!sp_vm_read_file(&actor->vm, actor->vm.source_path)) {
            return false;
        }
        if (!sp_ast_init(&actor->ast, &actor->vm.arena)) {
            sp_vm_set_error(&actor->vm, SP_ERR_INTERNAL, 0, 0,
                            "initialisation de l'AST impossible");
            return false;
        }
        if (!sp_vm_parse(&actor->vm, &actor->ast, &actor->program) ||
            !sp_vm_resolve(&actor->vm, &actor->ast, actor->program,
                           &actor->prog)) {
            return false;
        }
        actor->prepared = true;
    }
    limits.max_steps = actor->vm.opts.max_steps;
    limits.max_call_depth = actor->vm.opts.max_call_depth;
    limits.contracts_disabled =
        actor->vm.opts.contracts == SP_CONTRACTS_OFF;
    actor->vm.actor_sys = sys;
    actor->vm.current_actor = actor;
    /* CP-26 : acteur-bloc -> le message dépilé est le paramètre du
     * bloc ; sinon mode méthode CP-20 (message = simple déclencheur). */
    if (actor->block_node != SP_NODE_INVALID) {
        return sp_eval_run_block(&actor->vm.arena, &actor->vm.diag,
                                 &actor->ast, &actor->prog, &limits,
                                 actor->block_node, message, sys, actor);
    }
    return sp_eval_run_actor(&actor->vm.arena, &actor->vm.diag, &actor->ast,
                             &actor->prog, &limits, actor->class_name,
                             actor->method_name, sys, actor);
}
