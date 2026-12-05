/* bcfile.h — CP-40 : sérialisation du bytecode (.nbc).
 *
 * Format binaire : magic "NBC1", puis tables (noms, classes, méthodes,
 * code, constantes chaînes, debug). sp_bc_load reconstruit un SpProgram
 * équivalent dans l'arène pour que sp_bc_run puisse exécuter.
 */
#ifndef SP_BCFILE_H
#define SP_BCFILE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "arena.h"
#include "codegen.h"
#include "diag.h"
#include "resolve.h"

/* Écrit bc + prog dans `path`. false -> SP_ERR_IO. */
bool sp_bc_save(const char *path, const SpBytecode *bc,
                const SpProgram *prog, SpDiag *diag);

/* Charge un .nbc : remplit bc et prog (prog->names reconstruit).
 * false -> diagnostic dans diag. */
bool sp_bc_load(SpArena *arena, const char *path, SpBytecode *bc,
                SpProgram *prog, SpDiag *diag);

#endif
