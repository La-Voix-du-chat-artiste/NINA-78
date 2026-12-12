/* embed.h — CP-32 : exécution d'une source embarquée (compilateur).
 *
 * sp_run_source() est le pipeline complet (init VM -> parse -> resolve
 * -> run -> scheduler acteurs) partagé entre le CLI (main.c) et les
 * exécutables générés par `NINA-78 compile`.
 */
#ifndef SP_EMBED_H
#define SP_EMBED_H

#include "aot.h"
#include "vm.h"

/* Exécute `source` (terminée par '\0') sous le nom `name` (diagnostics).
 * Retourne le code de sortie processus (0 si succès). */
int sp_run_source(const char *source, const char *name,
                  const SpVmOptions *opts, bool dump_ast);

/* CP-79 : idem + table de méthodes AOT C (DISCOVERY §48) enregistrée
 * avant l'exécution ; dispatch_object consulte sp_aot_find(). */
int sp_run_source_aot(const char *source, const char *name,
                      const SpVmOptions *opts, bool dump_ast,
                      const SpAotMethod *aot_table, size_t aot_count);

/* CP-37/38 : idem, mais exécute via le bytecode (codegen + bcvm)
 * quand `bytecode` est true. */
int sp_run_source_mode(const char *source, const char *name,
                       const SpVmOptions *opts, bool dump_ast,
                       bool bytecode);

/* CP-68 : idem + exécution native aarch64 (DISCOVERY §37 étape 2)
 * quand `native_arm64` est true ; retombe sur la VM bytecode si le
 * sous-ensemble traduit est insuffisant. */
int sp_run_source_native(const char *source, const char *name,
                         const SpVmOptions *opts, bool dump_ast,
                         bool bytecode, bool native_arm64);

#endif
