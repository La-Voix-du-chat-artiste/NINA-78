/* bcvm.h — CP-39 : interpréteur de bytecode stack-machine (CP-37).
 *
 * Exécute un SpBytecode produit par sp_codegen_emit() avec la même
 * sémantique que l'évaluateur AST (eval.c). Limites CP-37 :
 * opcodes acteurs et contrats -> SP_ERR_UNSUPPORTED (LIM-047).
 */
#ifndef SP_BCVM_H
#define SP_BCVM_H

#include <stdbool.h>

#include "arena.h"
#include "codegen.h"
#include "diag.h"
#include "eval.h"
#include "resolve.h"

/* Exécute le bytecode. limits == NULL -> défauts. */
bool sp_bc_run(SpArena *arena, SpDiag *diag, SpBytecode *bc,
               SpProgram *prog, const SpEvalLimits *limits);

#endif
