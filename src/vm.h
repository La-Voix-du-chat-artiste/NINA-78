/* vm.h — cycle de vie de la VM, lecture de source, accès diagnostics.
 *
 * Seul header que main.c inclut pour exécuter un programme.
 * Les codes d'erreur et leur mapping sortie sont définis dans diag.h
 * (une seule fois, en phase avec docs/grammar.md §6).
 */
#ifndef SP_VM_H
#define SP_VM_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "arena.h"
#include "ast.h"
#include "config.h"
#include "diag.h"
#include "parser.h"
#include "resolve.h"

typedef enum {
    SP_CONTRACTS_ALL,
    SP_CONTRACTS_OFF
} SpContractsMode;

/* Zero-initialize before setting individual fields. Boolean options are
 * stored as bytes and normalized by sp_vm_init. */
typedef struct SpVmOptions {
    SpContractsMode contracts;
    size_t heap_bytes;      /* >= 1 */
    size_t heap_max_bytes;  /* CP-64 : plafond de croissance auto de
                             * l'arène (>= heap_bytes ; --heap-bytes=N
                             * fige heap_max_bytes = N : plafond strict) */
    size_t actor_heap_bytes; /* CP-50 : 0 = hérite de heap_bytes ; sinon
                              * arène privée de chaque acteur limitée à
                              * N octets (DISCOVERY.md §24.6) */
    size_t actor_gc_bytes;   /* CP-57 phase 2 : 0 = défaut (1 MiB) ; sinon
                              * seuil de l'arène JEUNE par acteur — cycle GC
                              * au tour scheduler quand l'arène jeune
                              * atteint N octets (ACTOR_GC_CODING_PLAN.md) */
    size_t max_call_depth;  /* >= 1 */
    size_t max_steps;       /* 0 = illimité */
    uint8_t dump_ast;       /* normalized 0/1; zero-initialize options */
    uint8_t io_reactor;     /* CP-53 : --io=reactor, sockets non bloquantes
                             * + poll() dans le scheduler (PoC, DISCOVERY §26) */
    size_t threads;         /* CP-54 step 4 : --threads=N, pool de workers
                             * OS pour le scheduler (1 = mono-thread) */
    int prog_argc;          /* CP-75 : arguments CLI après le script */
    char **prog_argv;
    uint8_t infer;          /* CP-80 : --infer, inférence de types par slot
                             * + opcodes spécialisés (DISCOVERY §49) */
} SpVmOptions;

/* CP-20 — feature Actor : contexte acteur attaché à la VM (défini dans
 * actor.h ; déclarations anticipées pour éviter un include circulaire). */
typedef struct SpActorSystem SpActorSystem;
typedef struct SpActor SpActor;

typedef struct SpVm {
    SpVmOptions opts;
    SpArena arena;          /* propriétaire unique de la mémoire */
    SpActorSystem *actor_sys; /* superviseur (NULL si feature inactive) */
    SpActor *current_actor;   /* acteur en cours d'exécution (NULL = main) */
    const char *source_path;
    char *source;           /* alloué dans l'arène par sp_vm_read_file ;
                             * terminé par '\0' (commodité) mais la
                             * longueur qui fait foi est source_len */
    size_t source_len;      /* 0 si non lu (fichier vide autorisé) */
    bool source_loaded;     /* sp_vm_read_file n'accepte qu'un chargement */
    SpDiag diag;
    bool destroyed;
} SpVm;

/* Initialise la VM et son arène. opts peut être NULL (défauts de
 * config.h). Retourne false uniquement si vm ou les options sont
 * inutilisables (heap ou profondeur nuls). */
bool sp_vm_init(SpVm *vm, const SpVmOptions *opts, const char *source_path);

/* Idempotente : libère l'arène (donc le source) et efface les diagnostics.
 *
 * ATTENTION : un appelant qui doit rapporter une erreur lit vm->diag
 * et imprime AVANT destroy. */
void sp_vm_destroy(SpVm *vm);

bool sp_vm_ok(const SpVm *vm);

/* Enregistre la première erreur uniquement (cf. diag.h). */
void sp_vm_set_error(SpVm *vm, SpErrorCode code, uint32_t line, uint32_t col,
                     const char *fmt, ...);

/* Lit le fichier source dans l'arène (sp_vm->source / source_len).
 * Classification des échecs (docs/grammar.md §6) :
 *   - fopen impossible, erreur de lecture, répertoire -> SP_ERR_USAGE
 *   - taille > SP_MAX_SOURCE_BYTES                    -> SP_ERR_LIMIT
 *   - arène saturée / OOM système                     -> SP_ERR_OUT_OF_MEMORY
 * Un fichier vide est accepté (source_len == 0). fclose est appelé sur
 * tous les chemins. */
bool sp_vm_read_file(SpVm *vm, const char *path);
/* CP-32 : source en mémoire (compilateur embarqué). */
bool sp_vm_read_source(SpVm *vm, const char *src);

/* Parse un entier décimal size_t strict : chiffres seuls, non vide,
 * sans signe ni espace, sans dépassement de SIZE_MAX. */
bool sp_parse_size(const char *s, size_t *out);

/* Orchestration parse (CP-06, décision E-022) : initialise le parser
 * sur vm->source et parse tout le programme. ast doit être initialisé
 * (sp_ast_init) sur vm->arena. true : *program_out = SP_NODE_PROGRAM ;
 * false : diagnostic dans vm->diag. */
bool sp_vm_parse(SpVm *vm, SpAst *ast, SpNodeId *program_out);

/* Orchestration resolve (CP-07) : construit les tables sémantiques et
 * marque les noeuds en place. false : diagnostic dans vm->diag. */
bool sp_vm_resolve(SpVm *vm, SpAst *ast, SpNodeId program_node,
                   SpProgram *out);

/* Exécute le programme résolu (CP-08) : expressions, contrôle, builtins
 * minimaux. Sortie programme sur stdout. false : diagnostic dans
 * vm->diag (première erreur gagne ; la suite n'est jamais exécutée). */
bool sp_vm_run(SpVm *vm, SpAst *ast, SpNodeId program, SpProgram *prog);

#endif /* SP_VM_H */
