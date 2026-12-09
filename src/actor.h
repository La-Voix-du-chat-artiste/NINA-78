/* actor.h — cycle de vie des acteurs (CP-17).
 *
 * Un acteur = une SpVm privée (donc une arène privée) + une mailbox
 * d'entrée privée. Aucune mémoire partagée entre acteurs : les messages
 * sont des valeurs copiées en profondeur dans l'arène de la cible
 * (CP-18). Crash isolé : l'acteur est détruit, son diagnostic est
 * conservé, et le code du premier crash est notifié au superviseur.
 */
#ifndef SP_ACTOR_H
#define SP_ACTOR_H

#include <stdbool.h>
#include <pthread.h>

#include "config.h"
#include "ast.h"
#include "diag.h"
#include "mailbox.h"
#include "resolve.h"
#include "vm.h"

typedef enum {
    SP_ACTOR_RUNNING,
    SP_ACTOR_DEAD
} SpActorState;

/* Noms bornés pour désigner la classe/méthode de l'acteur (CP-20). */
#define SP_ACTOR_NAME_MAX ((size_t)128)

struct SpActor {
    SpActorId id;
    SpVm vm;                /* VM et arène privées */
    SpMailbox mailbox;      /* messages en attente, arène de l'acteur */
    SpActorState state;
    SpDiag crash_diag;      /* diagnostic conservé si crash (state DEAD) */
    /* CP-20 : méthode à exécuter = méthode d'instance de cette classe. */
    char class_name[SP_ACTOR_NAME_MAX];
    char method_name[SP_ACTOR_NAME_MAX];
    /* CP-26 : acteur-bloc — exécute le littéral de bloc `block_node`
     * (SP_NODE_INVALID = mode méthode CP-20). L'id de noeud est stable
     * entre arènes : chaque VM re-parse la même source de façon
     * déterministe, donc le noeud existe aussi dans la VM de l'acteur. */
    SpNodeId block_node;
    bool prepared;          /* source lu/parsé/résolu dans la VM acteur */
    SpAst ast;
    SpProgram prog;
    SpNodeId program;
    /* CP-53 (--io=reactor) : acteur suspendu sur IO non bloquante.
     * wait_fd >= 0 = descripteur surveillé par le poll() du scheduler ;
     * le message interrompu est conservé dans pending_msg et remis en
     * tête de mailbox quand le fd est prêt. */
    int wait_fd;
    short wait_events;      /* POLLIN / POLLOUT */
    SpValue pending_msg;
    bool has_pending;
    /* CP-57 phase 1 (ACTOR_GC_CODING_PLAN.md §2) : true si le message
     * de la mailbox a été transféré SANS deep-copy (propriété one-shot,
     * ACTOR_GC_CODING_PLAN §0.4). Sûr uniquement pour les scalaires
     * (nil/bool/int/decimal, copiés par valeur) : les conteneurs
     * (string/array/hash) restent deep-copiés car le superviseur en
     * conserve la référence (règle d'isolation DISCOVERY.md §25.2). */
    bool msg_owned;
    /* CP-57 phase 2 (ACTOR_GC_CODING_PLAN.md §3) : arène JEUNE de
     * l'acteur — les messages entrants (deep-copy) y sont déposés ;
     * à chaque actor_receive le message est promu (deep-copy) dans
     * l'arène principale (vieille). Au tour du scheduler, si la
     * mailbox est vide et aucun message n'est en attente (reactor),
     * l'arène jeune est recyclée : gc_cycles++ et gc_freed_bytes +=.
     * Budget = gc_threshold (--actor-gc-bytes, defaut 1 MiB). */
    SpArena young;
    size_t gc_threshold;
    size_t gc_cycles;
    size_t gc_freed_bytes;
};

/* Superviseur : registre + pool d'acteurs + mailbox de notification.
 * Le pool et la mailbox sont alloués dans l'arène du superviseur. */
typedef struct SpActorSystem {
    SpRegistry reg;
    SpActor *pool;          /* SP_ACTOR_MAX acteurs, arène superviseur */
    SpMailbox supervisor;   /* notifications de crash, arène superviseur */
    SpVm *supervisor_vm;    /* CP-20 : VM du script principal (source/opts) */
    /* CP-51 (DISCOVERY.md §25) : AST + programme résolus du superviseur,
     * partagés read-only par tous les acteurs — l'éval ne mutate jamais
     * l'AST après le resolver, donc aucun acteur n'écrit dedans. */
    const SpAst *shared_ast;
    const SpProgram *shared_prog;
    bool has_crash;
    SpErrorCode first_crash;
    SpDiag first_crash_diag; /* diagnostic du premier crash (CP-20) */
    bool io_reactor;         /* CP-53 : copié depuis opts du superviseur */
    size_t threads;          /* CP-54 step 4 : nb de workers OS (1 = mono) */
    pthread_mutex_t lock;    /* CP-54 : protège registre + mailboxes en
                              * mode --threads=N (les arènes restent privées) */
} SpActorSystem;

/* Initialise le système dans l'arène de la VM superviseur. */
bool sp_actor_system_init(SpActorSystem *sys, SpVm *supervisor);

/* Crée un acteur RUNNING avec sa propre VM/arène (mêmes options que le
 * superviseur), lui dépose un message « start », et l'enregistre.
 * `class_name`/`method_name` désignent la méthode d'instance à exécuter
 * (CP-20). Retourne NULL si SP_ACTOR_MAX atteint ou si l'initialisation
 * de la VM/mailbox échoue. */
SpActor *sp_actor_spawn(SpActorSystem *sys, const SpVmOptions *opts,
                        const char *source_path, const char *class_name,
                        const char *method_name);

/* CP-26 — spawn d'un acteur-bloc : exécute le littéral de bloc
 * `block_node` avec le premier message de sa mailbox comme paramètre
 * (0 param = message ignoré ; 1 param = message ; 2 params = message
 * tableau [élément, index]). AUCUN message « start » n'est déposé : le
 * premier push est le message de travail. Retourne NULL si
 * SP_ACTOR_MAX est atteint ou si l'initialisation échoue. */
SpActor *sp_actor_spawn_block(SpActorSystem *sys, const SpVmOptions *opts,
                              const char *source_path, SpNodeId block_node);

/* Hook du scheduler (CP-19/CP-20) : prépare la VM de l'acteur (lecture,
 * parse, resolve — une fois), puis exécute sa méthode. true = acteur
 * terminé normalement (le scheduler le détruit) ; false = crash (code
 * dans actor->vm.diag). */
bool sp_actor_step(SpActorSystem *sys, SpActor *actor, SpValue message);

/* Détruit un acteur (VM + arène + mailbox) et le retire du registre.
 * Idempotent et sûr sur NULL. */
void sp_actor_destroy(SpActorSystem *sys, SpActor *actor);

/* Crash isolé : l'acteur passe DEAD, son diagnostic est conservé dans
 * crash_diag, le code du premier crash est enregistré et une
 * notification (valeur int du code) est déposée dans la mailbox du
 * superviseur. */
void sp_actor_crash(SpActorSystem *sys, SpActor *actor, SpErrorCode code);

/* Termine le système : détruit tous les acteurs encore RUNNING. */
void sp_actor_system_destroy(SpActorSystem *sys);

#endif /* SP_ACTOR_H */
