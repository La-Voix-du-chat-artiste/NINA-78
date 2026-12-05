/* diag.c — enregistrement de la première erreur, troncature sûre, impression. */
#include "diag.h"

#include <stdarg.h>
#include <string.h>

_Static_assert(SP_ERR_NONE == 0, "SP_ERR_NONE doit valoir 0");
_Static_assert(SP_ERR_USAGE == 1, "table de sortie : USAGE -> 2");
_Static_assert(SP_ERR_INTERNAL == 17, "table de sortie : INTERNAL -> 18");
_Static_assert(SP_ERR_MAILBOX_FULL == 18, "table de sortie : MAILBOX_FULL -> 19");
_Static_assert(SP_ERR_ACTOR_DEAD == 19, "table de sortie : ACTOR_DEAD -> 20");

void sp_diag_set_v(SpDiag *d, SpErrorCode code, uint32_t line, uint32_t col,
                   const char *fmt, va_list ap)
{
    int written;

    if (d == NULL || d->has_error) {
        return; /* la première erreur gagne */
    }
    d->has_error = true;
    d->code = code;
    d->line = line;
    d->col = col;
    d->truncated = false;
    if (fmt == NULL) {
        /* garde-fou interne : jamais de format NULL vers vsnprintf */
        snprintf(d->msg, sizeof(d->msg), "%s", "(no message)");
        return;
    }
    written = vsnprintf(d->msg, sizeof(d->msg), fmt, ap);
    if (written < 0) {
        d->msg[0] = '\0';
        return;
    }
    if ((size_t)written >= sizeof(d->msg)) {
        d->truncated = true;
        if (sizeof(d->msg) >= 4) {
            /* troncature propre : place pour '.' '.' '.' '\0' */
            d->msg[sizeof(d->msg) - 4] = '.';
            d->msg[sizeof(d->msg) - 3] = '.';
            d->msg[sizeof(d->msg) - 2] = '.';
        }
        d->msg[sizeof(d->msg) - 1] = '\0';
    }
}

void sp_diag_set(SpDiag *d, SpErrorCode code, uint32_t line, uint32_t col,
                 const char *fmt, ...)
{
    va_list ap;

    if (d == NULL || d->has_error) {
        return;
    }
    va_start(ap, fmt);
    sp_diag_set_v(d, code, line, col, fmt, ap);
    va_end(ap);
}

void sp_diag_print(FILE *out, const char *path, const SpDiag *d)
{
    if (out == NULL) {
        out = stderr;
    }
    if (d == NULL || !d->has_error) {
        return;
    }
    if (path == NULL || path[0] == '\0') {
        path = "(unknown)";
    }
    if (d->line != 0) {
        fprintf(out, "%s:%u:%u: %s: %s\n", path, (unsigned)d->line,
                (unsigned)d->col, sp_error_name(d->code), d->msg);
    } else {
        fprintf(out, "%s: %s: %s\n", path, sp_error_name(d->code), d->msg);
    }
}

int sp_exit_code(SpErrorCode code)
{
    if (code == SP_ERR_NONE) {
        return 0;
    }
    return (int)code + 1;
}

const char *sp_error_name(SpErrorCode code)
{
    switch (code) {
    case SP_ERR_NONE: return "SP_ERR_NONE";
    case SP_ERR_USAGE: return "SP_ERR_USAGE";
    case SP_ERR_IO: return "SP_ERR_IO";
    case SP_ERR_SYNTAX: return "SP_ERR_SYNTAX";
    case SP_ERR_UNSUPPORTED: return "SP_ERR_UNSUPPORTED";
    case SP_ERR_RESOLVE: return "SP_ERR_RESOLVE";
    case SP_ERR_TYPE: return "SP_ERR_TYPE";
    case SP_ERR_NAME: return "SP_ERR_NAME";
    case SP_ERR_ARITY: return "SP_ERR_ARITY";
    case SP_ERR_INDEX: return "SP_ERR_INDEX";
    case SP_ERR_INTEGER_OVERFLOW: return "SP_ERR_INTEGER_OVERFLOW";
    case SP_ERR_DIVIDE_BY_ZERO: return "SP_ERR_DIVIDE_BY_ZERO";
    case SP_ERR_PRECONDITION: return "SP_ERR_PRECONDITION";
    case SP_ERR_POSTCONDITION: return "SP_ERR_POSTCONDITION";
    case SP_ERR_INVARIANT: return "SP_ERR_INVARIANT";
    case SP_ERR_LIMIT: return "SP_ERR_LIMIT";
    case SP_ERR_OUT_OF_MEMORY: return "SP_ERR_OUT_OF_MEMORY";
    case SP_ERR_INTERNAL: return "SP_ERR_INTERNAL";
    case SP_ERR_MAILBOX_FULL: return "SP_ERR_MAILBOX_FULL";
    case SP_ERR_ACTOR_DEAD: return "SP_ERR_ACTOR_DEAD";
    default: return "SP_ERR_UNKNOWN";
    }
}
