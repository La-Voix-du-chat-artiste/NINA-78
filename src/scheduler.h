/* scheduler.h — ordonnancement coopératif déterministe (CP-19).
 *
 * Un seul thread OS : les acteurs s'exécutent à tour de rôle, par id
 * croissant, quand leur mailbox contient un message. Aucun parallélisme,
 * aucun mutex, aucun flag de thread (DISCOVERY.md §15). Déterminisme
 * total : aucun appel à rand/temps, l'ordre dépend uniquement des ids
 * et du contenu des mailboxes.
 */
#ifndef SP_SCHEDULER_H
#define SP_SCHEDULER_H

#include <stdbool.h>

#include "actor.h"
#include "config.h"
#include "value.h"

/* Hook d'exécution d'un pas d'acteur (branché sur l'évaluateur en
 * CP-20) : reçoit le message dépilé de la mailbox de l'acteur.
 * true = pas OK ; false = crash de l'acteur (code lu dans
 * actor->vm.diag, ou SP_ERR_INTERNAL si aucun diagnostic). */
typedef bool (*SpActorStepFn)(SpActorSystem *sys, SpActor *actor,
                              SpValue message);

typedef enum {
    SP_SCHED_OK,     /* tous les acteurs terminés proprement */
    SP_SCHED_CRASH,  /* au moins un crash : sys->first_crash fait foi */
    SP_SCHED_LIMIT   /* SP_SCHED_TURN_MAX atteint, ou acteur bloqué sur
                        une mailbox vide en fin de run (SP_ERR_LIMIT) */
} SpSchedStatus;

/* Boucle principale : tant qu'un acteur RUNNING a un message en attente,
 * dépiler un message et exécuter un pas (budget implicite par tour).
 * Retourne SP_SCHED_CRASH si un acteur a crashé (les autres continuent
 * jusqu'à épuisement), SP_SCHED_LIMIT si le nombre de tours max est
 * atteint ou si un acteur reste bloqué, sinon SP_SCHED_OK. */
SpSchedStatus sp_scheduler_run(SpActorSystem *sys, SpActorStepFn step);

#endif /* SP_SCHEDULER_H */
