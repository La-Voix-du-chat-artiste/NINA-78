/* eval.h — évaluateur arbre-descendant (CP-08, CP-09).
 *
 * Exécute un programme résolu (CP-07) : littéraux, affectations,
 * arithmétique contrôlée, conditions, boucles, builtins minimaux.
 * Règles (CODING_PLAN.md CP-08, docs/grammar.md) :
 *  - le self racine est l'objet principal : aucune méthode utilisateur,
 *    il porte les @ivar du programme ;
 *  - les références sont lues dans les marques du resolver (op/ival) ;
 *    le dispatch de méthode reste dynamique (CP-09) ;
 *  - arithmétique : checked.h uniquement ; division/modulo Ruby ;
 *    tout débordement -> SP_ERR_INTEGER_OVERFLOW, division par zéro
 *    -> SP_ERR_DIVIDE_BY_ZERO ;
 *  - `&&`/`||` court-circuitent et retournent l'opérande ; vérité Ruby
 *    (seuls nil et false sont faux) ;
 *  - compteur de pas (max_steps, 0 = illimité) et profondeur
 *    d'évaluation bornées -> SP_ERR_LIMIT (E-025) ;
 *  - profondeur d'appel bornée par max_call_depth -> SP_ERR_LIMIT ;
 *  - une erreur arrête tout : la suite n'est jamais exécutée
 *    (première erreur gagne dans SpDiag).
 *
 * CP-10 : méthodes natives String/Array via la table unique de
 * builtins.c (length/size/+/== côté String, length/size/push/pop côté
 * Array) ; `String#[]`, l'ordre sur String et `Array#each` restent
 * hors MVP -> SP_ERR_UNSUPPORTED, jamais partiellement exécutés.
 *
 * CP-11 : contrats de méthode exécutés (contract.c) : préconditions
 * (OR entre groupes parent -> enfant, AND interne) AVANT le corps
 * (échec -> SP_ERR_PRECONDITION, corps jamais exécuté), captures
 * `old()` avides par frame, postconditions (AND, `result`/`old`)
 * après le corps (échec -> SP_ERR_POSTCONDITION) ;
 * `limits.contracts_disabled` (--contracts=off) les désactive sans
 * affaiblir les contrôles mémoire.
 *
 * CP-09 : classes, objets, méthodes, héritage. Dispatch dynamique par
 * la chaîne de la classe réelle (`sp_resolve_find_method`) ; `new`
 * alloue puis appelle `initialize` (valeur ignorée, objet jamais
 * publié en cas d'échec) ; `initialize` n'est jamais appelable
 * explicitement. Chaque appel consomme un niveau des deux compteurs :
 *  - `max_call_depth` (option CLI) ;
 *  - la profondeur d'évaluation combinée (expressions + appels,
 *    SP_EVAL_DEPTH_MAX) qui garantit la pile C : la récursion pure est
 *    donc plafonnée à ~520 trames même avec un max_call_depth élevé.
 */
#ifndef SP_EVAL_H
#define SP_EVAL_H

#include <stdbool.h>
#include <stddef.h>

#include "arena.h"
#include "ast.h"
#include "diag.h"
#include "resolve.h"

/* CP-20 — déclarations anticipées (actor.h inclut vm.h). */
typedef struct SpActorSystem SpActorSystem;
typedef struct SpActor SpActor;

/* Type de flux d'une instruction (CP-08 point 5). */
typedef enum {
    SP_FLOW_VALUE = 0,  /* pas de sortie anticipée */
    SP_FLOW_RETURN,     /* return (valeur portée par l'instruction) */
    SP_FLOW_BREAK,      /* break : sort de la boucle englobante */
    SP_FLOW_NEXT        /* next : passe à l'itération suivante */
} SpFlowKind;

typedef struct SpEvalLimits {
    size_t max_steps;      /* pas d'évaluation ; 0 = illimité */
    size_t max_call_depth; /* frames actifs simultanés ; >= 1 */
    bool contracts_disabled; /* CP-11 : --contracts=off (défaut false
                              * = contrats actifs ; n'affaiblit aucun
                              * contrôle mémoire) */
} SpEvalLimits;

/* NB : limits doit être ENTIÈREMENT initialisé (memset recommandé) ;
 * un champ booléen indéterminé est un comportement indéfini. */

/* Exécute le programme résolu. limits == NULL -> défauts de config.h.
 * diag doit être vierge (aucune erreur préexistante) : sinon l'appel
 * échoue sans exécuter, sans écraser le diagnostic.
 * true : programme terminé ; false : diagnostic dans diag. La valeur
 * finale du programme n'est pas publiée (sortie = builtins uniquement). */
bool sp_eval_program(SpArena *arena, SpDiag *diag, SpAst *ast,
                     SpProgram *prog, const SpEvalLimits *limits);

/* CP-20 — attache le contexte acteur à la prochaine évaluation
 * (ordonnancement coopératif mono-thread : contexte de fichier).
 * sys == NULL détache. */
void sp_eval_attach_actors(SpActorSystem *sys, SpActor *current);

/* CP-74 (require) : pose le contexte programme/klasses utilisé par le
 * builtin require (appelé par sp_eval_program et sp_bc_run_ex). */
void sp_eval_set_prog_context(SpProgram *prog, SpClass ***klasses_ptr);
SpProgram *sp_eval_prog_context(void);
SpClass ***sp_eval_klasses_context(void);

/* CP-74 : charge + exécute un fichier source dans prog (require-once). */
bool sp_eval_require(SpArena *arena, SpDiag *diag, SpProgram *prog,
                     SpClass ***klasses_io, const char *path, size_t len);

/* CP-74 : phase chargement (avant le resolve du programme principal) :
 * lit + parse + résout en append + enregistre (require-once). */
bool sp_require_resolve(SpArena *arena, SpDiag *diag, SpProgram *prog,
                        const char *path, size_t len);

/* CP-74 : scan + chargement des require de premier niveau d'un AST. */
bool sp_require_scan_toplevel(SpArena *arena, SpDiag *diag, SpAst *ast,
                             SpNodeId program, SpProgram *prog);

/* CP-20 — exécute la méthode d'instance `method_name` de la classe
 * `class_name` dans une VM d'acteur : instancie la classe et appelle la
 * méthode sur l'instance (self = l'objet). true = méthode terminée ;
 * false = diagnostic dans diag (crash de l'acteur). */
bool sp_eval_run_actor(SpArena *arena, SpDiag *diag, SpAst *ast,
                       SpProgram *prog, const SpEvalLimits *limits,
                       const char *class_name, const char *method_name,
                       SpActorSystem *sys, SpActor *actor);

/* CP-26 — exécute un littéral de bloc dans une VM d'acteur (acteur-bloc
 * spawned par Array#each) : `message` est le paramètre du bloc
 * (0 param = ignoré ; 1 param = message ; >= 2 params = message
 * tableau, liaison positionnelle). true = bloc terminé ; false =
 * diagnostic dans diag (crash de l'acteur). */
bool sp_eval_run_block(SpArena *arena, SpDiag *diag, SpAst *ast,
                       SpProgram *prog, const SpEvalLimits *limits,
                       SpNodeId block_node, SpValue message,
                       SpActorSystem *sys, SpActor *actor);

#endif /* SP_EVAL_H */
