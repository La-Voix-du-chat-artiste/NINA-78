/* builtins.c — méthodes natives (CP-08, CP-10). Table unique
 * {name, récepteur, min_arity, max_arity, fn} ; voir builtins.h. */
#include "builtins.h"

#include <inttypes.h>
#include <stdio.h>
#include <string.h>

#include "config.h"
#include "object.h"

/* ---------------------------------------------------------------- */
/* Contexte passé aux fonctions natives                              */
/* ---------------------------------------------------------------- */

typedef struct SpBuiltinCtx {
    SpArena *arena;
    SpDiag *diag;
    SpValue recv;        /* récepteur (inutilisé si sans récepteur) */
    const SpValue *args; /* argc valeurs déjà évaluées */
    size_t argc;
    uint32_t line;
    uint32_t col;
    SpValue *out;
} SpBuiltinCtx;

typedef enum {
    SP_RECV_NONE,    /* appel sans récepteur */
    SP_RECV_STRING,
    SP_RECV_ARRAY
} SpRecvKind;

typedef bool (*SpBuiltinFn)(SpBuiltinCtx *x);

typedef struct SpBuiltinInfo {
    const char *name;    /* littéral NUL-terminal */
    size_t name_len;
    SpRecvKind recv;
    size_t min_arity;
    size_t max_arity;    /* SIZE_MAX = illimité */
    SpBuiltinFn fn;
    const char *unsupported_msg; /* non NULL -> fn toujours refus */
} SpBuiltinInfo;

/* ---------------------------------------------------------------- */
/* Écriture (puts / print, CP-08)                                    */
/* ---------------------------------------------------------------- */

/* Écrit un tampon entier ; false -> SP_ERR_IO (première erreur gagne). */
static bool write_all(SpDiag *diag, const char *bytes, size_t len)
{
    if (len == 0) {
        return true;
    }
    if (fwrite(bytes, 1, len, stdout) != len) {
        sp_diag_set(diag, SP_ERR_IO, 0, 0,
                    "erreur d'ecriture sur la sortie du programme");
        return false;
    }
    return true;
}

/* Conversion en texte (to_s MVP) et écriture. Retourne false avec
 * diagnostic pour les types sans texte (array, objet), positionné sur
 * l'appel `puts`/`print` (CP-10 : tous les builtins positionnent). */
static bool write_value(SpDiag *diag, SpValue v, uint32_t line,
                        uint32_t col)
{
    char buf[32];

    switch (v.tag) {
    case SP_VAL_NIL:
        return true; /* "" — ligne vide avec puts, comme CRuby */
    case SP_VAL_BOOL:
        return write_all(diag, v.as.boolean ? "true" : "false",
                         v.as.boolean ? 4u : 5u);
    case SP_VAL_INT: {
        int n = snprintf(buf, sizeof(buf), "%" PRId64, v.as.integer);

        if (n < 0 || (size_t)n >= sizeof(buf)) {
            sp_diag_set(diag, SP_ERR_INTERNAL, 0, 0,
                        "formatage d'entier impossible");
            return false;
        }
        return write_all(diag, buf, (size_t)n);
    }
    case SP_VAL_STRING:
        if (v.as.string == NULL) {
            sp_diag_set(diag, SP_ERR_INTERNAL, 0, 0,
                        "chaine nulle (interne)");
            return false;
        }
        /* fwrite et jamais fputs : les octets peuvent contenir '\0' */
        return write_all(diag, v.as.string->bytes, v.as.string->len);
    case SP_VAL_ARRAY:
    case SP_VAL_OBJECT:
    case SP_VAL_CLASS:
        sp_diag_set(diag, SP_ERR_UNSUPPORTED, line, col,
                    "pas d'inspection textuelle pour ce type (MVP)");
        return false;
    default:
        sp_diag_set(diag, SP_ERR_INTERNAL, 0, 0, "tag de valeur inconnu");
        return false;
    }
}

static bool fn_puts(SpBuiltinCtx *x)
{
    size_t i;

    for (i = 0; i < x->argc; i++) {
        if (!write_value(x->diag, x->args[i], x->line, x->col) ||
            !write_all(x->diag, "\n", 1)) {
            return false;
        }
    }
    if (x->argc == 0 && !write_all(x->diag, "\n", 1)) {
        return false;
    }
    *x->out = sp_value_nil();
    return true;
}

static bool fn_print(SpBuiltinCtx *x)
{
    size_t i;

    for (i = 0; i < x->argc; i++) {
        if (!write_value(x->diag, x->args[i], x->line, x->col)) {
            return false;
        }
    }
    *x->out = sp_value_nil();
    return true;
}

/* ---------------------------------------------------------------- */
/* Méthodes de String et Array (CP-10)                               */
/* ---------------------------------------------------------------- */

static bool fn_unsupported(SpBuiltinCtx *x)
{
    /* jamais atteint directement : intercepté dans sp_builtin_dispatch
     * (après la vérification d'arité, avant tout effet de bord) */
    sp_diag_set(x->diag, SP_ERR_UNSUPPORTED, x->line, x->col, "%s",
                "operation non supportee (MVP)");
    return false;
}

/* length / size : String -> octets utiles, Array -> éléments. */
static bool fn_length(SpBuiltinCtx *x)
{
    SpString *s = NULL;
    SpArray *arr = NULL;

    if (sp_value_as_string(x->recv, &s)) {
        *x->out = sp_value_int((int64_t)sp_string_length(s));
        return true;
    }
    if (sp_value_as_array(x->recv, &arr)) {
        *x->out = sp_value_int((int64_t)sp_array_length(arr));
        return true;
    }
    sp_diag_set(x->diag, SP_ERR_INTERNAL, x->line, x->col,
                "recepteur builtin inattendu");
    return false;
}

/* Array#push(*valeurs) : ajoute chaque argument en fin (croissance
 * contrôlée, ordre source) et retourne le récepteur (comme CRuby) ;
 * un échec en cours de route laisse les éléments déjà ajoutés (même
 * comportement qu'une écriture séquentielle), mais jamais d'écriture
 * partielle d'un élément. */
static bool fn_array_push(SpBuiltinCtx *x)
{
    SpArray *arr = NULL;
    size_t i;

    if (!sp_value_as_array(x->recv, &arr)) {
        sp_diag_set(x->diag, SP_ERR_INTERNAL, x->line, x->col,
                    "recepteur Array attendu");
        return false;
    }
    for (i = 0; i < x->argc; i++) {
        if (!sp_array_push(x->arena, arr, x->args[i])) {
            if (sp_array_length(arr) >= SP_MAX_ARRAY_LEN) {
                sp_diag_set(x->diag, SP_ERR_LIMIT, x->line, x->col,
                            "limite de taille atteinte (max %zu)",
                            SP_MAX_ARRAY_LEN);
            } else {
                sp_diag_set(x->diag, SP_ERR_OUT_OF_MEMORY, x->line,
                            x->col, "budget d'arene epuise");
            }
            return false;
        }
    }
    *x->out = x->recv; /* push retourne self */
    return true;
}

/* Array#pop : retire et retourne le dernier élément ; nil si vide. */
static bool fn_array_pop(SpBuiltinCtx *x)
{
    SpArray *arr = NULL;
    SpValue v;

    if (!sp_value_as_array(x->recv, &arr)) {
        sp_diag_set(x->diag, SP_ERR_INTERNAL, x->line, x->col,
                    "recepteur Array attendu");
        return false;
    }
    if (!sp_array_pop(arr, &v)) {
        *x->out = sp_value_nil(); /* pop sur vide -> nil */
        return true;
    }
    *x->out = v;
    return true;
}

/* ---------------------------------------------------------------- */
/* Table unique                                                      */
/* ---------------------------------------------------------------- */

static const SpBuiltinInfo k_builtins[] = {
    /* sans récepteur (CP-08) */
    { "puts",  4, SP_RECV_NONE,   0, SIZE_MAX, fn_puts,  NULL },
    { "print", 5, SP_RECV_NONE,   0, SIZE_MAX, fn_print, NULL },

    /* String (CP-10) */
    { "length", 6, SP_RECV_STRING, 0, 0, fn_length, NULL },
    { "size",   4, SP_RECV_STRING, 0, 0, fn_length, NULL },
    /* + et == : opérateurs binaires seulement (eval.c : concaténation
     * dans une nouvelle chaîne ; égalité par octets, value.c) — la
     * grammaire refuse un opérateur après '.', aucune entrée ici.
     * String#[] / []= : refusés par eval_index_read/write (a[i]) ;
     * l'appel `.` + opérateur est une erreur de syntaxe. */

    /* Array (CP-10) */
    { "length", 6, SP_RECV_ARRAY, 0, 0, fn_length, NULL },
    { "size",   4, SP_RECV_ARRAY, 0, 0, fn_length, NULL },
    { "push",   4, SP_RECV_ARRAY, 1, SIZE_MAX, fn_array_push, NULL },
    { "pop",    3, SP_RECV_ARRAY, 0, 0, fn_array_pop, NULL },
    /* a[i] / a[i] = v passent par grammar.md §3, pas par la table
     * (les noms [] / []= ne sont pas des identifiants) ; each reste
     * explicitement refusé. */
    { "each",   4, SP_RECV_ARRAY, 0, 0, fn_unsupported,
      "Array#each non supporte (MVP : boucles while)" },
};

static const SpBuiltinInfo *lookup(const char *name, size_t name_len,
                                   bool has_recv, SpValue recv)
{
    SpRecvKind want;
    size_t i;

    if (!has_recv) {
        want = SP_RECV_NONE;
    } else if (recv.tag == SP_VAL_STRING) {
        want = SP_RECV_STRING;
    } else if (recv.tag == SP_VAL_ARRAY) {
        want = SP_RECV_ARRAY;
    } else {
        return NULL; /* entier/bool/objet/classe : pas de builtin */
    }
    for (i = 0; i < sizeof(k_builtins) / sizeof(k_builtins[0]); i++) {
        const SpBuiltinInfo *b = &k_builtins[i];

        if (b->recv == want && b->name_len == name_len &&
            memcmp(b->name, name, name_len) == 0) {
            return b;
        }
    }
    return NULL;
}

bool sp_builtin_exists(const char *name, size_t name_len)
{
    return lookup(name, name_len, false, sp_value_nil()) != NULL;
}

SpBuiltinStatus sp_builtin_dispatch(SpArena *a, SpDiag *diag,
                                    const char *name, size_t name_len,
                                    bool has_recv, SpValue recv,
                                    const SpValue *args, size_t argc,
                                    uint32_t line, uint32_t col,
                                    SpValue *out, bool *ok)
{
    const SpBuiltinInfo *b;
    SpBuiltinCtx x;

    if (diag == NULL || name == NULL || out == NULL || ok == NULL) {
        return SP_BUILTIN_NONE;
    }
    *ok = false;
    b = lookup(name, name_len, has_recv, recv);
    if (b == NULL) {
        return SP_BUILTIN_NONE;
    }
    /* porte de sortie CP-10 : arité refusée AVANT tout appel de fn */
    if (argc < b->min_arity || argc > b->max_arity) {
        if (b->min_arity == b->max_arity) {
            sp_diag_set(diag, SP_ERR_ARITY, line, col,
                        "mauvaise arite pour '%s' : %zu argument(s) "
                        "attendu(s), %zu fourni(s)", b->name,
                        b->min_arity, argc);
        } else if (b->max_arity == SIZE_MAX) {
            sp_diag_set(diag, SP_ERR_ARITY, line, col,
                        "mauvaise arite pour '%s' : au moins %zu "
                        "argument(s) attendu(s), %zu fourni(s)", b->name,
                        b->min_arity, argc);
        } else {
            sp_diag_set(diag, SP_ERR_ARITY, line, col,
                        "mauvaise arite pour '%s' : entre %zu et %zu "
                        "argument(s) attendu(s), %zu fourni(s)", b->name,
                        b->min_arity, b->max_arity, argc);
        }
        return SP_BUILTIN_ARITY;
    }
    if (b->unsupported_msg != NULL) {
        sp_diag_set(diag, SP_ERR_UNSUPPORTED, line, col, "%s",
                    b->unsupported_msg);
        return SP_BUILTIN_DONE;
    }
    if (args == NULL && argc > 0) {
        sp_diag_set(diag, SP_ERR_INTERNAL, line, col,
                    "arguments absents (interne)");
        return SP_BUILTIN_DONE;
    }
    x.arena = a;
    x.diag = diag;
    x.recv = recv;
    x.args = args;
    x.argc = argc;
    x.line = line;
    x.col = col;
    x.out = out;
    *ok = b->fn(&x);
    return SP_BUILTIN_DONE;
}
