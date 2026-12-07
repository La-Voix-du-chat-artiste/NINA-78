/* diag.h — codes d'erreur, diagnostic unique, impression sûre (CP-03).
 *
 * Une VM porte exactement un SpDiag : la première erreur gagne, les
 * suivantes sont ignorées. Aucune allocation : le message est tronqué
 * proprement dans un tampon fixe (SP_ERR_MSG_MAX, config.h).
 *
 * Formes émises par sp_diag_print (docs/grammar.md §6) :
 *   avec position  : <file>:<line>:<col>: <category>: <message>
 *   sans position  : <file>: <category>: <message>   (line == 0)
 * Le préfixe `NINA-78: SP_ERR_USAGE: ...` des erreurs d'usage CLI est
 * imprimé par main.c, pas par ce module.
 */
#ifndef SP_DIAG_H
#define SP_DIAG_H

#include <stdbool.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>

#include "config.h"

/* Ordre figé : la valeur de chaque entrée + 1 est le code de sortie du
 * binaire (sauf SP_ERR_NONE -> 0). Voir docs/grammar.md §6. */
typedef enum {
    SP_ERR_NONE = 0,
    SP_ERR_USAGE,
    SP_ERR_IO,
    SP_ERR_SYNTAX,
    SP_ERR_UNSUPPORTED,
    SP_ERR_RESOLVE,
    SP_ERR_TYPE,
    SP_ERR_NAME,
    SP_ERR_ARITY,
    SP_ERR_INDEX,
    SP_ERR_INTEGER_OVERFLOW,
    SP_ERR_DIVIDE_BY_ZERO,
    SP_ERR_PRECONDITION,
    SP_ERR_POSTCONDITION,
    SP_ERR_INVARIANT,
    SP_ERR_LIMIT,
    SP_ERR_OUT_OF_MEMORY,
    SP_ERR_INTERNAL,
    /* CP-16 — extension Actor (docs/grammar.md §8) : 18 -> exit 19,
     * 19 -> exit 20. */
    SP_ERR_MAILBOX_FULL,
    SP_ERR_ACTOR_DEAD,
    /* CP-53 — PoC reacteur IO (--io=reactor) : signal interne de
     * « yield coopératif » (EAGAIN sur socket non bloquante). Jamais
     * un crash : le scheduler le consomme (DISCOVERY §26). */
    SP_ERR_WOULDBLOCK
} SpErrorCode;

typedef struct SpDiag {
    bool has_error;
    SpErrorCode code;
    uint32_t line;      /* 0 = erreur sans position (fichier, limite) */
    uint32_t col;
    char msg[SP_ERR_MSG_MAX];
    bool truncated;
} SpDiag;

/* Variante va_list (pour les wrappers). */
void sp_diag_set_v(SpDiag *d, SpErrorCode code, uint32_t line, uint32_t col,
                   const char *fmt, va_list ap);

/* Enregistre la première erreur uniquement ; les appels suivants sont
 * ignorés. d == NULL est toléré (no-op). fmt == NULL donne un message
 * générique plutôt qu'un format NULL transmis à vsnprintf. */
void sp_diag_set(SpDiag *d, SpErrorCode code, uint32_t line, uint32_t col,
                 const char *fmt, ...)
#if defined(__GNUC__)
    __attribute__((format(printf, 5, 6)))
#endif
    ;

/* Impression d'une ligne unique terminée par '\n'. out == NULL -> stderr. */
void sp_diag_print(FILE *out, const char *path, const SpDiag *d);

/* Code de sortie processus : NONE -> 0, sinon valeur + 1. */
int sp_exit_code(SpErrorCode code);

/* Nom symbolique du code (SP_ERR_SYNTAX, ...), jamais NULL. */
const char *sp_error_name(SpErrorCode code);

#endif /* SP_DIAG_H */
