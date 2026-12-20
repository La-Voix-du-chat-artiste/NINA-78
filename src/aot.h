/* aot.h — CP-79 : AOT C partiel des « hot methods » (DISCOVERY.md §48,
 * plans/AOT_HOT_CODING_PLAN.md).
 *
 * sp_aot_emit() parcourt l'AST résolu et émet du C (chaîne dans l'arène)
 * pour les méthodes « chaudes » : une fonction C par méthode eligible,
 * plus la table d'enregistrement k_aot[]. Le binaire généré appelle
 * sp_run_source_aot() (embed.h) qui enregistre la table ; dispatch_object
 * (eval.c) consulte sp_aot_find() avant toute interprétation.
 */
#ifndef SP_AOT_H
#define SP_AOT_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "arena.h"
#include "ast.h"
#include "resolve.h"
#include "value.h"

/* Signature des fonctions AOT générées : arène du VM, self, args. */
typedef SpValue (*SpAotFn)(SpArena *arena, SpValue self, const SpValue *args,
                          size_t argc);

typedef struct SpAotMethod {
    const char *cls;    /* NUL-terminé (entrée d'intern) */
    const char *method; /* NUL-terminé */
    SpAotFn fn;
} SpAotMethod;

/* Registre global (rempli par le main généré avant sp_run_source_aot). */
void sp_aot_register(const SpAotMethod *table, size_t count);
SpAotFn sp_aot_find(const char *cls, const char *method);

/* Émet le C AOT pour les méthodes eligibles de `prog_node`.
 * hot_only : seules les méthodes contenant une boucle while.
 * Retourne false si arene saturee ; *out_c et *out_len = code C (arene). */
bool sp_aot_emit(SpArena *arena, const SpAst *ast, SpNodeId prog_node,
                 const SpProgram *prog, bool hot_only, char **out_c,
                 size_t *out_len);

/* --- Helpers runtime appelés par le C généré ------------------------- */

SpValue sp_aot_index(SpValue recv, SpValue idx);
void sp_aot_index_set(SpArena *a, SpValue recv, SpValue idx, SpValue v);
int64_t sp_aot_as_int(SpValue v);
double sp_aot_as_double(SpValue v);
int64_t sp_aot_length(SpValue recv);
SpValue sp_aot_push(SpArena *a, SpValue recv, SpValue v);
SpValue sp_aot_pop(SpValue recv);
SpValue sp_aot_swap_with(SpValue recv, SpValue other);
int sp_aot_eq(SpValue a, SpValue b);
int sp_aot_truthy(SpValue v);
SpValue sp_aot_str(SpArena *a, const char *bytes, size_t len);
SpValue sp_aot_array_lit(SpArena *a, const SpValue *items, size_t n);
SpValue sp_aot_puts(SpArena *a, SpValue v);

/* True when a call must use the checked interpreter instead of an AOT
 * helper: graphics values (including bounded nested containers) or any
 * other value whose tag is not safe for the partial AOT helpers. */
bool sp_aot_call_requires_fallback(SpValue self, const SpValue *args,
                                   size_t argc);

/* Conservative graphics guard: once either new reference value exists,
 * generated object calls must use the checked interpreter. */
void sp_aot_note_graphics_value(void);
bool sp_aot_graphics_values_present(void);

#endif /* SP_AOT_H */
