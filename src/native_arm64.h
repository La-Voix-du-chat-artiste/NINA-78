/* native_arm64.h — CP-68 : traduction du bytecode NINA-78 en code
 * machine aarch64 (Apple Silicon), DISCOVERY §37 étape 2.
 *
 * Stratégie : traduire le programme top-level opcode par opcode ;
 * tout opcode hors du sous-ensemble chaud -> traduction refusée
 * (retour false) et l'appelant retombe sur la VM bytecode (bcvm.c).
 * Les opérandes vivent en mémoire (pile SpValue), seuls les registres
 * scratch x9-x15 sont utilisés ; aucune sémantique ne change.
 */
#ifndef SP_NATIVE_ARM64_H
#define SP_NATIVE_ARM64_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "arena.h"
#include "codegen.h"
#include "diag.h"
#include "resolve.h"
#include "value.h"

/* Contexte partagé avec le code généré (offsets fixes, x0 à l'appel). */
typedef struct N64Ctx {
    SpValue *stack;      /* offset 0  : pile opérandes (16 octets/valeur) */
    size_t sp;           /* offset 8  : nombre de valeurs empilées        */
    size_t stack_cap;    /* offset 16                                     */
    SpValue *locals;     /* offset 24 : slots locaux top-level             */
    size_t locals_cap;   /* offset 32                                     */
    uint64_t steps;      /* offset 40 : compteur (sauts arrière)           */
    uint64_t max_steps;  /* offset 48                                     */
    int fallback;        /* offset 56 : 1 -> relancer dans la VM bytecode  */
} N64Ctx;

/* Traduit et exécute le top-level de `bc` en aarch64 natif.
 * Retourne : 0 = exécuté nativement, 1 = sous-ensemble non supporté
 * (traduction refusée), 2 = fallback demandé à l'exécution.
 * En cas d'erreur diag, retourne 3 et remplit diag. */
int sp_native_arm64_run(SpArena *arena, SpDiag *diag, const SpBytecode *bc,
                        const SpProgram *prog, uint64_t max_steps);

#endif
