/* llvmaot.h — CP-81 : backend LLVM AOT depuis le bytecode
 * (DISCOVERY.md §50, plans/LLVM_CODING_PLAN.md).
 *
 * sp_llvmaot_emit() traduit les méthodes éligibles du bytecode en IR
 * LLVM (.ll) : une fonction par méthode, même signature que le pont AOT
 * (SpAotFn), appelant les helpers runtime C (sp_aot_*, sp_rt_*).
 * `NINA-78 compile --llvm` écrit le .ll puis appelle clang -O3.
 * Build optionnel : make NINA78_LLVM=1.
 */
#ifndef SP_LLVMAOT_H
#define SP_LLVMAOT_H

#include <stdbool.h>
#include <stddef.h>

#include "aot.h"
#include "arena.h"
#include "bcvm.h"
#include "resolve.h"

/* Émet l'IR LLVM pour les méthodes éligibles de `bc`.
 * hot_only : seules les méthodes avec boucle while (comme --aot=hot).
 * Retourne le code .ll (arène) ; false si arène saturée.
 * out_entries / out_count : table SpAotMethod équivalente (noms C des
 * fonctions LLVM) à enregistrer via sp_aot_register. */
bool sp_llvmaot_emit(SpArena *arena, const SpBytecode *bc,
                     const SpProgram *prog, bool hot_only, char **out_ll,
                     size_t *out_len, SpAotMethod **out_entries,
                     size_t *out_count);

/* Runtime appelé par l'IR généré (exporté, linké depuis libNINA-78.a). */
SpValue sp_rt_arith(SpArena *a, int64_t op, SpValue x, SpValue y);
SpValue sp_rt_cmp(SpArena *a, int64_t op, SpValue x, SpValue y);
SpValue sp_rt_int(int64_t v);
SpValue sp_rt_float(double v);
SpValue sp_rt_bool(int v);
SpValue sp_rt_send(SpArena *a, SpValue recv, const char *name,
                    const SpValue *args, int64_t argc);

#endif /* SP_LLVMAOT_H */
