/* config.h — constantes de configuration et valeurs par défaut CLI.
 *
 * Les défauts ici font foi pour `docs/grammar.md` §6 et ISS-006.
 * Toute valeur est un plancher de sûreté : le CLI peut la resserrer,
 * jamais l'élargir au-delà de SIZE_MAX.
 */
#ifndef SP_CONFIG_H
#define SP_CONFIG_H

#include <stddef.h> /* size_t : config.h doit être auto-suffisant */

#define SP_VERSION "0.1.0"

/* Budget d'arène par défaut : 64 MiB, croissance auto jusqu'à 256 MiB
 * (CP-64 : sp_arena_set_max ; --heap-bytes=N fige les deux à N). */
#define SP_DEFAULT_HEAP_BYTES ((size_t)64 * 1024 * 1024)
#define SP_DEFAULT_HEAP_MAX_BYTES ((size_t)256 * 1024 * 1024)

/* Profondeur d'appel/bloc par défaut. */
#define SP_DEFAULT_MAX_CALL_DEPTH ((size_t)2048)

/* Pas d'évaluation par défaut : 0 = illimité (documenté dans --help). */
#define SP_DEFAULT_MAX_STEPS ((size_t)0)

/* Limite de la ligne de diagnostic en octets, suffixe "..." comprise. */
#define SP_ERR_MSG_MAX ((size_t)256)

/* Limite de taille du fichier source (docs/grammar.md : SP_ERR_LIMIT
 * couvre la limite « source »). */
#define SP_MAX_SOURCE_BYTES ((size_t)16 * 1024 * 1024)

/* CP-04 — limites runtime (SP_ERR_LIMIT à l'évaluation) :
 *  - octets d'une chaîne (croissance contrôlée, plafond dur) ;
 *  - éléments d'un tableau ;
 *  - noms internés au total (ivars, classes, méthodes). */
#define SP_MAX_STRING_BYTES SP_MAX_SOURCE_BYTES
#define SP_MAX_ARRAY_LEN ((size_t)4 * 1024 * 1024)
#define SP_MAX_INTERNED_NAMES ((size_t)65536)
#define SP_MAX_IVARS SP_MAX_INTERNED_NAMES

/* CP-05 — limites du lexer (SP_ERR_LIMIT au lexing) :
 *  - taille d'un token individuel (identifiant, chaîne, entier...) ;
 *  - nombre total de tokens d'un source. */
#define SP_MAX_TOKEN_BYTES ((size_t)1 * 1024 * 1024)
#define SP_MAX_TOKENS ((size_t)4 * 1024 * 1024)

/* CP-06 — limites du parser (SP_ERR_LIMIT au parsing) :
 *  - nombre total de noeuds AST (65536 = 256 blocs de 256) ;
 *  - profondeur syntaxique : parenthèses, index, appels, opérandes
 *    unaires imbriqués. Choisie pour rester très en dessous de la pile
 *    C même sous ASan (chaque niveau traverse une demi-douzaine de
 *    frames de descente récursive). */
#define SP_MAX_NODES ((size_t)65536)
#define SP_MAX_SYNTAX_DEPTH ((size_t)512)

/* CP-16 — limites de la feature Actor (docs/limitations.md §2,
 * ACTOR_CODING_PLAN.md) :
 *  - capacité d'une mailbox d'acteur (messages en attente) ;
 *  - nombre max d'acteurs vivants simultanément ;
 *  - budget de pas d'évaluation par tour d'acteur ;
 *  - nombre max de tours du scheduler coopératif ;
 *  - profondeur max de deep-copy inter-arènes (CP-18). */
#define SP_MAILBOX_CAP ((size_t)1024)
#define SP_ACTOR_MAX ((size_t)256)
#define SP_ACTOR_STEP_BUDGET ((size_t)100000)
#define SP_SCHED_TURN_MAX ((size_t)1000000)
#define SP_COPY_DEPTH_MAX ((size_t)512)

#endif /* SP_CONFIG_H */
