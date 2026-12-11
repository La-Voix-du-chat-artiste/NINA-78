/* builtins.h — méthodes natives (CP-08 : sans récepteur, CP-10 :
 * méthodes de String/Array).
 *
 * Une table unique {name, récepteur, min_arity, max_arity, fn} couvre
 * les deux familles ; l'arité est vérifiée AVANT tout appel de fn
 * (porte de sortie CP-10) : une arité incorrecte produit SP_ERR_ARITY
 * sans exécuter le moindre effet de bord.
 *
 * Sémantique Ruby (comparable à CRuby, docs/grammar.md §7) :
 *  - `puts` : écrit chaque argument suivi de '\n' ; sans argument,
 *    écrit juste '\n' ;
 *  - `print` : écrit chaque argument sans '\n' ; sans argument,
 *    n'écrit rien ;
 *  - conversion en texte (to_s) : nil -> "" (ligne vide pour puts),
 *    true -> "true", false -> "false", entier -> décimal signé,
 *    chaîne -> ses octets (fwrite, jamais fputs : les octets peuvent
 *    contenir '\0', docs CODING_PLAN.md CP-10 point 8) ;
 *  - tableau/objet : pas d'inspect au MVP -> SP_ERR_UNSUPPORTED.
 *
 * Méthodes de récepteur (CP-10) :
 *  - String : length, size (octets utiles), + (concaténation, nouvelle
 *    chaîne) ; == existe via l'opérateur `==` (égalité par octets) ;
 *    les noms d'opérateurs ne peuvent pas suivre '.', il n'y a donc
 *    pas d'entrée `+`/`==`/`[]` dans la table ;
 *  - Array : length, size, push(*valeurs) (variadique, retourne le
 *    récepteur), pop (nil si vide) ; a[i] / a[i] = v passent par
 *    grammar.md §3 (eval.c) : lecture hors plage -> nil, écriture
 *    0..len acceptée (len ajoute en fin), index négatif valide
 *    modifie, tout autre index -> SP_ERR_INDEX ;
 *  - opération non supportée explicite (Array#each) : entrée dédiée
 *    -> SP_ERR_UNSUPPORTED, jamais une exécution partielle ; les
 *    autres noms inconnus -> SP_ERR_NAME (comme un objet) ;
 *  - toute erreur d'écriture -> SP_ERR_IO (première erreur gagne).
 */
#ifndef SP_BUILTINS_H
#define SP_BUILTINS_H

#include <stdbool.h>
#include <stddef.h>

#include "arena.h"
#include "ast.h"
#include "diag.h"
#include "value.h"

/* CP-20 — déclarations anticipées (actor.h). */
typedef struct SpActorSystem SpActorSystem;
typedef struct SpActor SpActor;

/* Statut d'un dispatch de builtin. */
typedef enum {
    SP_BUILTIN_NONE,   /* nom inconnu ou récepteur incompatible */
    SP_BUILTIN_ARITY,  /* arité incorrecte : fn NON appelée, diag posé */
    SP_BUILTIN_DONE    /* fn appelée ; *ok indique le succès (diag posé
                        * en cas d'échec) */
} SpBuiltinStatus;

/* Invoque le builtin `name` (longueur name_len) :
 *  - has_recv == false : builtins sans récepteur (puts, print) ;
 *  - has_recv == true  : méthodes natives du récepteur `recv`
 *    (String/Array uniquement) ; tout autre tag -> SP_BUILTIN_NONE.
 * Les argc arguments sont déjà évalués (ordre source). En cas
 * d'arité incorrecte, la fonction C n'est jamais appelée (diag posé
 * avec la position line/col de l'appel). *out reçoit la valeur de
 * retour (nil pour puts/print).
 *
 * CP-25/CP-26 — `ast` et `block` : AST courant et bloc attaché à
 * l'appel (SP_NODE_INVALID si aucun). Seul `Array#each` consomme un
 * bloc (acteur-par-élément) ; les autres builtins l'ignorent (l'éval
 * refuse un bloc attaché hors each avant le dispatch). */
SpBuiltinStatus sp_builtin_dispatch(SpArena *a, SpDiag *diag,
                                    const char *name, size_t name_len,
                                    bool has_recv, SpValue recv,
                                    const SpValue *args, size_t argc,
                                    uint32_t line, uint32_t col,
                                    SpValue *out, bool *ok,
                                    SpActorSystem *actors,
                                    SpActor *current_actor,
                                    const SpAst *ast, SpNodeId block);

/* Le nom est-il un builtin sans récepteur ? (utilisé par le resolver
 * pour accepter les appels nus `puts`/`print`.) */
bool sp_builtin_exists(const char *name, size_t name_len);

/* CP-75 : arguments CLI du programme (pour le builtin args()). */
void sp_builtins_set_args(int argc, char **argv);

#endif /* SP_BUILTINS_H */
