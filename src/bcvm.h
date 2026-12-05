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

/* CP-43 : idem + superviseur d'acteurs (opcodes OP_ACTOR_*). */
bool sp_bc_run_ex(SpArena *arena, SpDiag *diag, SpBytecode *bc,
                  SpProgram *prog, const SpEvalLimits *limits,
                  SpActorSystem *actors);

/* CP-43 : attache le contexte bytecode pour que le scheduler des
 * acteurs exécute du bytecode (au lieu de re-parser la source). */
void sp_bc_attach(const SpBytecode *bc, const SpProgram *prog);
bool sp_bc_attached(void);
const SpBytecode *sp_bc_current(void);
const SpProgram *sp_bc_prog_current(void);
/* CP-43 : nombre de paramètres du bloc dont le corps est à `pc`. */
uint32_t sp_bc_block_param_count(const SpBytecode *bc, uint32_t pc);
/* CP-43 : nombre de locales (hors paramètres) du même bloc. */
uint32_t sp_bc_block_local_count(const SpBytecode *bc, uint32_t pc);

/* CP-43 : exécute une méthode / un bloc en VM d'acteur (bytecode). */
bool sp_bc_run_actor(SpArena *arena, SpDiag *diag, const SpBytecode *bc,
                     const SpProgram *prog, const SpEvalLimits *limits,
                     const char *class_name, const char *method_name,
                     SpActorSystem *sys, SpActor *actor);
bool sp_bc_run_block(SpArena *arena, SpDiag *diag, const SpBytecode *bc,
                     const SpProgram *prog, const SpEvalLimits *limits,
                     uint32_t block_pc, SpValue message,
                     SpActorSystem *sys, SpActor *actor);

#endif
