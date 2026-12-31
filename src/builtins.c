/* builtins.c — méthodes natives (CP-08, CP-10). Table unique
 * {name, récepteur, min_arity, max_arity, fn} ; voir builtins.h. */
#include "builtins.h"

#include "decimal.h"
#include "eval.h" /* CP-74 : sp_eval_require + contexte prog */
#include "graph.h"
#include "property.h"
#include "vector.h"
#include "bytes.h"
#include "checked.h"
#include "gfx.h"
#include "hash.h"
#include "mach.h"
#include "surface.h"
#include "masgpack.h"
#include "tls.h"

#include <ctype.h>
#include <errno.h>
#include <inttypes.h>
#include <limits.h>
#include <math.h>
#include <dirent.h> /* CP-75 : list_dir */
#include <stdio.h>
#include <sys/stat.h> /* CP-75 : path_kind */
#include <sys/file.h> /* NINAPS : verrou fichier partage */
#include <stdlib.h>
#include <string.h>
#include <time.h>

/* CP-30 — sockets POSIX (réseau réel, ex. :8080). Aucun malloc ici :
 * tampons sur la pile, l'arène reste le seul allocateur du projet. */
#include <arpa/inet.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <poll.h>
#include <signal.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>

#include "actor.h"
#include "bcvm.h"
#include "config.h"
#include "object.h"
#include "scheduler.h"

/* CP-76 : crypto vendored (DISCOVERY.md §44, plans/CRYPTO_CODING_PLAN.md) */
#include "crypto/aes256gcm.h"
#include "crypto/pbkdf2.h"
#include "crypto/rand.h"
#include "crypto/sha256.h"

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
    SpActorSystem *actors;  /* CP-20 : superviseur (NULL = hors feature) */
    SpActor *current_actor; /* CP-20 : acteur courant (NULL = main) */
    const SpAst *ast;       /* CP-25/26 : AST courant (bloc attaché) */
    SpNodeId block;         /* CP-25/26 : bloc attaché à l'appel
                             * (SP_NODE_INVALID si aucun) */
} SpBuiltinCtx;

typedef enum {
    SP_RECV_NONE,    /* appel sans récepteur */
    SP_RECV_STRING,
    SP_RECV_ARRAY,
    SP_RECV_HASH,    /* CP-49 */
    SP_RECV_GRAPH,   /* CP-62 */
    SP_RECV_PROPERTY, /* CP-64 */
    SP_RECV_VECTOR,  /* CP-78 */
    SP_RECV_BYTES    /* fixed-length byte buffer */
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
    case SP_VAL_DECIMAL: { /* CP-48 */
        int n = sp_dec_format(v.as.decimal, buf, sizeof(buf));

        if (n < 0) {
            sp_diag_set(diag, SP_ERR_INTERNAL, 0, 0,
                        "formatage de decimal impossible");
            return false;
        }
        return write_all(diag, buf, (size_t)n);
    }
    case SP_VAL_FLOAT: { /* CP-60 : plus court aller-retour */
        double d = v.as.floating;
        int prec;
        int n = 0;

        if (isnan(d)) {
            n = snprintf(buf, sizeof(buf), "nan");
        } else if (isinf(d)) {
            n = snprintf(buf, sizeof(buf), d < 0 ? "-inf" : "inf");
        } else {
            for (prec = 1; prec <= 17; prec++) {
                n = snprintf(buf, sizeof(buf), "%.*g", prec, d);
                if (n > 0 && (size_t)n < sizeof(buf) &&
                    strtod(buf, NULL) == d) {
                    break;
                }
            }
        }
        if (n < 0 || (size_t)n >= sizeof(buf)) {
            sp_diag_set(diag, SP_ERR_INTERNAL, 0, 0,
                        "formatage de float impossible");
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
    case SP_VAL_HASH: /* CP-49 */
    case SP_VAL_BYTES:
    case SP_VAL_GFX_SESSION:
    case SP_VAL_OBJECT:
    case SP_VAL_CLASS:
    case SP_VAL_BLOCK: /* CP-25 */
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
    {
        SpHash *h = NULL;

        if (sp_value_as_hash(x->recv, &h)) { /* CP-49 */
            *x->out = sp_value_int((int64_t)sp_hash_length(h));
            return true;
        }
    }
    sp_diag_set(x->diag, SP_ERR_INTERNAL, x->line, x->col,
                "recepteur builtin inattendu");
    return false;
}

/* CP-31 : String#split(sep) -> Array de String. Séparateur littéral
 * (1+ octets, sans regex). Tous les champs sont conservés, y compris
 * les vides de fin ("a,b,".split(",") -> ["a","b",""]) ; une chaîne
 * vide donne un tableau vide (comme CRuby). sep vide -> erreur. */
/* CP-58 — String#html_escape -> String : & < > " -> entités HTML. */
static bool fn_html_escape(SpBuiltinCtx *x)
{
    SpString *s = NULL;
    SpString *out = NULL;
    size_t i;

    if (!sp_value_as_string(x->recv, &s)) {
        sp_diag_set(x->diag, SP_ERR_INTERNAL, x->line, x->col,
                    "html_escape attend un recepteur String");
        return false;
    }
    out = sp_string_new(x->arena);
    if (out == NULL) {
        sp_diag_set(x->diag, SP_ERR_OUT_OF_MEMORY, x->line, x->col,
                    "budget d'arene epuise (html_escape)");
        return false;
    }
    for (i = 0; i < s->len; i++) {
        const char *ent = NULL;
        switch (s->bytes[i]) {
        case '&': ent = "&amp;"; break;
        case '<': ent = "&lt;"; break;
        case '>': ent = "&gt;"; break;
        case '"': ent = "&quot;"; break;
        default: break;
        }
        if (ent != NULL) {
            if (!sp_string_append(x->arena, out, ent, strlen(ent))) {
                sp_diag_set(x->diag, SP_ERR_OUT_OF_MEMORY, x->line, x->col,
                            "budget d'arene epuise (html_escape)");
                return false;
            }
        } else {
            if (!sp_string_append(x->arena, out, s->bytes + i, 1)) {
                sp_diag_set(x->diag, SP_ERR_OUT_OF_MEMORY, x->line, x->col,
                            "budget d'arene epuise (html_escape)");
                return false;
            }
        }
    }
    *x->out = sp_value_string(out);
    return true;
}

/* CP-76 : String#[](i) -> String d'un caractère (nil hors bornes). */
static bool fn_str_index(SpBuiltinCtx *x)
{
    SpString *s = NULL;
    int64_t i = 0;

    if (!sp_value_as_string(x->recv, &s) || s == NULL ||
        !sp_value_as_int(x->args[0], &i)) {
        sp_diag_set(x->diag, SP_ERR_TYPE, x->line, x->col,
                    "String#[] attend un entier");
        return false;
    }
    if (i < 0 || (size_t)i >= s->len) {
        *x->out = sp_value_nil();
        return true;
    }
    {
        SpString *out = NULL;
        if (!sp_string_from_bytes(x->arena, s->bytes + i, 1, &out)) {
            sp_diag_set(x->diag, SP_ERR_OUT_OF_MEMORY, x->line, x->col,
                        "budget d'arene epuise (String#[])");
            return false;
        }
        *x->out = sp_value_string(out);
    }
    return true;
}

/* CP-75 : String#to_i -> Integer (0 si non numérique). SpString bytes are
 * length-bounded and not NUL-terminated, so parse with the same base-10
 * rules as strtol using s->len only (leading isspace, optional sign, digits;
 * LONG_MAX/LONG_MIN saturation on overflow). */
static bool fn_str_to_i(SpBuiltinCtx *x)
{
    SpString *s = NULL;
    size_t i = 0;
    bool negative = false;
    bool any = false;
    bool overflow = false;
    unsigned long limit = 0;
    unsigned long acc = 0;

    if (!sp_value_as_string(x->recv, &s) || s == NULL) {
        sp_diag_set(x->diag, SP_ERR_TYPE, x->line, x->col,
                    "to_i appele sur un non-String");
        return false;
    }
    while (i < s->len && isspace((unsigned char)s->bytes[i])) {
        i++;
    }
    if (i < s->len && (s->bytes[i] == '+' || s->bytes[i] == '-')) {
        negative = s->bytes[i] == '-';
        i++;
    }
    limit = negative ? (unsigned long)LONG_MAX + 1UL : (unsigned long)LONG_MAX;
    while (i < s->len && s->bytes[i] >= '0' && s->bytes[i] <= '9') {
        unsigned long digit = (unsigned long)(s->bytes[i] - '0');

        any = true;
        if (acc > (limit - digit) / 10UL) {
            overflow = true;
        } else if (!overflow) {
            acc = acc * 10UL + digit;
        }
        i++;
    }
    if (!any) {
        acc = 0;
    } else if (overflow) {
        acc = limit;
    }
    if (negative) {
        *x->out = (acc >= (unsigned long)LONG_MAX + 1UL)
                      ? sp_value_int((int64_t)LONG_MIN)
                      : sp_value_int(-(int64_t)acc);
    } else {
        *x->out = sp_value_int((int64_t)acc);
    }
    return true;
}

/* CP-75 : path_kind(path) -> "file" | "dir" | "none" (stat). */
static bool fn_path_kind(SpBuiltinCtx *x)
{
    SpString *path = NULL;
    char pbuf[4096];
    struct stat st;
    const char *kind = "none";

    if (!sp_value_as_string(x->args[0], &path) || path == NULL) {
        sp_diag_set(x->diag, SP_ERR_TYPE, x->line, x->col,
                    "path_kind attend une chaine (chemin)");
        return false;
    }
    if (path->len >= sizeof(pbuf)) {
        sp_diag_set(x->diag, SP_ERR_LIMIT, x->line, x->col,
                    "chemin trop long (path_kind)");
        return false;
    }
    memcpy(pbuf, path->bytes, path->len);
    pbuf[path->len] = '\0';
    if (stat(pbuf, &st) == 0) {
        if (S_ISDIR(st.st_mode)) {
            kind = "dir";
        } else if (S_ISREG(st.st_mode)) {
            kind = "file";
        }
    }
    {
        SpString *s = NULL;

        if (!sp_string_from_bytes(x->arena, kind, strlen(kind), &s)) {
            sp_diag_set(x->diag, SP_ERR_OUT_OF_MEMORY, x->line, x->col,
                        "budget d'arene epuise (path_kind)");
            return false;
        }
        *x->out = sp_value_string(s);
    }
    return true;
}

/* value_type(value) -> a stable, target-independent type name.
 * This is a runtime introspection helper, not a graphics platform call. */
static bool fn_value_type(SpBuiltinCtx *x)
{
    const char *kind = "unknown";
    SpString *s = NULL;

    switch (x->args[0].tag) {
    case SP_VAL_NIL: kind = "nil"; break;
    case SP_VAL_BOOL: kind = "boolean"; break;
    case SP_VAL_INT: kind = "integer"; break;
    case SP_VAL_DECIMAL: kind = "decimal"; break;
    case SP_VAL_FLOAT: kind = "float"; break;
    case SP_VAL_STRING: kind = "string"; break;
    case SP_VAL_ARRAY: kind = "array"; break;
    case SP_VAL_HASH: kind = "hash"; break;
    case SP_VAL_GRAPH: kind = "graph"; break;
    case SP_VAL_PROPERTY: kind = "property"; break;
    case SP_VAL_VECTOR: kind = "vector"; break;
    case SP_VAL_OBJECT: kind = "object"; break;
    case SP_VAL_CLASS: kind = "class"; break;
    case SP_VAL_BLOCK: kind = "block"; break;
    case SP_VAL_BYTES: kind = "bytes"; break;
    case SP_VAL_GFX_SESSION: kind = "gfx_session"; break;
    default: break;
    }
    if (!sp_string_from_bytes(x->arena, kind, strlen(kind), &s)) {
        sp_diag_set(x->diag, SP_ERR_OUT_OF_MEMORY, x->line, x->col,
                    "budget d'arene epuise (value_type)");
        return false;
    }
    *x->out = sp_value_string(s);
    return true;
}

static bool fn_split(SpBuiltinCtx *x)
{
    SpString *s = NULL;
    SpString *sep = NULL;
    SpArray *out;
    const char *hay;
    const char *sep_b;
    size_t hay_len, sep_len, pos = 0;

    if (!sp_value_as_string(x->recv, &s) ||
        !sp_value_as_string(x->args[0], &sep)) {
        sp_diag_set(x->diag, SP_ERR_INTERNAL, x->line, x->col,
                    "split attend (String, String)");
        return false;
    }
    hay = s->bytes;
    hay_len = s->len;
    sep_b = sep->bytes;
    sep_len = sep->len;
    if (sep_len == 0) {
        sp_diag_set(x->diag, SP_ERR_UNSUPPORTED, x->line, x->col,
                    "split avec separateur vide non supporte");
        return false;
    }
    out = sp_array_new(x->arena);
    if (out == NULL) {
        sp_diag_set(x->diag, SP_ERR_OUT_OF_MEMORY, x->line, x->col,
                    "budget d'arene epuise (split)");
        return false;
    }
    if (hay_len == 0) {
        *x->out = sp_value_array(out); /* "".split(sep) -> [] */
        return true;
    }
    for (;;) {
        const char *hit = NULL;
        size_t i;

        for (i = pos; i + sep_len <= hay_len; i++) {
            if (memcmp(hay + i, sep_b, sep_len) == 0) {
                hit = hay + i;
                break;
            }
        }
        if (hit == NULL) {
            break;
        }
        {
            SpString *field = NULL;

            if (!sp_string_from_bytes(x->arena, hay + pos, (size_t)(hit - (hay + pos)),
                                     &field) ||
                !sp_array_push(x->arena, out, sp_value_string(field))) {
                sp_diag_set(x->diag, SP_ERR_OUT_OF_MEMORY, x->line, x->col,
                            "budget d'arene epuise (split)");
                return false;
            }
        }
        pos = (size_t)(hit - hay) + sep_len;
    }
    {
        SpString *tail = NULL;

        if (!sp_string_from_bytes(x->arena, hay + pos, hay_len - pos, &tail) ||
            !sp_array_push(x->arena, out, sp_value_string(tail))) {
            sp_diag_set(x->diag, SP_ERR_OUT_OF_MEMORY, x->line, x->col,
                        "budget d'arene epuise (split)");
            return false;
        }
    }
    *x->out = sp_value_array(out);
    return true;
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

/* Fixed-length byte buffer. Bytes.new(length) is the native pseudo-class
 * constructor; length/size are receiver methods. */
static bool fn_bytes_new(SpBuiltinCtx *x)
{
    int64_t n = 0;
    SpBytes *bytes;

    if (x->argc != 1 || !sp_value_as_int(x->args[0], &n) || n < 0) {
        sp_diag_set(x->diag, SP_ERR_TYPE, x->line, x->col,
                    "Bytes.new attend un entier positif ou nul");
        return false;
    }
    if ((uint64_t)n > (uint64_t)SP_MAX_BYTES_LEN) {
        sp_diag_set(x->diag, SP_ERR_LIMIT, x->line, x->col,
                    "Bytes trop grand (max %zu)", SP_MAX_BYTES_LEN);
        return false;
    }
    bytes = sp_bytes_new(x->arena, (size_t)n);
    if (bytes == NULL) {
        sp_diag_set(x->diag, SP_ERR_OUT_OF_MEMORY, x->line, x->col,
                    "budget d'arene epuise (Bytes.new)");
        return false;
    }
    *x->out = sp_value_bytes(bytes);
    return true;
}

static bool bytes_recv(SpBuiltinCtx *x, SpBytes **out, size_t want_arity)
{
    return sp_value_as_bytes(x->recv, out) && *out != NULL &&
           x->argc == want_arity;
}

static bool fn_bytes_size(SpBuiltinCtx *x)
{
    SpBytes *bytes = NULL;

    if (!bytes_recv(x, &bytes, 0)) {
        sp_diag_set(x->diag, SP_ERR_INTERNAL, x->line, x->col,
                    "recepteur Bytes attendu");
        return false;
    }
    *x->out = sp_value_int((int64_t)sp_bytes_length(bytes));
    return true;
}

/* Hosted graphics adapter. These seven builtins are bindings to the
 * NINA_GFX_* operations, not another public platform API. NINA values
 * never contain a native pointer: SpGfxSession is an arena-owned,
 * generation-checked wrapper and Bytes is the only pixel storage. */
static SpErrorCode gfx_status_error(NinaGfxStatus status)
{
    switch (status) {
    case NINA_GFX_ERR_INVALID:
        return SP_ERR_TYPE;
    case NINA_GFX_ERR_STATE:
        return SP_ERR_INDEX;
    case NINA_GFX_ERR_LIMIT:
        return SP_ERR_LIMIT;
    case NINA_GFX_ERR_OVERFLOW:
        return SP_ERR_INTEGER_OVERFLOW;
    case NINA_GFX_ERR_UNSUPPORTED:
        return SP_ERR_UNSUPPORTED;
    case NINA_GFX_ERR_IO:
        return SP_ERR_IO;
    case NINA_GFX_ERR_OOM:
        return SP_ERR_OUT_OF_MEMORY;
    default:
        return SP_ERR_INTERNAL;
    }
}

static bool gfx_builtin_fail(SpBuiltinCtx *x, NinaGfxStatus status,
                             const char *operation)
{
    const char *detail = NINA_GFX_ERROR();

    if (detail == NULL) {
        detail = "graphics operation failed";
    }
    sp_diag_set(x->diag, gfx_status_error(status), x->line, x->col,
                "%s: %s", operation, detail);
    return false;
}

static bool gfx_builtin_oom(SpBuiltinCtx *x, const char *operation)
{
    sp_diag_set(x->diag, SP_ERR_OUT_OF_MEMORY, x->line, x->col,
                "budget d'arene epuise (%s)", operation);
    return false;
}

static bool gfx_u32_arg(SpBuiltinCtx *x, size_t index, uint32_t *out,
                        const char *name)
{
    int64_t value = 0;

    if (!sp_value_as_int(x->args[index], &value)) {
        sp_diag_set(x->diag, SP_ERR_TYPE, x->line, x->col,
                    "%s attend un entier", name);
        return false;
    }
    if (!sp_checked_i64_to_u32(value, out)) {
        sp_diag_set(x->diag, SP_ERR_LIMIT, x->line, x->col,
                    "%s est hors de la plage uint32", name);
        return false;
    }
    return true;
}

static bool gfx_i32_arg(SpBuiltinCtx *x, size_t index, int32_t *out,
                        const char *name)
{
    int64_t value = 0;

    if (!sp_value_as_int(x->args[index], &value)) {
        sp_diag_set(x->diag, SP_ERR_TYPE, x->line, x->col,
                    "%s attend un entier", name);
        return false;
    }
    if (value < (int64_t)INT32_MIN || value > (int64_t)INT32_MAX) {
        sp_diag_set(x->diag, SP_ERR_LIMIT, x->line, x->col,
                    "%s est hors de la plage int32", name);
        return false;
    }
    *out = (int32_t)value;
    return true;
}

static bool gfx_byte_arg(SpBuiltinCtx *x, size_t index, uint8_t *out,
                         const char *name)
{
    int64_t value = 0;

    if (!sp_value_as_int(x->args[index], &value) || value < 0 ||
        value > 255) {
        sp_diag_set(x->diag, SP_ERR_TYPE, x->line, x->col,
                    "%s attend un octet entre 0 et 255", name);
        return false;
    }
    *out = (uint8_t)value;
    return true;
}

static bool gfx_session_arg(SpBuiltinCtx *x, size_t index,
                            SpGfxSession **out)
{
    SpGfxSession *session = NULL;

    if (!sp_value_as_gfx_session(x->args[index], &session) ||
        session == NULL) {
        sp_diag_set(x->diag, SP_ERR_TYPE, x->line, x->col,
                    "session graphics attendue");
        return false;
    }
    if (!sp_gfx_session_valid(session, x->arena)) {
        sp_diag_set(x->diag, SP_ERR_INDEX, x->line, x->col,
                    "session graphics invalide, fermee ou autre arene");
        return false;
    }
    *out = session;
    return true;
}

/* gfx_open(width, height, format, flags, title) ->
 * [session, [width, height, output_width, output_height, format, flags]].
 * Format 1 is RGB565 and format 2 is RGBA8888. The title is copied into
 * the arena and is never retained by the native session. */
static bool fn_gfx_open(SpBuiltinCtx *x)
{
    NinaGfxConfig config;
    NinaGfxInfo info;
    NinaGfxSession *native = NULL;
    NinaGfxStatus status;
    SpGfxSession *wrapper = NULL;
    SpArray *result = NULL;
    SpArray *info_array = NULL;
    SpString *title_string = NULL;
    char *title = NULL;
    int64_t format = 0;

    memset(&config, 0, sizeof(config));
    memset(&info, 0, sizeof(info));
    if (!gfx_u32_arg(x, 0, &config.width, "gfx_open width") ||
        !gfx_u32_arg(x, 1, &config.height, "gfx_open height") ||
        !gfx_u32_arg(x, 3, &config.flags, "gfx_open flags")) {
        return false;
    }
    if (!sp_value_as_int(x->args[2], &format) ||
        (format != (int64_t)NINA_GFX_FORMAT_RGB565 &&
         format != (int64_t)NINA_GFX_FORMAT_RGBA8888)) {
        sp_diag_set(x->diag, SP_ERR_UNSUPPORTED, x->line, x->col,
                    "gfx_open format: 1=RGB565, 2=RGBA8888");
        return false;
    }
    config.format = (NinaGfxPixelFormat)format;
    if (x->args[4].tag != SP_VAL_NIL) {
        if (!sp_value_as_string(x->args[4], &title_string) ||
            title_string == NULL) {
            sp_diag_set(x->diag, SP_ERR_TYPE, x->line, x->col,
                        "gfx_open title attend une String ou nil");
            return false;
        }
        if (title_string->len > NINA_GFX_MAX_TITLE ||
            memchr(title_string->bytes, '\0', title_string->len) != NULL) {
            sp_diag_set(x->diag, SP_ERR_LIMIT, x->line, x->col,
                        "gfx_open title est trop long ou contient NUL");
            return false;
        }
        title = sp_arena_alloc(x->arena, title_string->len + 1);
        if (title == NULL) {
            return gfx_builtin_oom(x, "gfx_open title");
        }
        memcpy(title, title_string->bytes, title_string->len);
        title[title_string->len] = '\0';
    }
    config.title = title;
    status = NINA_GFX_OPEN(&config, &native, &info);
    if (status != NINA_GFX_OK) {
        return gfx_builtin_fail(x, status, "gfx_open");
    }
    wrapper = sp_gfx_session_wrap(x->arena, native);
    if (wrapper == NULL) {
        return gfx_builtin_fail(x, NINA_GFX_ERR_OOM, "gfx_open wrapper");
    }
    result = sp_array_new(x->arena);
    info_array = sp_array_new(x->arena);
    if (result == NULL || info_array == NULL ||
        !sp_array_push(x->arena, result, sp_value_gfx_session(wrapper)) ||
        !sp_array_push(x->arena, info_array, sp_value_int((int64_t)info.width)) ||
        !sp_array_push(x->arena, info_array, sp_value_int((int64_t)info.height)) ||
        !sp_array_push(x->arena, info_array, sp_value_int((int64_t)info.output_width)) ||
        !sp_array_push(x->arena, info_array, sp_value_int((int64_t)info.output_height)) ||
        !sp_array_push(x->arena, info_array, sp_value_int((int64_t)info.format)) ||
        !sp_array_push(x->arena, info_array, sp_value_int((int64_t)info.flags)) ||
        !sp_array_push(x->arena, result, sp_value_array(info_array))) {
        if (wrapper != NULL) {
            (void)NINA_GFX_CLOSE(wrapper->native);
            sp_gfx_session_mark_closed(wrapper);
        }
        return gfx_builtin_oom(x, "gfx_open result");
    }
    *x->out = sp_value_array(result);
    return true;
}

/* gfx_present(session, bytes, pitch, x, y, w, h, r, g, b, a) -> true.
 * Source geometry and format come from the opaque session's frozen info. */
static bool fn_gfx_present(SpBuiltinCtx *x)
{
    SpGfxSession *session = NULL;
    SpBytes *bytes = NULL;
    NinaGfxFrame frame;
    NinaGfxStatus status;
    size_t bpp;
    size_t row_bytes;
    size_t required;
    uint32_t pitch = 0;
    uint32_t w = 0;
    uint32_t h = 0;
    int32_t px = 0;
    int32_t py = 0;
    uint8_t r = 0;
    uint8_t g = 0;
    uint8_t b = 0;
    uint8_t a = 0;

    if (!gfx_session_arg(x, 0, &session) ||
        !sp_value_as_bytes(x->args[1], &bytes) || bytes == NULL ||
        !gfx_u32_arg(x, 2, &pitch, "gfx_present pitch") ||
        !gfx_i32_arg(x, 3, &px, "gfx_present x") ||
        !gfx_i32_arg(x, 4, &py, "gfx_present y") ||
        !gfx_u32_arg(x, 5, &w, "gfx_present width") ||
        !gfx_u32_arg(x, 6, &h, "gfx_present height") ||
        !gfx_byte_arg(x, 7, &r, "gfx_present red") ||
        !gfx_byte_arg(x, 8, &g, "gfx_present green") ||
        !gfx_byte_arg(x, 9, &b, "gfx_present blue") ||
        !gfx_byte_arg(x, 10, &a, "gfx_present alpha")) {
        return false;
    }
    if (px < 0 || py < 0 || w == 0 || h == 0) {
        sp_diag_set(x->diag, SP_ERR_INDEX, x->line, x->col,
                    "gfx_present destination doit etre positive et non vide");
        return false;
    }
    if (session->info.format == NINA_GFX_FORMAT_RGB565) {
        bpp = 2;
    } else if (session->info.format == NINA_GFX_FORMAT_RGBA8888) {
        bpp = 4;
    } else {
        sp_diag_set(x->diag, SP_ERR_UNSUPPORTED, x->line, x->col,
                    "gfx_present format de session inconnu");
        return false;
    }
    if (sp_checked_mul_size((size_t)session->info.width, bpp, &row_bytes) !=
            SP_ARITH_OK ||
        pitch < row_bytes ||
        sp_checked_mul_size((size_t)pitch, (size_t)session->info.height,
                            &required) != SP_ARITH_OK) {
        sp_diag_set(x->diag, SP_ERR_LIMIT, x->line, x->col,
                    "gfx_present pitch ou taille invalide");
        return false;
    }
    if (sp_bytes_length(bytes) < required) {
        sp_diag_set(x->diag, SP_ERR_LIMIT, x->line, x->col,
                    "gfx_present Bytes trop court: %zu < %zu",
                    sp_bytes_length(bytes), required);
        return false;
    }
    if (required > 0 && sp_bytes_data(bytes) == NULL) {
        sp_diag_set(x->diag, SP_ERR_TYPE, x->line, x->col,
                    "gfx_present tampon de pixels absent");
        return false;
    }
    memset(&frame, 0, sizeof(frame));
    frame.pixels = sp_bytes_data(bytes);
    frame.width = session->info.width;
    frame.height = session->info.height;
    frame.pitch = pitch;
    frame.format = session->info.format;
    frame.destination.x = px;
    frame.destination.y = py;
    frame.destination.width = w;
    frame.destination.height = h;
    frame.background.r = r;
    frame.background.g = g;
    frame.background.b = b;
    frame.background.a = a;
    status = NINA_GFX_PRESENT(session->native, &frame);
    if (status != NINA_GFX_OK) {
        return gfx_builtin_fail(x, status, "gfx_present");
    }
    *x->out = sp_value_bool(true);
    return true;
}

/* NeXS31 native surface operations (v0.9). These are NINA-level builtins
 * used by lib/gfx.nina, lib/nexs31.nina and lib/nexs31_assets.nina to leave
 * the per-pixel NINA loops; the seven NINA_GFX_* host backend calls are
 * unchanged. Host implementations live in src/surface.c and match the RV32
 * assembly kernels / target/rv32/rv32_ref.c bit for bit. */
static bool surface_i32_arg(SpBuiltinCtx *x, int arg, int32_t *out,
                            const char *what)
{
    int64_t v = 0;

    if (!sp_value_as_int(x->args[arg], &v) || v < INT32_MIN ||
        v > INT32_MAX) {
        sp_diag_set(x->diag, SP_ERR_TYPE, x->line, x->col,
                    "%s attend un entier 32 bits", what);
        return false;
    }
    *out = (int32_t)v;
    return true;
}

static bool surface_byte_arg(SpBuiltinCtx *x, int arg, uint8_t *out,
                             const char *what)
{
    int64_t v = 0;

    if (!sp_value_as_int(x->args[arg], &v) || v < 0 || v > 255) {
        sp_diag_set(x->diag, SP_ERR_TYPE, x->line, x->col,
                    "%s attend un entier 0..255", what);
        return false;
    }
    *out = (uint8_t)v;
    return true;
}

static bool surface_bytes_arg(SpBuiltinCtx *x, int arg, SpBytes **out,
                              const char *what)
{
    if (!sp_value_as_bytes(x->args[arg], out) || *out == NULL) {
        sp_diag_set(x->diag, SP_ERR_TYPE, x->line, x->col,
                    "%s attend un Bytes", what);
        return false;
    }
    return true;
}

static bool fn_surface_fill_rgba(SpBuiltinCtx *x)
{
    SpBytes *bytes = NULL;
    int32_t stride, width, height, px, py, w, h;
    uint8_t r, g, b, a;

    if (!surface_bytes_arg(x, 0, &bytes, "surface_fill_rgba pixels") ||
        !surface_i32_arg(x, 1, &stride, "surface_fill_rgba stride") ||
        !surface_i32_arg(x, 2, &width, "surface_fill_rgba width") ||
        !surface_i32_arg(x, 3, &height, "surface_fill_rgba height") ||
        !surface_i32_arg(x, 4, &px, "surface_fill_rgba x") ||
        !surface_i32_arg(x, 5, &py, "surface_fill_rgba y") ||
        !surface_i32_arg(x, 6, &w, "surface_fill_rgba w") ||
        !surface_i32_arg(x, 7, &h, "surface_fill_rgba h") ||
        !surface_byte_arg(x, 8, &r, "surface_fill_rgba red") ||
        !surface_byte_arg(x, 9, &g, "surface_fill_rgba green") ||
        !surface_byte_arg(x, 10, &b, "surface_fill_rgba blue") ||
        !surface_byte_arg(x, 11, &a, "surface_fill_rgba alpha")) {
        return false;
    }
    *x->out = sp_value_bool(sp_surface_fill_rgba(
        bytes->data, bytes->len, stride, width, height, px, py, w, h,
        (uint32_t)r | ((uint32_t)g << 8) | ((uint32_t)b << 16) |
            ((uint32_t)a << 24)));
    return true;
}

static bool fn_surface_rect_rgba(SpBuiltinCtx *x)
{
    SpBytes *bytes = NULL;
    int32_t stride, width, height, px, py, w, h;
    uint8_t r, g, b, a;

    if (!surface_bytes_arg(x, 0, &bytes, "surface_rect_rgba pixels") ||
        !surface_i32_arg(x, 1, &stride, "surface_rect_rgba stride") ||
        !surface_i32_arg(x, 2, &width, "surface_rect_rgba width") ||
        !surface_i32_arg(x, 3, &height, "surface_rect_rgba height") ||
        !surface_i32_arg(x, 4, &px, "surface_rect_rgba x") ||
        !surface_i32_arg(x, 5, &py, "surface_rect_rgba y") ||
        !surface_i32_arg(x, 6, &w, "surface_rect_rgba w") ||
        !surface_i32_arg(x, 7, &h, "surface_rect_rgba h") ||
        !surface_byte_arg(x, 8, &r, "surface_rect_rgba red") ||
        !surface_byte_arg(x, 9, &g, "surface_rect_rgba green") ||
        !surface_byte_arg(x, 10, &b, "surface_rect_rgba blue") ||
        !surface_byte_arg(x, 11, &a, "surface_rect_rgba alpha")) {
        return false;
    }
    *x->out = sp_value_bool(sp_surface_rect_rgba(
        bytes->data, bytes->len, stride, width, height, px, py, w, h, r, g, b,
        a));
    return true;
}

static bool fn_surface_fill_rgb565(SpBuiltinCtx *x)
{
    SpBytes *bytes = NULL;
    int32_t stride, width, height, px, py, w, h;
    uint8_t r, g, b, a;
    uint32_t pixel;

    if (!surface_bytes_arg(x, 0, &bytes, "surface_fill_rgb565 pixels") ||
        !surface_i32_arg(x, 1, &stride, "surface_fill_rgb565 stride") ||
        !surface_i32_arg(x, 2, &width, "surface_fill_rgb565 width") ||
        !surface_i32_arg(x, 3, &height, "surface_fill_rgb565 height") ||
        !surface_i32_arg(x, 4, &px, "surface_fill_rgb565 x") ||
        !surface_i32_arg(x, 5, &py, "surface_fill_rgb565 y") ||
        !surface_i32_arg(x, 6, &w, "surface_fill_rgb565 w") ||
        !surface_i32_arg(x, 7, &h, "surface_fill_rgb565 h") ||
        !surface_byte_arg(x, 8, &r, "surface_fill_rgb565 red") ||
        !surface_byte_arg(x, 9, &g, "surface_fill_rgb565 green") ||
        !surface_byte_arg(x, 10, &b, "surface_fill_rgb565 blue") ||
        !surface_byte_arg(x, 11, &a, "surface_fill_rgb565 alpha")) {
        return false;
    }
    (void)a; /* RGB565 stores no alpha; kept for GFXSurface#fill_rect parity */
    pixel = ((uint32_t)r >> 3) << 11 | ((uint32_t)g >> 2) << 5 |
            ((uint32_t)b >> 3);
    *x->out = sp_value_bool(sp_surface_fill_rgb565(
        bytes->data, bytes->len, stride, width, height, px, py, w, h, pixel));
    return true;
}

static bool surface_text_builtin(SpBuiltinCtx *x, bool rgb565)
{
    const char *name = rgb565 ? "surface_text_rgb565" : "surface_text_rgba";
    SpBytes *bytes = NULL;
    SpString *text = NULL;
    SpString *font = NULL;
    int32_t stride, width, height, clip_x, clip_y, clip_w, clip_h;
    int32_t px, py, scale;
    uint8_t r, g, b, a;
    bool ok;

    if (!surface_bytes_arg(x, 0, &bytes, "surface_text pixels") ||
        !surface_i32_arg(x, 1, &stride, "surface_text stride") ||
        !surface_i32_arg(x, 2, &width, "surface_text width") ||
        !surface_i32_arg(x, 3, &height, "surface_text height") ||
        !surface_i32_arg(x, 4, &clip_x, "surface_text clip_x") ||
        !surface_i32_arg(x, 5, &clip_y, "surface_text clip_y") ||
        !surface_i32_arg(x, 6, &clip_w, "surface_text clip_w") ||
        !surface_i32_arg(x, 7, &clip_h, "surface_text clip_h") ||
        !surface_i32_arg(x, 8, &px, "surface_text x") ||
        !surface_i32_arg(x, 9, &py, "surface_text y") ||
        !sp_value_as_string(x->args[10], &text) || text == NULL ||
        !sp_value_as_string(x->args[11], &font) || font == NULL) {
        if (!x->diag->has_error) {
            sp_diag_set(x->diag, SP_ERR_TYPE, x->line, x->col,
                        "%s attend Bytes, entiers, texte et font_data", name);
        }
        return false;
    }
    if (font->len < 665u) {
        sp_diag_set(x->diag, SP_ERR_LIMIT, x->line, x->col,
                    "%s font_data trop court (665 octets attendus)", name);
        return false;
    }
    if (!surface_i32_arg(x, 12, &scale, "surface_text scale") ||
        !surface_byte_arg(x, 13, &r, "surface_text red") ||
        !surface_byte_arg(x, 14, &g, "surface_text green") ||
        !surface_byte_arg(x, 15, &b, "surface_text blue") ||
        !surface_byte_arg(x, 16, &a, "surface_text alpha")) {
        return false;
    }
    if (rgb565) {
        ok = sp_surface_text_rgb565(
            bytes->data, bytes->len, stride, width, height, clip_x, clip_y,
            clip_w, clip_h, px, py, (const uint8_t *)text->bytes, text->len,
            (const uint8_t *)font->bytes, font->len, scale, r, g, b, a);
    } else {
        ok = sp_surface_text_rgba(
            bytes->data, bytes->len, stride, width, height, clip_x, clip_y,
            clip_w, clip_h, px, py, (const uint8_t *)text->bytes, text->len,
            (const uint8_t *)font->bytes, font->len, scale, r, g, b, a);
    }
    *x->out = sp_value_bool(ok);
    return true;
}

static bool fn_surface_text_rgba(SpBuiltinCtx *x)
{
    return surface_text_builtin(x, false);
}

static bool fn_surface_text_rgb565(SpBuiltinCtx *x)
{
    return surface_text_builtin(x, true);
}

static bool surface_text_cells_builtin(SpBuiltinCtx *x, bool rgb565)
{
    const char *name = rgb565 ? "surface_text_cells_rgb565" :
                                "surface_text_cells_rgba";
    SpBytes *bytes = NULL;
    SpString *text = NULL;
    SpString *font = NULL;
    int32_t stride, width, height, px, py, cell_w, cell_h;
    uint8_t r, g, b, a;
    bool ok;

    if (!surface_bytes_arg(x, 0, &bytes, "surface_text_cells pixels") ||
        !surface_i32_arg(x, 1, &stride, "surface_text_cells stride") ||
        !surface_i32_arg(x, 2, &width, "surface_text_cells width") ||
        !surface_i32_arg(x, 3, &height, "surface_text_cells height") ||
        !surface_i32_arg(x, 4, &px, "surface_text_cells x") ||
        !surface_i32_arg(x, 5, &py, "surface_text_cells y") ||
        !sp_value_as_string(x->args[6], &text) || text == NULL ||
        !sp_value_as_string(x->args[7], &font) || font == NULL) {
        if (!x->diag->has_error) {
            sp_diag_set(x->diag, SP_ERR_TYPE, x->line, x->col,
                        "%s attend Bytes, entiers, texte et font_data", name);
        }
        return false;
    }
    if (font->len < 665u) {
        sp_diag_set(x->diag, SP_ERR_LIMIT, x->line, x->col,
                    "%s font_data trop court (665 octets attendus)", name);
        return false;
    }
    if (!surface_i32_arg(x, 8, &cell_w, "surface_text_cells cell_width") ||
        !surface_i32_arg(x, 9, &cell_h, "surface_text_cells cell_height") ||
        !surface_byte_arg(x, 10, &r, "surface_text_cells red") ||
        !surface_byte_arg(x, 11, &g, "surface_text_cells green") ||
        !surface_byte_arg(x, 12, &b, "surface_text_cells blue") ||
        !surface_byte_arg(x, 13, &a, "surface_text_cells alpha")) {
        return false;
    }
    if (rgb565) {
        ok = sp_surface_text_cells_rgb565(
            bytes->data, bytes->len, stride, width, height, px, py,
            (const uint8_t *)text->bytes, text->len,
            (const uint8_t *)font->bytes, font->len, cell_w, cell_h, r, g, b, a);
    } else {
        ok = sp_surface_text_cells_rgba(
            bytes->data, bytes->len, stride, width, height, px, py,
            (const uint8_t *)text->bytes, text->len,
            (const uint8_t *)font->bytes, font->len, cell_w, cell_h, r, g, b, a);
    }
    *x->out = sp_value_bool(ok);
    return true;
}

static bool fn_surface_text_cells_rgba(SpBuiltinCtx *x)
{
    return surface_text_cells_builtin(x, false);
}

static bool fn_surface_text_cells_rgb565(SpBuiltinCtx *x)
{
    return surface_text_cells_builtin(x, true);
}

static bool surface_blit_builtin(SpBuiltinCtx *x, bool rgb565)
{
    SpBytes *dst = NULL;
    SpBytes *src = NULL;
    int32_t stride, dst_w, dst_h, clip_x, clip_y, clip_w, clip_h;
    int32_t src_w, src_h, bx, by, scale;
    bool ok;

    if (!surface_bytes_arg(x, 0, &dst, "surface_blit dst") ||
        !surface_i32_arg(x, 1, &stride, "surface_blit stride") ||
        !surface_i32_arg(x, 2, &dst_w, "surface_blit width") ||
        !surface_i32_arg(x, 3, &dst_h, "surface_blit height") ||
        !surface_i32_arg(x, 4, &clip_x, "surface_blit clip_x") ||
        !surface_i32_arg(x, 5, &clip_y, "surface_blit clip_y") ||
        !surface_i32_arg(x, 6, &clip_w, "surface_blit clip_w") ||
        !surface_i32_arg(x, 7, &clip_h, "surface_blit clip_h") ||
        !surface_bytes_arg(x, 8, &src, "surface_blit src") ||
        !surface_i32_arg(x, 9, &src_w, "surface_blit src_width") ||
        !surface_i32_arg(x, 10, &src_h, "surface_blit src_height") ||
        !surface_i32_arg(x, 11, &bx, "surface_blit x") ||
        !surface_i32_arg(x, 12, &by, "surface_blit y") ||
        !surface_i32_arg(x, 13, &scale, "surface_blit scale")) {
        return false;
    }
    if (rgb565) {
        ok = sp_surface_blit_rgb565(dst->data, dst->len, stride, dst_w, dst_h,
                                    clip_x, clip_y, clip_w, clip_h, src->data,
                                    src->len, src_w, src_h, bx, by, scale);
    } else {
        ok = sp_surface_blit_rgba(dst->data, dst->len, stride, dst_w, dst_h,
                                  clip_x, clip_y, clip_w, clip_h, src->data,
                                  src->len, src_w, src_h, bx, by, scale);
    }
    *x->out = sp_value_bool(ok);
    return true;
}

static bool fn_surface_blit_rgba(SpBuiltinCtx *x)
{
    return surface_blit_builtin(x, false);
}

static bool fn_surface_blit_rgb565(SpBuiltinCtx *x)
{
    return surface_blit_builtin(x, true);
}

static bool fn_surface_raster_poly(SpBuiltinCtx *x)
{
    SpBytes *bytes = NULL;
    int32_t width, height;
    SpArray *xs_arr = NULL;
    SpArray *ys_arr = NULL;
    int32_t xs[SP_SURFACE_POLY_MAX];
    int32_t ys[SP_SURFACE_POLY_MAX];
    size_t n, i;
    uint8_t r, g, b, a;

    if (!surface_bytes_arg(x, 0, &bytes, "surface_raster_poly pixels") ||
        !surface_i32_arg(x, 1, &width, "surface_raster_poly width") ||
        !surface_i32_arg(x, 2, &height, "surface_raster_poly height") ||
        !sp_value_as_array(x->args[3], &xs_arr) || xs_arr == NULL ||
        !sp_value_as_array(x->args[4], &ys_arr) || ys_arr == NULL) {
        sp_diag_set(x->diag, SP_ERR_TYPE, x->line, x->col,
                    "surface_raster_poly attend pixels, width, height, xs, ys");
        return false;
    }
    n = sp_array_length(xs_arr);
    if (n != sp_array_length(ys_arr) || n < 3 ||
        n > SP_SURFACE_POLY_MAX) {
        sp_diag_set(x->diag, SP_ERR_LIMIT, x->line, x->col,
                    "surface_raster_poly: 3..%d sommets attendus",
                    SP_SURFACE_POLY_MAX);
        return false;
    }
    for (i = 0; i < n; i++) {
        SpValue vx, vy;
        int64_t iv = 0;

        if (sp_array_get(xs_arr, (int64_t)i, &vx) != SP_INDEX_OK ||
            !sp_value_as_int(vx, &iv) || iv < INT32_MIN || iv > INT32_MAX) {
            sp_diag_set(x->diag, SP_ERR_TYPE, x->line, x->col,
                        "surface_raster_poly xs doit etre un tableau d'entiers");
            return false;
        }
        xs[i] = (int32_t)iv;
        if (sp_array_get(ys_arr, (int64_t)i, &vy) != SP_INDEX_OK ||
            !sp_value_as_int(vy, &iv) || iv < INT32_MIN || iv > INT32_MAX) {
            sp_diag_set(x->diag, SP_ERR_TYPE, x->line, x->col,
                        "surface_raster_poly ys doit etre un tableau d'entiers");
            return false;
        }
        ys[i] = (int32_t)iv;
    }
    if (!surface_byte_arg(x, 5, &r, "surface_raster_poly red") ||
        !surface_byte_arg(x, 6, &g, "surface_raster_poly green") ||
        !surface_byte_arg(x, 7, &b, "surface_raster_poly blue") ||
        !surface_byte_arg(x, 8, &a, "surface_raster_poly alpha")) {
        return false;
    }
    *x->out = sp_value_bool(sp_surface_raster_poly(
        bytes->data, bytes->len, width, height, xs, ys, (int32_t)n,
        (uint32_t)r | ((uint32_t)g << 8) | ((uint32_t)b << 16) |
            ((uint32_t)a << 24)));
    return true;
}

static bool gfx_event_value(SpBuiltinCtx *x, const NinaGfxEvent *event,
                            SpValue *out)
{
    SpArray *array;
    SpString *text;

    if (event->type == NINA_GFX_EVENT_NONE) {
        *out = sp_value_nil();
        return true;
    }
    array = sp_array_new(x->arena);
    if (array == NULL) {
        return gfx_builtin_oom(x, "gfx_poll event");
    }
    switch (event->type) {
    case NINA_GFX_EVENT_QUIT:
    case NINA_GFX_EVENT_CLOSE:
        if (!sp_array_push(x->arena, array,
                           sp_value_int((int64_t)event->type))) {
            goto oom;
        }
        break;
    case NINA_GFX_EVENT_RESIZE:
        if (!sp_array_push(x->arena, array,
                           sp_value_int((int64_t)event->type)) ||
            !sp_array_push(x->arena, array,
                           sp_value_int((int64_t)event->as.resize.width)) ||
            !sp_array_push(x->arena, array,
                           sp_value_int((int64_t)event->as.resize.height))) {
            goto oom;
        }
        break;
    case NINA_GFX_EVENT_KEY:
        if (!sp_array_push(x->arena, array,
                           sp_value_int((int64_t)event->type)) ||
            !sp_array_push(x->arena, array,
                           sp_value_int((int64_t)event->as.key.key)) ||
            !sp_array_push(x->arena, array,
                           sp_value_bool(event->as.key.pressed))) {
            goto oom;
        }
        break;
    case NINA_GFX_EVENT_TEXT:
        if (event->as.text.length > NINA_GFX_TEXT_MAX) {
            sp_diag_set(x->diag, SP_ERR_LIMIT, x->line, x->col,
                        "gfx_poll texte trop long");
            return false;
        }
        if (!sp_string_from_bytes(x->arena, event->as.text.bytes,
                                  (size_t)event->as.text.length, &text) ||
            !sp_array_push(x->arena, array, sp_value_int((int64_t)event->type)) ||
            !sp_array_push(x->arena, array, sp_value_string(text))) {
            goto oom;
        }
        break;
    case NINA_GFX_EVENT_POINTER:
        if (!sp_array_push(x->arena, array,
                           sp_value_int((int64_t)event->type)) ||
            !sp_array_push(x->arena, array,
                           sp_value_int((int64_t)event->as.pointer.x)) ||
            !sp_array_push(x->arena, array,
                           sp_value_int((int64_t)event->as.pointer.y)) ||
            !sp_array_push(x->arena, array,
                           sp_value_int((int64_t)event->as.pointer.buttons))) {
            goto oom;
        }
        break;
    case NINA_GFX_EVENT_TOUCH:
        if (!sp_array_push(x->arena, array,
                           sp_value_int((int64_t)event->type)) ||
            !sp_array_push(x->arena, array,
                           sp_value_int((int64_t)event->as.touch.x)) ||
            !sp_array_push(x->arena, array,
                           sp_value_int((int64_t)event->as.touch.y)) ||
            !sp_array_push(x->arena, array,
                           sp_value_int((int64_t)event->as.touch.id)) ||
            !sp_array_push(x->arena, array,
                           sp_value_bool(event->as.touch.down))) {
            goto oom;
        }
        break;
    default:
        sp_diag_set(x->diag, SP_ERR_UNSUPPORTED, x->line, x->col,
                    "gfx_poll type d'evenement inconnu");
        return false;
    }
    *out = sp_value_array(array);
    return true;

oom:
    return gfx_builtin_oom(x, "gfx_poll event");
}

static bool fn_gfx_poll(SpBuiltinCtx *x)
{
    SpGfxSession *session = NULL;
    NinaGfxEvent event;
    NinaGfxStatus status;

    if (!gfx_session_arg(x, 0, &session)) {
        return false;
    }
    memset(&event, 0, sizeof(event));
    status = NINA_GFX_POLL(session->native, &event);
    if (status != NINA_GFX_OK) {
        return gfx_builtin_fail(x, status, "gfx_poll");
    }
    if (event.type == NINA_GFX_EVENT_RESIZE) {
        if (event.as.resize.width == 0 || event.as.resize.height == 0) {
            sp_diag_set(x->diag, SP_ERR_TYPE, x->line, x->col,
                        "gfx_poll resize invalide");
            return false;
        }
        session->info.output_width = event.as.resize.width;
        session->info.output_height = event.as.resize.height;
    }
    return gfx_event_value(x, &event, x->out);
}

static bool fn_gfx_now_ns(SpBuiltinCtx *x)
{
    SpGfxSession *session = NULL;
    uint64_t now = 0;
    NinaGfxStatus status;

    if (!gfx_session_arg(x, 0, &session)) {
        return false;
    }
    status = NINA_GFX_NOW_NS(session->native, &now);
    if (status != NINA_GFX_OK) {
        return gfx_builtin_fail(x, status, "gfx_now_ns");
    }
    if (now > (uint64_t)INT64_MAX) {
        sp_diag_set(x->diag, SP_ERR_INTEGER_OVERFLOW, x->line, x->col,
                    "gfx_now_ns depasse INT64_MAX");
        return false;
    }
    *x->out = sp_value_int((int64_t)now);
    return true;
}

static bool fn_gfx_sleep_ns(SpBuiltinCtx *x)
{
    SpGfxSession *session = NULL;
    int64_t duration = 0;
    NinaGfxStatus status;

    if (!gfx_session_arg(x, 0, &session) ||
        !sp_value_as_int(x->args[1], &duration) || duration < 0) {
        if (!x->diag->has_error) {
            sp_diag_set(x->diag, SP_ERR_TYPE, x->line, x->col,
                        "gfx_sleep_ns attend une duree positive ou nulle");
        }
        return false;
    }
    status = NINA_GFX_SLEEP_NS(session->native, (uint64_t)duration);
    if (status != NINA_GFX_OK) {
        return gfx_builtin_fail(x, status, "gfx_sleep_ns");
    }
    *x->out = sp_value_bool(true);
    return true;
}

static bool fn_gfx_close(SpBuiltinCtx *x)
{
    SpGfxSession *session = NULL;
    NinaGfxStatus status;

    if (!gfx_session_arg(x, 0, &session)) {
        return false;
    }
    status = NINA_GFX_CLOSE(session->native);
    if (status != NINA_GFX_OK) {
        return gfx_builtin_fail(x, status, "gfx_close");
    }
    sp_gfx_session_mark_closed(session);
    *x->out = sp_value_bool(true);
    return true;
}

static bool fn_gfx_error(SpBuiltinCtx *x)
{
    const char *error = NINA_GFX_ERROR();
    SpString *string = NULL;

    if (error == NULL) {
        *x->out = sp_value_nil();
        return true;
    }
    if (!sp_string_from_bytes(x->arena, error, strlen(error), &string)) {
        return gfx_builtin_oom(x, "gfx_error");
    }
    *x->out = sp_value_string(string);
    return true;
}

/* Host Mach-shaped port/message adapter (src/mach.h). Eight builtins:
 * mach_port_allocate, mach_port_destroy, mach_port_deallocate,
 * mach_port_bootstrap_register, mach_port_bootstrap_lookup,
 * mach_msg_send, mach_msg_receive, mach_msg_pending. */
static bool mach_port_arg(SpBuiltinCtx *x, size_t index, int32_t *out,
                          const char *what)
{
    int64_t value = 0;

    if (!sp_value_as_int(x->args[index], &value) ||
        value < (int64_t)INT32_MIN || value > (int64_t)INT32_MAX) {
        sp_diag_set(x->diag, SP_ERR_TYPE, x->line, x->col,
                    "%s attend un nom de port entier", what);
        return false;
    }
    *out = (int32_t)value;
    return true;
}

static bool fn_mach_port_allocate(SpBuiltinCtx *x)
{
    *x->out = sp_value_int((int64_t)sp_mach_port_allocate());
    return true;
}

static bool fn_mach_port_destroy(SpBuiltinCtx *x)
{
    int32_t port = 0;

    if (!mach_port_arg(x, 0, &port, "mach_port_destroy")) {
        return false;
    }
    *x->out = sp_value_bool(sp_mach_port_destroy(port));
    return true;
}

static bool fn_mach_port_deallocate(SpBuiltinCtx *x)
{
    int32_t port = 0;

    if (!mach_port_arg(x, 0, &port, "mach_port_deallocate")) {
        return false;
    }
    *x->out = sp_value_bool(sp_mach_port_deallocate(port));
    return true;
}

static bool fn_mach_bootstrap_register(SpBuiltinCtx *x)
{
    SpString *name = NULL;
    int32_t port = 0;

    if (!sp_value_as_string(x->args[0], &name) || name == NULL) {
        sp_diag_set(x->diag, SP_ERR_TYPE, x->line, x->col,
                    "mach_port_bootstrap_register attend une chaine");
        return false;
    }
    if (!mach_port_arg(x, 1, &port, "mach_port_bootstrap_register")) {
        return false;
    }
    *x->out = sp_value_bool(sp_mach_bootstrap_register(name->bytes, name->len,
                                                       port));
    return true;
}

static bool fn_mach_bootstrap_lookup(SpBuiltinCtx *x)
{
    SpString *name = NULL;

    if (!sp_value_as_string(x->args[0], &name) || name == NULL) {
        sp_diag_set(x->diag, SP_ERR_TYPE, x->line, x->col,
                    "mach_port_bootstrap_lookup attend une chaine");
        return false;
    }
    *x->out = sp_value_int((int64_t)sp_mach_bootstrap_lookup(name->bytes,
                                                              name->len));
    return true;
}

static bool fn_mach_msg_send(SpBuiltinCtx *x)
{
    SpBytes *payload = NULL;
    int32_t port = 0;
    size_t len = 0;

    if (!mach_port_arg(x, 0, &port, "mach_msg_send")) {
        return false;
    }
    if (!sp_value_as_bytes(x->args[1], &payload) || payload == NULL) {
        sp_diag_set(x->diag, SP_ERR_TYPE, x->line, x->col,
                    "mach_msg_send attend un payload Bytes");
        return false;
    }
    len = sp_bytes_length(payload);
    if (len > (size_t)SP_MACH_MSG_MAX_BYTES) {
        sp_diag_set(x->diag, SP_ERR_LIMIT, x->line, x->col,
                    "mach_msg_send: message trop long (max %u octets)",
                    (unsigned)SP_MACH_MSG_MAX_BYTES);
        return false;
    }
    *x->out = sp_value_bool(sp_mach_msg_send(port, sp_bytes_data(payload),
                                             len));
    return true;
}

static bool fn_mach_msg_receive(SpBuiltinCtx *x)
{
    int32_t port = 0;
    uint8_t tmp[SP_MACH_MSG_MAX_BYTES];
    size_t len = 0;
    SpBytes *payload;

    if (!mach_port_arg(x, 0, &port, "mach_msg_receive")) {
        return false;
    }
    if (!sp_mach_msg_receive(port, tmp, sizeof(tmp), &len)) {
        *x->out = sp_value_nil();
        return true;
    }
    payload = sp_bytes_new(x->arena, len);
    if (payload == NULL) {
        sp_diag_set(x->diag, SP_ERR_OUT_OF_MEMORY, x->line, x->col,
                    "budget d'arene epuise (mach_msg_receive)");
        return false;
    }
    if (len > 0) {
        memcpy(payload->data, tmp, len);
    }
    *x->out = sp_value_bytes(payload);
    return true;
}

static bool fn_mach_msg_pending(SpBuiltinCtx *x)
{
    int32_t port = 0;

    if (!mach_port_arg(x, 0, &port, "mach_msg_pending")) {
        return false;
    }
    *x->out = sp_value_int((int64_t)sp_mach_port_pending(port));
    return true;
}

/* CP-78 — Vector (DISCOVERY.md §46 Option A) : buffer contigu de
 * double dans l'arène. `Vector.new(n)` est un builtin sans récepteur
 * (pseudo-classe sentinelle -5, comme Graph/Property). */
static bool fn_vector_new(SpBuiltinCtx *x)
{
    int64_t n = 0;
    SpVector *v;

    if (x->argc != 1 || !sp_value_as_int(x->args[0], &n) || n < 0) {
        sp_diag_set(x->diag, SP_ERR_TYPE, x->line, x->col,
                    "Vector.new attend un entier positif");
        return false;
    }
    if ((uint64_t)n > (uint64_t)SP_MAX_VECTOR_LEN) {
        sp_diag_set(x->diag, SP_ERR_LIMIT, x->line, x->col,
                    "Vector trop grand (max %zu)", SP_MAX_VECTOR_LEN);
        return false;
    }
    v = sp_vector_new(x->arena, (size_t)n);
    if (v == NULL) {
        sp_diag_set(x->diag, SP_ERR_OUT_OF_MEMORY, x->line, x->col,
                    "budget d'arene epuise (Vector.new)");
        return false;
    }
    *x->out = sp_value_vector(v);
    return true;
}

/* Helper : récepteur Vector + arité exacte. */
static bool vec_recv(SpBuiltinCtx *x, SpVector **out, size_t want_arity)
{
    if (!sp_value_as_vector(x->recv, out) || *out == NULL ||
        x->argc != want_arity) {
        return false;
    }
    return true;
}

static bool fn_vector_size(SpBuiltinCtx *x)
{
    SpVector *v = NULL;

    if (!vec_recv(x, &v, 0)) {
        sp_diag_set(x->diag, SP_ERR_INTERNAL, x->line, x->col,
                    "recepteur Vector attendu");
        return false;
    }
    *x->out = sp_value_int((int64_t)v->len);
    return true;
}

/* add/sub : opération binaire élément par élément, retourne self.
 * Contrat : tailles égales. */
static bool vector_addsub(SpBuiltinCtx *x, bool is_add)
{
    SpVector *a = NULL, *b = NULL;
    size_t i;

    if (!vec_recv(x, &a, 1) || !sp_value_as_vector(x->args[0], &b) ||
        b == NULL) {
        sp_diag_set(x->diag, SP_ERR_TYPE, x->line, x->col,
                    "Vector#%s attend un Vector", is_add ? "add" : "sub");
        return false;
    }
    if (a->len != b->len) {
        sp_diag_set(x->diag, SP_ERR_LIMIT, x->line, x->col,
                    "Vector#%s : tailles differentes (%zu vs %zu)",
                    is_add ? "add" : "sub", a->len, b->len);
        return false;
    }
    for (i = 0; i < a->len; i++) {
        a->data[i] = is_add ? a->data[i] + b->data[i]
                            : a->data[i] - b->data[i];
    }
    *x->out = x->recv;
    return true;
}

static bool fn_vector_add(SpBuiltinCtx *x)
{
    return vector_addsub(x, true);
}

static bool fn_vector_sub(SpBuiltinCtx *x)
{
    return vector_addsub(x, false);
}

static bool fn_vector_scale(SpBuiltinCtx *x)
{
    SpVector *a = NULL;
    double k = 0.0;
    size_t i;

    if (!vec_recv(x, &a, 1)) {
        sp_diag_set(x->diag, SP_ERR_TYPE, x->line, x->col,
                    "Vector#scale attend un nombre");
        return false;
    }
    if (x->args[0].tag == SP_VAL_FLOAT) {
        k = x->args[0].as.floating;
    } else if (x->args[0].tag == SP_VAL_INT) {
        k = (double)x->args[0].as.integer;
    } else if (x->args[0].tag == SP_VAL_DECIMAL) { /* CP-48 */
        k = (double)x->args[0].as.decimal / (double)SP_DEC_SCALE;
    } else {
        sp_diag_set(x->diag, SP_ERR_TYPE, x->line, x->col,
                    "Vector#scale attend un Float, Decimal ou Integer");
        return false;
    }
    for (i = 0; i < a->len; i++) {
        a->data[i] *= k;
    }
    *x->out = x->recv;
    return true;
}

static bool fn_vector_dot(SpBuiltinCtx *x)
{
    SpVector *a = NULL, *b = NULL;
    double acc = 0.0;
    size_t i;

    if (!vec_recv(x, &a, 1) || !sp_value_as_vector(x->args[0], &b) ||
        b == NULL) {
        sp_diag_set(x->diag, SP_ERR_TYPE, x->line, x->col,
                    "Vector#dot attend un Vector");
        return false;
    }
    if (a->len != b->len) {
        sp_diag_set(x->diag, SP_ERR_LIMIT, x->line, x->col,
                    "Vector#dot : tailles differentes (%zu vs %zu)",
                    a->len, b->len);
        return false;
    }
    for (i = 0; i < a->len; i++) {
        acc += a->data[i] * b->data[i];
    }
    *x->out = sp_value_float(acc);
    return true;
}

static bool fn_vector_sum(SpBuiltinCtx *x)
{
    SpVector *a = NULL;
    double acc = 0.0;
    size_t i;

    if (!vec_recv(x, &a, 0)) {
        sp_diag_set(x->diag, SP_ERR_INTERNAL, x->line, x->col,
                    "recepteur Vector attendu");
        return false;
    }
    for (i = 0; i < a->len; i++) {
        acc += a->data[i];
    }
    *x->out = sp_value_float(acc);
    return true;
}

static bool fn_vector_map_square(SpBuiltinCtx *x)
{
    SpVector *a = NULL;
    size_t i;

    if (!vec_recv(x, &a, 0)) {
        sp_diag_set(x->diag, SP_ERR_INTERNAL, x->line, x->col,
                    "recepteur Vector attendu");
        return false;
    }
    for (i = 0; i < a->len; i++) {
        a->data[i] = a->data[i] * a->data[i];
    }
    *x->out = x->recv;
    return true;
}

static bool fn_vector_fill(SpBuiltinCtx *x)
{
    SpVector *a = NULL;
    double k = 0.0;
    size_t i;

    if (!vec_recv(x, &a, 1)) {
        sp_diag_set(x->diag, SP_ERR_TYPE, x->line, x->col,
                    "Vector#fill attend un nombre");
        return false;
    }
    if (x->args[0].tag == SP_VAL_FLOAT) {
        k = x->args[0].as.floating;
    } else if (x->args[0].tag == SP_VAL_INT) {
        k = (double)x->args[0].as.integer;
    } else if (x->args[0].tag == SP_VAL_DECIMAL) { /* CP-48 */
        k = (double)x->args[0].as.decimal / (double)SP_DEC_SCALE;
    } else {
        sp_diag_set(x->diag, SP_ERR_TYPE, x->line, x->col,
                    "Vector#fill attend un Float, Decimal ou Integer");
        return false;
    }
    for (i = 0; i < a->len; i++) {
        a->data[i] = k;
    }
    *x->out = x->recv;
    return true;
}

/* CP-78 : Vector#swap_with(other) — échange O(1) des buffers (DP 2 tampons). */
static bool fn_vector_swap_with(SpBuiltinCtx *x)
{
    SpVector *a = NULL, *b = NULL;
    size_t tlen;
    double *tdata;

    if (!vec_recv(x, &a, 1) || !sp_value_as_vector(x->args[0], &b) ||
        b == NULL) {
        sp_diag_set(x->diag, SP_ERR_TYPE, x->line, x->col,
                    "Vector#swap_with attend un Vector");
        return false;
    }
    tlen = a->len; tdata = a->data;
    a->len = b->len; a->data = b->data;
    b->len = tlen; b->data = tdata;
    *x->out = x->recv;
    return true;
}

/* CP-77 : Array#swap_with(other) — échange les buffers internes O(1).
 * Contrat : argument Array (tailles quelconques). Retourne self. */
static bool fn_array_swap_with(SpBuiltinCtx *x)
{
    SpArray *a = NULL, *b = NULL;
    size_t tlen, tcap;
    SpValue *titems;

    if (!sp_value_as_array(x->recv, &a) || x->argc != 1 ||
        !sp_value_as_array(x->args[0], &b)) {
        sp_diag_set(x->diag, SP_ERR_TYPE, x->line, x->col,
                    "Array#swap_with attend un Array");
        return false;
    }
    tlen = a->len; tcap = a->capacity; titems = a->items;
    a->len = b->len; a->capacity = b->capacity; a->items = b->items;
    b->len = tlen; b->capacity = tcap; b->items = titems;
    *x->out = x->recv;
    return true;
}

/* ---------------------------------------------------------------- */
/* Horloge (CP-25) — benchmark uniquement, JAMAIS en fixture golden  */
/* ---------------------------------------------------------------- */

/* clock_ms() -> entier : millisecondes de l'horloge monotone
 * (CLOCK_MONOTONIC). Non déterministe : réservé aux benchmarks
 * (examples/bench_each.rb, DISCOVERY.md §16.4). */
static bool fn_clock_ms(SpBuiltinCtx *x)
{
    struct timespec ts;

    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0) {
        sp_diag_set(x->diag, SP_ERR_IO, x->line, x->col,
                    "clock_gettime indisponible");
        return false;
    }
    *x->out = sp_value_int((int64_t)ts.tv_sec * 1000 +
                           (int64_t)(ts.tv_nsec / 1000000));
    return true;
}

/* Stück M4 : sleep_ms(ms) -> nil : suspend le thread courant (0..3600000 ms). */
static bool fn_sleep_ms(SpBuiltinCtx *x)
{
    int64_t ms = 0;
    struct timespec req;
    struct timespec rem;

    if (!sp_value_as_int(x->args[0], &ms) || ms < 0 || ms > 3600000) {
        sp_diag_set(x->diag, SP_ERR_TYPE, x->line, x->col,
                    "sleep_ms attend une duree entiere 0..3600000");
        return false;
    }
    req.tv_sec = (time_t)(ms / 1000);
    req.tv_nsec = (long)((ms % 1000) * 1000000);
    while (nanosleep(&req, &rem) != 0 && errno == EINTR) {
        req = rem;
    }
    *x->out = sp_value_nil();
    return true;
}

/* NINAPS : time_now() -> entier : secondes epoch UTC (CLOCK_REALTIME). */
static bool fn_time_now(SpBuiltinCtx *x)
{
    struct timespec ts;

    if (clock_gettime(CLOCK_REALTIME, &ts) != 0) {
        sp_diag_set(x->diag, SP_ERR_IO, x->line, x->col,
                    "time_now: clock_gettime a echoue");
        return false;
    }
    *x->out = sp_value_int((int64_t)ts.tv_sec);
    return true;
}

/* NINAPS : file_lock(path) -> fd : flock(LOCK_EX) bloquant sur un
 * fichier de verrou (cree si absent, mode 0600). */
static bool fn_file_lock(SpBuiltinCtx *x)
{
    SpString *path = NULL;
    char pbuf[4096];
    int fd;

    if (!sp_value_as_string(x->args[0], &path) || path == NULL) {
        sp_diag_set(x->diag, SP_ERR_TYPE, x->line, x->col,
                    "file_lock attend une chaine (chemin)");
        return false;
    }
    if (path->len >= sizeof(pbuf)) {
        sp_diag_set(x->diag, SP_ERR_IO, x->line, x->col,
                    "file_lock: chemin trop long");
        return false;
    }
    memcpy(pbuf, path->bytes, path->len);
    pbuf[path->len] = '\0';
    fd = open(pbuf, O_CREAT | O_RDWR, 0600);
    if (fd < 0) {
        sp_diag_set(x->diag, SP_ERR_IO, x->line, x->col,
                    "file_lock: open a echoue: %s", strerror(errno));
        return false;
    }
    while (flock(fd, LOCK_EX) != 0) {
        if (errno == EINTR) {
            continue;
        }
        sp_diag_set(x->diag, SP_ERR_IO, x->line, x->col,
                    "file_lock: flock a echoue: %s", strerror(errno));
        (void)close(fd);
        return false;
    }
    *x->out = sp_value_int((int64_t)fd);
    return true;
}

/* NINAPS : file_unlock(fd) -> bool : deverrouille et ferme le fd. */
static bool fn_file_unlock(SpBuiltinCtx *x)
{
    int64_t fd;

    if (!sp_value_as_int(x->args[0], &fd) || fd < 0) {
        sp_diag_set(x->diag, SP_ERR_TYPE, x->line, x->col,
                    "file_unlock attend un descripteur entier >= 0");
        return false;
    }
    (void)flock((int)fd, LOCK_UN);
    (void)close((int)fd);
    *x->out = sp_value_bool(true);
    return true;
}

/* CP-46 : tcp_poll(fd, timeout_ms) -> bool : poll() en lecture sur le
 * descripteur (accept non bloquant dans la boucle serveur). */
static bool fn_tcp_poll(SpBuiltinCtx *x)
{
    int64_t fd, tmo;
    struct pollfd pfd;
    int r;

    if (!sp_value_as_int(x->args[0], &fd) ||
        !sp_value_as_int(x->args[1], &tmo)) {
        sp_diag_set(x->diag, SP_ERR_TYPE, x->line, x->col,
                    "tcp_poll attend (descripteur, timeout_ms)");
        return false;
    }
    if (sp_tls_is_active((int)fd) && sp_tls_pending((int)fd) > 0) {
        *x->out = sp_value_bool(true);
        return true;
    }
    pfd.fd = (int)fd;
    pfd.events = POLLIN;
    r = poll(&pfd, 1, (int)tmo);
    if (r < 0) {
        if (errno == EINTR) {
            r = 0; /* signal reçu (SIGTERM/SIGINT) — l'appelant doit checker shutdown() */
        } else {
            sp_diag_set(x->diag, SP_ERR_IO, x->line, x->col,
                        "tcp_poll: poll() a echoue");
            return false;
        }
    }
    *x->out = sp_value_bool(r > 0 && (pfd.revents & POLLIN) != 0);
    return true;
}

/* CP-74 : require "path" — charge et exécute le fichier une seule fois
 * (registry dans prog->required), résolu en append dans le programme
 * courant. */
static bool fn_require(SpBuiltinCtx *x)
{
    SpString *path = NULL;
    char *pbuf;
    SpProgram *prog;
    SpClass ***klasses;

    if (!sp_value_as_string(x->args[0], &path) || path == NULL) {
        sp_diag_set(x->diag, SP_ERR_TYPE, x->line, x->col,
                    "require attend une chaine (chemin)");
        return false;
    }
    prog = sp_eval_prog_context();
    klasses = sp_eval_klasses_context();
    if (prog == NULL || klasses == NULL) {
        sp_diag_set(x->diag, SP_ERR_UNSUPPORTED, x->line, x->col,
                    "require hors contexte programme");
        return false;
    }
    pbuf = sp_arena_alloc(x->arena, path->len + 1);
    if (pbuf == NULL) {
        sp_diag_set(x->diag, SP_ERR_OUT_OF_MEMORY, x->line, x->col,
                    "budget d'arene epuise (require)");
        return false;
    }
    memcpy(pbuf, path->bytes, path->len);
    pbuf[path->len] = '\0';
    if (!sp_eval_require(x->arena, x->diag, prog, klasses, pbuf, path->len)) {
        if (!x->diag->has_error) {
            sp_diag_set(x->diag, SP_ERR_IO, x->line, x->col,
                        "require: chargement impossible");
        }
        return false;
    }
    *x->out = sp_value_bool(true);
    return true;
}

/* CP-45 : read_file(path) -> chaîne (contenu brut du fichier, lu en
 * mémoire dans l'arène ; "" si vide). Sert à servir des fichiers
 * statiques (./www) depuis un serveur REGAL. */
static bool fn_read_file(SpBuiltinCtx *x)
{
    SpString *path = NULL;
    FILE *f;
    char *buf;
    size_t len = 0, cap = 65536;
    SpString *out = NULL;

    if (!sp_value_as_string(x->args[0], &path) || path == NULL) {
        sp_diag_set(x->diag, SP_ERR_TYPE, x->line, x->col,
                    "read_file attend une chaine (chemin)");
        return false;
    }
    {
        char pbuf[4096];

        if (path->len >= sizeof(pbuf)) {
            sp_diag_set(x->diag, SP_ERR_LIMIT, x->line, x->col,
                        "chemin trop long (read_file)");
            return false;
        }
        memcpy(pbuf, path->bytes, path->len);
        pbuf[path->len] = '\0';
        f = fopen(pbuf, "rb");
    }
    if (f == NULL) {
        sp_diag_set(x->diag, SP_ERR_IO, x->line, x->col,
                    "read_file: fichier introuvable");
        return false;
    }
    buf = sp_arena_alloc(x->arena, cap);
    if (buf == NULL) {
        (void)fclose(f);
        sp_diag_set(x->diag, SP_ERR_OUT_OF_MEMORY, x->line, x->col,
                    "budget d'arene epuise (read_file)");
        return false;
    }
    for (;;) {
        size_t n;

        if (len + 1 >= cap) {
            char *nb;

            cap *= 2;
            nb = sp_arena_alloc(x->arena, cap);
            if (nb == NULL) {
                (void)fclose(f);
                sp_diag_set(x->diag, SP_ERR_OUT_OF_MEMORY, x->line, x->col,
                            "budget d'arene epuise (read_file)");
                return false;
            }
            memcpy(nb, buf, len);
            buf = nb;
        }
        n = fread(buf + len, 1, cap - len - 1, f);
        len += n;
        if (n == 0) {
            break;
        }
    }
    (void)fclose(f);
    if (!sp_string_from_bytes(x->arena, buf, len, &out)) {
        sp_diag_set(x->diag, SP_ERR_OUT_OF_MEMORY, x->line, x->col,
                    "budget d'arene epuise (read_file)");
        return false;
    }
    *x->out = sp_value_string(out);
    return true;
}

/* CP-59 : write_file(path, data) / append_file(path, data) -> entier
 * (octets écrits). data doit être une String (séquence d'octets,
 * binaire-compris) ; écriture directe depuis l'arène, aucun tampon
 * intermédiaire (check-alloc reste vert). Patron de fn_read_file :
 * chemin dans un tampon de pile 4096. */
static bool fn_write_file_mode(SpBuiltinCtx *x, const char *mode)
{
    SpString *path = NULL, *data = NULL;
    FILE *f;
    char pbuf[4096];
    size_t total = 0;

    if (!sp_value_as_string(x->args[0], &path) || path == NULL) {
        sp_diag_set(x->diag, SP_ERR_TYPE, x->line, x->col,
                    "attend une chaine (chemin)");
        return false;
    }
    if (!sp_value_as_string(x->args[1], &data) || data == NULL) {
        sp_diag_set(x->diag, SP_ERR_TYPE, x->line, x->col,
                    "attend une chaine (donnees)");
        return false;
    }
    if (path->len >= sizeof(pbuf)) {
        sp_diag_set(x->diag, SP_ERR_LIMIT, x->line, x->col,
                    "chemin trop long");
        return false;
    }
    memcpy(pbuf, path->bytes, path->len);
    pbuf[path->len] = '\0';
    f = fopen(pbuf, mode);
    if (f == NULL) {
        sp_diag_set(x->diag, SP_ERR_IO, x->line, x->col,
                    "fichier inouvrable en ecriture");
        return false;
    }
    while (total < data->len) {
        size_t n = fwrite(data->bytes + total, 1, data->len - total, f);

        if (n == 0) {
            (void)fclose(f);
            sp_diag_set(x->diag, SP_ERR_IO, x->line, x->col,
                        "ecriture incomplete");
            return false;
        }
        total += n;
    }
    if (fclose(f) != 0) {
        sp_diag_set(x->diag, SP_ERR_IO, x->line, x->col,
                    "fermeture echouee");
        return false;
    }
    *x->out = sp_value_int((int64_t)total);
    return true;
}

static bool fn_write_file(SpBuiltinCtx *x)
{
    return fn_write_file_mode(x, "wb");
}

static bool fn_append_file(SpBuiltinCtx *x)
{
    return fn_write_file_mode(x, "ab");
}

/* ---------------------------------------------------------------- */
/* Array#each acteur-par-élément (CP-26, DISCOVERY.md §16.2 point 5) */
/* ---------------------------------------------------------------- */

/* Pour chaque élément : spawn d'un acteur-bloc + deep-copy de
 * l'élément dans sa mailbox. Quand le pool atteint SP_ACTOR_MAX, le
 * scheduler coopératif est drainé (vagues bornées en mémoire), puis
 * retentative ; un drain final a lieu avant le retour (each est
 * synchrone, ordre de sortie = ordre du tableau, déterministe).
 * Retourne le récepteur (sémantique Ruby). Un crash d'acteur-bloc
 * propage le diagnostic du premier crash dans le diag appelant. */
/* CP-49 — helper partagé Array#each / Hash#each : spawn un acteur-bloc
 * et lui pousser `msg` (deep-copy inter-arènes). */
static bool spawn_block_actor(SpBuiltinCtx *x, SpVm *sup, SpValue msg)
{
    SpActor *a;
    SpValue copy;
    SpCopyStatus st = SP_COPY_OK; /* CP-57 phase 1 : scalaire = pas de copie */

    a = sp_actor_spawn_block(x->actors, &sup->opts, sup->source_path,
                             x->block);
    if (a == NULL) {
        /* pool plein : drainer le scheduler (vagues de
         * SP_ACTOR_MAX), puis retenter le spawn */
        SpSchedStatus s = sp_scheduler_run(x->actors, sp_actor_step);

        if (s == SP_SCHED_CRASH) {
            if (!x->diag->has_error) {
                *x->diag = x->actors->first_crash_diag;
            }
            return false;
        }
        a = sp_actor_spawn_block(x->actors, &sup->opts,
                                 sup->source_path, x->block);
        if (a == NULL) {
            sp_diag_set(x->diag, SP_ERR_LIMIT, x->line, x->col,
                        "nombre max d'acteurs atteint (max %zu)",
                        SP_ACTOR_MAX);
            return false;
        }
    }
    /* CP-57 phase 1 (ACTOR_GC_CODING_PLAN.md §2, option 4 §0.4) :
     * transfert de propriété one-shot — un scalaire (nil/bool/int/
     * decimal) est une valeur, pas un pointeur : aucun deep-copy
     * nécessaire, le message est transféré tel quel (msg_owned).
     * Les conteneurs (string/array/hash) restent deep-copiés : le
     * superviseur conserve la référence de l'élément du tableau
     * (règle d'isolation DISCOVERY.md §25.2, aucun pointeur mutable
     * partagé entre arènes). */
    switch (msg.tag) {
    case SP_VAL_NIL:
    case SP_VAL_BOOL:
    case SP_VAL_INT:
    case SP_VAL_DECIMAL:
        copy = msg;
        a->msg_owned = true;
        break;
    default:
        a->msg_owned = false;
        /* CP-57 phase 2 : le message conteneur est deep-copié dans
         * l'arène JEUNE de l'acteur (recyclée au tour scheduler) ;
         * il est promu dans l'arène principale à actor_receive. */
        st = sp_value_deep_copy(&a->young, msg, 0, &copy);
        break;
    }
    if (!a->msg_owned) {
        if (st == SP_COPY_OOM) {
            sp_diag_set(x->diag, SP_ERR_OUT_OF_MEMORY, x->line, x->col,
                        "budget d'arene de l'acteur epuise (copie du "
                        "message)");
            return false;
        }
        if (st == SP_COPY_DEPTH) {
            sp_diag_set(x->diag, SP_ERR_LIMIT, x->line, x->col,
                        "profondeur max de copie de message atteinte "
                        "(%zu)", SP_COPY_DEPTH_MAX);
            return false;
        }
        if (st != SP_COPY_OK) {
            sp_diag_set(x->diag, SP_ERR_UNSUPPORTED, x->line, x->col,
                        "les objets/classes/blocs ne passent pas entre "
                        "acteurs (deep-copy uniquement)");
            return false;
        }
    }
    if (!sp_mailbox_push(&a->mailbox, copy)) {
        sp_diag_set(x->diag, SP_ERR_MAILBOX_FULL, x->line, x->col,
                    "mailbox de l'acteur pleine (max %zu)",
                    SP_MAILBOX_CAP);
        return false;
    }
    return true;
}

/* Extrait le nombre de paramètres du bloc attaché (AST ou bytecode). */
static bool each_param_count(SpBuiltinCtx *x, size_t *out)
{
    const SpAstNode *bn;

    if (x->ast == NULL) {
        /* CP-43 : mode bytecode — x->block est le pc du corps, le
         * nombre de paramètres vient de la table du bytecode */
        *out = sp_bc_block_param_count(sp_bc_current(), x->block);
        return true;
    }
    bn = sp_ast_get((SpAst *)x->ast, x->block);
    if (bn == NULL || bn->kind != SP_NODE_BLOCK_LIT) {
        sp_diag_set(x->diag, SP_ERR_INTERNAL, x->line, x->col,
                    "bloc attache illisible (interne)");
        return false;
    }
    *out = bn->op;
    return true;
}

static bool fn_each(SpBuiltinCtx *x)
{
    SpArray *arr = NULL;
    SpVm *sup;
    size_t param_count;
    size_t len;
    size_t i;

    if (!sp_value_as_array(x->recv, &arr)) {
        sp_diag_set(x->diag, SP_ERR_INTERNAL, x->line, x->col,
                    "recepteur Array attendu");
        return false;
    }
    if (x->actors == NULL || x->actors->supervisor_vm == NULL) {
        sp_diag_set(x->diag, SP_ERR_UNSUPPORTED, x->line, x->col,
                    "Array#each avec bloc exige la feature Actor");
        return false;
    }
    if (x->block == SP_NODE_INVALID) {
        sp_diag_set(x->diag, SP_ERR_UNSUPPORTED, x->line, x->col,
                    "Array#each exige un bloc : a.each { |x| ... }");
        return false;
    }
    if (!each_param_count(x, &param_count)) {
        return false;
    }
    if (param_count > 2) {
        sp_diag_set(x->diag, SP_ERR_ARITY, x->line, x->col,
                    "bloc de each : 0, 1 ou 2 parametres max, %zu "
                    "fourni(s)", param_count);
        return false;
    }
    sup = x->actors->supervisor_vm;
    len = sp_array_length(arr);
    for (i = 0; i < len; i++) {
        SpValue elem = sp_value_nil();
        SpValue msg = sp_value_nil();

        if (sp_array_get(arr, (int64_t)i, &elem) != SP_INDEX_OK) {
            sp_diag_set(x->diag, SP_ERR_INTERNAL, x->line, x->col,
                        "element de tableau illisible (interne)");
            return false;
        }
        if (param_count >= 2) {
            /* |x, i| : message = [élément, index] */
            SpArray *pair = sp_array_new(x->arena);

            if (pair == NULL ||
                !sp_array_push(x->arena, pair, elem) ||
                !sp_array_push(x->arena, pair, sp_value_int((int64_t)i))) {
                sp_diag_set(x->diag, SP_ERR_OUT_OF_MEMORY, x->line,
                            x->col,
                            "budget d'arene epuise (message [elem, "
                            "index])");
                return false;
            }
            msg = sp_value_array(pair);
        } else {
            msg = elem;
        }
        if (!spawn_block_actor(x, sup, msg)) {
            return false;
        }
    }
    /* drain final : tous les acteurs-bloc restants s'exécutent avant
     * le retour de each (synchrone) */
    {
        SpSchedStatus s = sp_scheduler_run(x->actors, sp_actor_step);

        if (s == SP_SCHED_CRASH) {
            if (!x->diag->has_error) {
                *x->diag = x->actors->first_crash_diag;
            }
            return false;
        }
        if (s == SP_SCHED_LIMIT) {
            sp_diag_set(x->diag, SP_ERR_LIMIT, x->line, x->col,
                        "acteur bloque ou tours max du scheduler "
                        "atteints");
            return false;
        }
    }
    *x->out = x->recv; /* each retourne le récepteur (comme CRuby) */
    return true;
}

/* CP-49 — Hash#has_key(k) -> bool (clé String exigée). */
static bool fn_hash_has_key(SpBuiltinCtx *x)
{
    SpHash *h = NULL;
    SpString *ks = NULL;

    if (!sp_value_as_hash(x->recv, &h) ||
        !sp_value_as_string(x->args[0], &ks)) {
        sp_diag_set(x->diag, SP_ERR_TYPE, x->line, x->col,
                    "has_key attend un hash et une cle String (MVP)");
        return false;
    }
    *x->out = sp_value_bool(sp_hash_has_key(h, ks));
    return true;
}

/* CP-49 — Hash#keys / Hash#values -> Array dans l'ordre d'insertion. */
static bool fn_hash_keys_values(SpBuiltinCtx *x, bool keys)
{
    SpHash *h = NULL;
    SpArray *out = NULL;
    SpHashNode *n;

    if (!sp_value_as_hash(x->recv, &h)) {
        sp_diag_set(x->diag, SP_ERR_INTERNAL, x->line, x->col,
                    "recepteur Hash attendu");
        return false;
    }
    out = sp_array_new(x->arena);
    if (out == NULL) {
        sp_diag_set(x->diag, SP_ERR_OUT_OF_MEMORY, x->line, x->col,
                    "budget d'arene epuise (keys/values)");
        return false;
    }
    for (n = h->head; n != NULL; n = n->order_next) {
        SpValue v = keys ? sp_value_string(n->key) : n->value;

        if (!sp_array_push(x->arena, out, v)) {
            sp_diag_set(x->diag, SP_ERR_OUT_OF_MEMORY, x->line, x->col,
                        "budget d'arene epuise (keys/values)");
            return false;
        }
    }
    *x->out = sp_value_array(out);
    return true;
}

static bool fn_hash_keys(SpBuiltinCtx *x)
{
    return fn_hash_keys_values(x, true);
}

static bool fn_hash_values(SpBuiltinCtx *x)
{
    return fn_hash_keys_values(x, false);
}

/* CP-49 — Hash#each { |k, v| ... } : un acteur-bloc par entrée, message
 * [clé, valeur] (tableau de 2) pour 1 ou 2 paramètres, nil sinon. */
static bool fn_hash_each(SpBuiltinCtx *x)
{
    SpHash *h = NULL;
    SpVm *sup;
    size_t param_count;
    SpHashNode *n;

    if (!sp_value_as_hash(x->recv, &h)) {
        sp_diag_set(x->diag, SP_ERR_INTERNAL, x->line, x->col,
                    "recepteur Hash attendu");
        return false;
    }
    if (x->actors == NULL || x->actors->supervisor_vm == NULL) {
        sp_diag_set(x->diag, SP_ERR_UNSUPPORTED, x->line, x->col,
                    "Hash#each avec bloc exige la feature Actor");
        return false;
    }
    if (x->block == SP_NODE_INVALID) {
        sp_diag_set(x->diag, SP_ERR_UNSUPPORTED, x->line, x->col,
                    "Hash#each exige un bloc : h.each { |k, v| ... }");
        return false;
    }
    if (!each_param_count(x, &param_count)) {
        return false;
    }
    if (param_count > 2) {
        sp_diag_set(x->diag, SP_ERR_ARITY, x->line, x->col,
                    "bloc de each : 0, 1 ou 2 parametres max, %zu "
                    "fourni(s)", param_count);
        return false;
    }
    sup = x->actors->supervisor_vm;
    for (n = h->head; n != NULL; n = n->order_next) {
        SpValue msg = sp_value_nil();

        if (param_count >= 1) {
            /* |k, v| ou |kv| : message = [clé, valeur] */
            SpArray *pair = sp_array_new(x->arena);

            if (pair == NULL ||
                !sp_array_push(x->arena, pair, sp_value_string(n->key)) ||
                !sp_array_push(x->arena, pair, n->value)) {
                sp_diag_set(x->diag, SP_ERR_OUT_OF_MEMORY, x->line,
                            x->col,
                            "budget d'arene epuise (message [cle, val])");
                return false;
            }
            msg = sp_value_array(pair);
        }
        if (!spawn_block_actor(x, sup, msg)) {
            return false;
        }
    }
    {
        SpSchedStatus s = sp_scheduler_run(x->actors, sp_actor_step);

        if (s == SP_SCHED_CRASH) {
            if (!x->diag->has_error) {
                *x->diag = x->actors->first_crash_diag;
            }
            return false;
        }
        if (s == SP_SCHED_LIMIT) {
            sp_diag_set(x->diag, SP_ERR_LIMIT, x->line, x->col,
                        "acteur bloque ou tours max du scheduler "
                        "atteints");
            return false;
        }
    }
    *x->out = x->recv;
    return true;
}

/* CP-30 — to_s(x) : conversion en chaîne (nil -> "", bool, entier
 * décimal, chaîne inchangée ; autres types refusés). */
/* CP-60 : float(x) — conversion explicite en IEEE 754 binary64
 * (nom en minuscules : un identificateur capitalisé est un nom de
 * classe pour le lexer) :
 * float -> lui-même, int -> double, décimal -> double (mantissa /
 * 10^9) ; autre type -> SP_ERR_TYPE. */
static bool fn_float(SpBuiltinCtx *x)
{
    SpValue v = x->args[0];

    switch (v.tag) {
    case SP_VAL_FLOAT:
        *x->out = v;
        return true;
    case SP_VAL_INT:
        *x->out = sp_value_float((double)v.as.integer);
        return true;
    case SP_VAL_DECIMAL:
        *x->out = sp_value_float((double)v.as.decimal / (double)SP_DEC_SCALE);
        return true;
    default:
        sp_diag_set(x->diag, SP_ERR_TYPE, x->line, x->col,
                    "float attend un nombre (entier, decimal ou float)");
        return false;
    }
}

/* CP-62 — Graph natif (DISCOVERY.md §32, GRAPH_CODING_PLAN.md).
 * `Graph.new` / `Graph.load(path)` sont des appels sans récepteur
 * (résolus via le sentinelle classe -2, voir eval.c/resolve.c). */
static bool fn_graph_new(SpBuiltinCtx *x)
{
    SpGraph *g = sp_graph_new(x->arena);

    if (g == NULL) {
        sp_diag_set(x->diag, SP_ERR_OUT_OF_MEMORY, x->line, x->col,
                    "budget d'arene epuise (Graph.new)");
        return false;
    }
    *x->out = sp_value_graph(g);
    return true;
}

static bool fn_graph_load(SpBuiltinCtx *x)
{
    SpString *path = NULL;
    FILE *f;
    char pbuf[4096];
    char *buf;
    size_t len = 0, cap = 65536;
    SpGraph *g;
    int err = 0;

    if (!sp_value_as_string(x->args[0], &path) || path == NULL) {
        sp_diag_set(x->diag, SP_ERR_TYPE, x->line, x->col,
                    "Graph.load attend une chaine (chemin)");
        return false;
    }
    if (path->len >= sizeof(pbuf)) {
        sp_diag_set(x->diag, SP_ERR_LIMIT, x->line, x->col,
                    "chemin trop long (Graph.load)");
        return false;
    }
    memcpy(pbuf, path->bytes, path->len);
    pbuf[path->len] = '\0';
    f = fopen(pbuf, "rb");
    if (f == NULL) {
        sp_diag_set(x->diag, SP_ERR_IO, x->line, x->col,
                    "Graph.load: fichier introuvable");
        return false;
    }
    buf = sp_arena_alloc(x->arena, cap);
    if (buf == NULL) {
        (void)fclose(f);
        sp_diag_set(x->diag, SP_ERR_OUT_OF_MEMORY, x->line, x->col,
                    "budget d'arene epuise (Graph.load)");
        return false;
    }
    for (;;) {
        size_t n;

        if (len + 1 >= cap) {
            char *nb;

            cap *= 2;
            nb = sp_arena_alloc(x->arena, cap);
            if (nb == NULL) {
                (void)fclose(f);
                sp_diag_set(x->diag, SP_ERR_OUT_OF_MEMORY, x->line,
                            x->col, "budget d'arene epuise (Graph.load)");
                return false;
            }
            memcpy(nb, buf, len);
            buf = nb;
        }
        n = fread(buf + len, 1, cap - len - 1, f);
        len += n;
        if (n == 0) {
            break;
        }
    }
    (void)fclose(f);
    g = sp_graph_deserialize(x->arena, buf, len, &err);
    if (g == NULL) {
        sp_diag_set(x->diag, err == 2 ? SP_ERR_UNSUPPORTED : SP_ERR_IO,
                    x->line, x->col,
                    err == 2 ? "Graph.load: type de propriete non "
                               "supporte"
                             : "Graph.load: fichier corrompu ou tronque");
        return false;
    }
    *x->out = sp_value_graph(g);
    return true;
}

static bool graph_recv(SpBuiltinCtx *x, SpGraph **g)
{
    if (!sp_value_as_graph(x->recv, g) || *g == NULL) {
        sp_diag_set(x->diag, SP_ERR_TYPE, x->line, x->col,
                    "methode graph appelee sur un non-graphe");
        return false;
    }
    return true;
}

/* CP-66 : append d'un delta WAL (u32 LE len + payload MasgPack
 * ["op", args…]) si le graphe est persistant. */
static bool graph_wal(SpBuiltinCtx *x, SpGraph *g, const char *op,
                      const SpValue *args, size_t nargs)
{
    SpArray *rec;
    SpString *payload = NULL;
    SpString *record = NULL;
    SpString *op_s = NULL;
    char *raw;
    size_t i;

    if (!g->persist) {
        return true;
    }
    if (!sp_string_from_bytes(x->arena, op, strlen(op), &op_s)) {
        goto oom;
    }
    rec = sp_array_new(x->arena);
    if (rec == NULL ||
        !sp_array_push(x->arena, rec, sp_value_string(op_s))) {
        goto oom;
    }
    for (i = 0; i < nargs; i++) {
        if (!sp_array_push(x->arena, rec, args[i])) {
            goto oom;
        }
    }
    if (sp_mp_encode(x->arena, sp_value_array(rec), &payload) !=
        SP_MP_OK) {
        goto oom;
    }
    raw = sp_arena_alloc(x->arena, 4 + payload->len);
    if (raw == NULL) {
        goto oom;
    }
    raw[0] = (char)(payload->len & 0xFFu);
    raw[1] = (char)((payload->len >> 8) & 0xFFu);
    raw[2] = (char)((payload->len >> 16) & 0xFFu);
    raw[3] = (char)((payload->len >> 24) & 0xFFu);
    memcpy(raw + 4, payload->bytes, payload->len);
    if (!sp_string_from_bytes(x->arena, raw, 4 + payload->len,
                              &record)) {
        goto oom;
    }
    if (!sp_graph_wal_append(g, record)) {
        sp_diag_set(x->diag, SP_ERR_IO, x->line, x->col,
                    "WAL: append impossible (path.wal)");
        return false;
    }
    return true;
oom:
    sp_diag_set(x->diag, SP_ERR_OUT_OF_MEMORY, x->line, x->col,
                "budget d'arene epuise (wal)");
    return false;
}

/* CP-71 : lit un fichier entier dans l'arène (NULL si absent ou OOM). */
static char *read_file_arena(SpBuiltinCtx *x, const char *path,
                             size_t *out_len)
{
    FILE *f = fopen(path, "rb");
    char *buf;
    size_t cap = 65536, len = 0;

    if (f == NULL) {
        return NULL;
    }
    buf = sp_arena_alloc(x->arena, cap);
    if (buf == NULL) {
        (void)fclose(f);
        return NULL;
    }
    for (;;) {
        size_t n;

        if (len + 1 >= cap) {
            char *nb;

            cap *= 2;
            nb = sp_arena_alloc(x->arena, cap);
            if (nb == NULL) {
                (void)fclose(f);
                return NULL;
            }
            memcpy(nb, buf, len);
            buf = nb;
        }
        n = fread(buf + len, 1, cap - len - 1, f);
        len += n;
        if (n == 0) {
            break;
        }
    }
    (void)fclose(f);
    *out_len = len;
    return buf;
}

/* CP-66 : Graph.open(path) — snapshot + replay WAL, graphe persistant. */
static bool fn_graph_open(SpBuiltinCtx *x)
{
    SpString *path = NULL;
    FILE *f;
    char pbuf[4096];
    char wbuf[4104];
    char *buf;
    size_t len = 0, cap = 65536;
    SpGraph *g;
    int err = 0;

    if (!sp_value_as_string(x->args[0], &path) || path == NULL) {
        sp_diag_set(x->diag, SP_ERR_TYPE, x->line, x->col,
                    "Graph.open attend une chaine (chemin)");
        return false;
    }
    if (path->len >= sizeof(pbuf)) {
        sp_diag_set(x->diag, SP_ERR_LIMIT, x->line, x->col,
                    "chemin trop long (Graph.open)");
        return false;
    }
    memcpy(pbuf, path->bytes, path->len);
    pbuf[path->len] = '\0';
    g = NULL;
    f = fopen(pbuf, "rb");
    if (f != NULL) {
        buf = sp_arena_alloc(x->arena, cap);
        if (buf == NULL) {
            (void)fclose(f);
            sp_diag_set(x->diag, SP_ERR_OUT_OF_MEMORY, x->line, x->col,
                        "budget d'arene epuise (Graph.open)");
            return false;
        }
        for (;;) {
            size_t n;

            if (len + 1 >= cap) {
                char *nb;

                cap *= 2;
                nb = sp_arena_alloc(x->arena, cap);
                if (nb == NULL) {
                    (void)fclose(f);
                    sp_diag_set(x->diag, SP_ERR_OUT_OF_MEMORY, x->line,
                                x->col, "budget d'arene epuise");
                    return false;
                }
                memcpy(nb, buf, len);
                buf = nb;
            }
            n = fread(buf + len, 1, cap - len - 1, f);
            len += n;
            if (n == 0) {
                break;
            }
        }
        (void)fclose(f);
        g = sp_graph_deserialize(x->arena, buf, len, &err);
        if (g == NULL) {
            sp_diag_set(x->diag,
                        err == 2 ? SP_ERR_UNSUPPORTED : SP_ERR_IO,
                        x->line, x->col,
                        err == 2 ? "Graph.open: type de propriete non "
                                   "supporte"
                                 : "Graph.open: snapshot corrompu");
            return false;
        }
    } else {
        g = sp_graph_new(x->arena);
        if (g == NULL) {
            sp_diag_set(x->diag, SP_ERR_OUT_OF_MEMORY, x->line, x->col,
                        "budget d'arene epuise (Graph.open)");
            return false;
        }
    }
    sp_graph_mark_persist(x->arena, g, pbuf);
    if (g->path == NULL) {
        sp_diag_set(x->diag, SP_ERR_OUT_OF_MEMORY, x->line, x->col,
                    "budget d'arene epuise (Graph.open)");
        return false;
    }
    /* replay du WAL s'il existe */
    memcpy(wbuf, pbuf, path->len);
    memcpy(wbuf + path->len, ".wal", 5);
    f = fopen(wbuf, "rb");
    if (f != NULL) {
        buf = sp_arena_alloc(x->arena, cap);
        if (buf == NULL) {
            (void)fclose(f);
            sp_diag_set(x->diag, SP_ERR_OUT_OF_MEMORY, x->line, x->col,
                        "budget d'arene epuise (Graph.open wal)");
            return false;
        }
        len = 0;
        for (;;) {
            size_t n;

            if (len + 1 >= cap) {
                char *nb;

                cap *= 2;
                nb = sp_arena_alloc(x->arena, cap);
                if (nb == NULL) {
                    (void)fclose(f);
                    sp_diag_set(x->diag, SP_ERR_OUT_OF_MEMORY, x->line,
                                x->col, "budget d'arene epuise (wal)");
                    return false;
                }
                memcpy(nb, buf, len);
                buf = nb;
            }
            n = fread(buf + len, 1, cap - len - 1, f);
            len += n;
            if (n == 0) {
                break;
            }
        }
        (void)fclose(f);
        if (len > 0) {
            if (!sp_graph_wal_replay(x->arena, g, buf, len)) {
                sp_diag_set(x->diag, SP_ERR_IO, x->line, x->col,
                            "Graph.open: WAL corrompu ou tronque");
                return false;
            }
            /* Le WAL contient des deltas absents du snapshot : un
             * checkpoint doit pouvoir compacter snapshot + WAL. */
            g->dirty = 1;
        }
    }
    /* CP-71 : scan du .ghist -> génération / watermark */
    {
        char hbuf[4104];
        char *hdata;
        size_t hlen = 0;

        memcpy(hbuf, pbuf, path->len);
        memcpy(hbuf + path->len, ".ghist", 7);
        hdata = read_file_arena(x, hbuf, &hlen);
        if (hdata != NULL && hlen > 0 &&
            !sp_graph_ghist_scan(g, hdata, hlen)) {
            sp_diag_set(x->diag, SP_ERR_IO, x->line, x->col,
                        "Graph.open: .ghist corrompu");
            return false;
        }
        if (hdata == NULL || hlen == 0) {
            g->generation = 0;
            g->watermark = 0;
        }
    }
    *x->out = sp_value_graph(g);
    return true;
}

static bool fn_g_add_node(SpBuiltinCtx *x)
{
    SpGraph *g;
    SpString *label = NULL;
    SpHash *props = NULL;
    int64_t id;

    if (!graph_recv(x, &g)) {
        return false;
    }
    if (!sp_value_as_string(x->args[0], &label) || label == NULL) {
        sp_diag_set(x->diag, SP_ERR_TYPE, x->line, x->col,
                    "add_node attend une chaine (label)");
        return false;
    }
    if (x->args[1].tag == SP_VAL_HASH) {
        props = x->args[1].as.hash;
    } else if (x->args[1].tag != SP_VAL_NIL) {
        sp_diag_set(x->diag, SP_ERR_TYPE, x->line, x->col,
                    "add_node attend un Hash de proprietes (ou nil)");
        return false;
    }
    {
        int64_t lid = sp_graph_intern(x->arena, g, label);

        if (lid < 0) {
            sp_diag_set(x->diag, SP_ERR_OUT_OF_MEMORY, x->line, x->col,
                        "budget d'arene epuise (add_node)");
            return false;
        }
        id = sp_graph_add_node(x->arena, g, (uint32_t)lid, props);
    }
    if (id < 0) {
        sp_diag_set(x->diag, SP_ERR_OUT_OF_MEMORY, x->line, x->col,
                    "budget d'arene epuise (add_node)");
        return false;
    }
    /* CP-66 : delta WAL ["add_node", label, props] */
    {
        SpValue d[2];

        d[0] = sp_value_string(label);
        d[1] = x->args[1].tag == SP_VAL_HASH ? x->args[1]
                                              : sp_value_nil();
        if (!graph_wal(x, g, "add_node", d, 2)) {
            return false;
        }
    }
    *x->out = sp_value_int(id);
    return true;
}

static bool fn_g_add_edge(SpBuiltinCtx *x)
{
    SpGraph *g;
    SpString *type = NULL;
    int64_t src, dst, tid;
    double w = 1.0;

    if (!graph_recv(x, &g)) {
        return false;
    }
    if (!sp_value_as_int(x->args[0], &src) ||
        !sp_value_as_int(x->args[1], &dst)) {
        sp_diag_set(x->diag, SP_ERR_TYPE, x->line, x->col,
                    "add_edge attend deux ids entiers (src, dst)");
        return false;
    }
    if (!sp_value_as_string(x->args[2], &type) || type == NULL) {
        sp_diag_set(x->diag, SP_ERR_TYPE, x->line, x->col,
                    "add_edge attend une chaine (type)");
        return false;
    }
    if (x->args[3].tag == SP_VAL_FLOAT) {
        w = x->args[3].as.floating;
    } else if (x->args[3].tag == SP_VAL_INT) {
        w = (double)x->args[3].as.integer;
    } else if (x->args[3].tag == SP_VAL_DECIMAL) {
        w = (double)x->args[3].as.decimal / (double)SP_DEC_SCALE;
    } else if (x->args[3].tag != SP_VAL_NIL) {
        sp_diag_set(x->diag, SP_ERR_TYPE, x->line, x->col,
                    "add_edge attend un poids nombre (ou nil)");
        return false;
    }
    tid = sp_graph_intern(x->arena, g, type);
    if (tid < 0 ||
        !sp_graph_add_edge(x->arena, g, (uint32_t)src, (uint32_t)dst,
                           (uint32_t)tid, w)) {
        sp_diag_set(x->diag, SP_ERR_INDEX, x->line, x->col,
                    "add_edge: id de noeud inconnu ou arene saturee");
        return false;
    }
    /* CP-66 : delta WAL ["add_edge", src, dst, type, w] */
    {
        SpValue d[4];

        d[0] = sp_value_int(src);
        d[1] = sp_value_int(dst);
        d[2] = sp_value_string(type);
        d[3] = sp_value_float(w);
        if (!graph_wal(x, g, "add_edge", d, 4)) {
            return false;
        }
    }
    *x->out = sp_value_bool(true);
    return true;
}

static bool fn_g_node(SpBuiltinCtx *x)
{
    SpGraph *g;
    int64_t id;
    const SpGraphNode *nd;

    if (!graph_recv(x, &g)) {
        return false;
    }
    if (!sp_value_as_int(x->args[0], &id) || id < 0) {
        sp_diag_set(x->diag, SP_ERR_TYPE, x->line, x->col,
                    "node attend un id entier");
        return false;
    }
    nd = sp_graph_node(g, (uint32_t)id);
    if (nd == NULL) {
        sp_diag_set(x->diag, SP_ERR_INDEX, x->line, x->col,
                    "node: id inconnu");
        return false;
    }
    *x->out = sp_value_hash(nd->props);
    return true;
}

static bool fn_g_neighbors(SpBuiltinCtx *x)
{
    SpGraph *g;
    int64_t id;
    const SpGraphNode *nd;
    const SpGraphEdge *e;
    SpArray *out;
    size_t n = 0, i;

    if (!graph_recv(x, &g)) {
        return false;
    }
    if (!sp_value_as_int(x->args[0], &id) || id < 0) {
        sp_diag_set(x->diag, SP_ERR_TYPE, x->line, x->col,
                    "neighbors attend un id entier");
        return false;
    }
    nd = sp_graph_node(g, (uint32_t)id);
    if (nd == NULL) {
        sp_diag_set(x->diag, SP_ERR_INDEX, x->line, x->col,
                    "neighbors: id inconnu");
        return false;
    }
    out = sp_array_new(x->arena);
    if (out == NULL) {
        goto oom;
    }
    for (e = nd->edges; e != NULL; e = e->next) {
        if (!g->nodes[e->dst].alive) {
            continue; /* CP-65 : arête vers tombstone ignorée */
        }
        if (!sp_array_push(x->arena, out, sp_value_int((int64_t)e->dst))) {
            goto oom;
        }
        n++;
    }
    /* la liste est en ordre inverse d'insertion : on inverse */
    for (i = 0; i < n / 2; i++) {
        SpValue t = out->items[i];

        out->items[i] = out->items[n - 1 - i];
        out->items[n - 1 - i] = t;
    }
    *x->out = sp_value_array(out);
    return true;
oom:
    sp_diag_set(x->diag, SP_ERR_OUT_OF_MEMORY, x->line, x->col,
                "budget d'arene epuise (neighbors)");
    return false;
}

static bool fn_g_edges_from(SpBuiltinCtx *x)
{
    SpGraph *g;
    int64_t id;
    const SpGraphNode *nd;
    const SpGraphEdge *e;
    SpArray *out;

    if (!graph_recv(x, &g)) {
        return false;
    }
    if (!sp_value_as_int(x->args[0], &id) || id < 0) {
        sp_diag_set(x->diag, SP_ERR_TYPE, x->line, x->col,
                    "edges_from attend un id entier");
        return false;
    }
    nd = sp_graph_node(g, (uint32_t)id);
    if (nd == NULL) {
        sp_diag_set(x->diag, SP_ERR_INDEX, x->line, x->col,
                    "edges_from: id inconnu");
        return false;
    }
    out = sp_array_new(x->arena);
    if (out == NULL) {
        goto oom;
    }
    for (e = nd->edges; e != NULL; e = e->next) {
        SpArray *triple;

        if (!g->nodes[e->dst].alive) {
            continue; /* CP-65 */
        }
        triple = sp_array_new(x->arena);
        if (triple == NULL ||
            !sp_array_push(x->arena, triple,
                           sp_value_int((int64_t)e->dst)) ||
            !sp_array_push(x->arena, triple,
                           sp_value_string(g->names[e->type])) ||
            !sp_array_push(x->arena, triple, sp_value_float(e->weight)) ||
            !sp_array_push(x->arena, out, sp_value_array(triple))) {
            goto oom;
        }
    }
    *x->out = sp_value_array(out);
    return true;
oom:
    sp_diag_set(x->diag, SP_ERR_OUT_OF_MEMORY, x->line, x->col,
                "budget d'arene epuise (edges_from)");
    return false;
}

static bool fn_g_bfs(SpBuiltinCtx *x)
{
    SpGraph *g;
    int64_t start, max_depth;
    SpArray *out = NULL;

    if (!graph_recv(x, &g)) {
        return false;
    }
    if (!sp_value_as_int(x->args[0], &start) || start < 0 ||
        !sp_value_as_int(x->args[1], &max_depth)) {
        sp_diag_set(x->diag, SP_ERR_TYPE, x->line, x->col,
                    "bfs attend (start, max_depth) entiers");
        return false;
    }
    if (!sp_graph_bfs(x->arena, g, (uint32_t)start, max_depth, &out)) {
        sp_diag_set(x->diag, SP_ERR_INDEX, x->line, x->col,
                    "bfs: id de depart inconnu ou arene saturee");
        return false;
    }
    *x->out = sp_value_array(out);
    return true;
}

static bool fn_g_size(SpBuiltinCtx *x)
{
    SpGraph *g;
    SpArray *out;
    size_t i, edges = 0;

    if (!graph_recv(x, &g)) {
        return false;
    }
    {
        size_t alive = 0;

        for (i = 0; i < g->node_count; i++) {
            const SpGraphEdge *e;

            if (!g->nodes[i].alive) {
                continue; /* CP-65 : tombstones non comptés */
            }
            alive++;
            for (e = g->nodes[i].edges; e != NULL; e = e->next) {
                if (g->nodes[e->dst].alive) {
                    edges++;
                }
            }
        }
        out = sp_array_new(x->arena);
        if (out == NULL ||
            !sp_array_push(x->arena, out, sp_value_int((int64_t)alive)) ||
            !sp_array_push(x->arena, out, sp_value_int((int64_t)edges))) {
            sp_diag_set(x->diag, SP_ERR_OUT_OF_MEMORY, x->line, x->col,
                        "budget d'arene epuise (size)");
            return false;
        }
        *x->out = sp_value_array(out);
        return true;
    }
}

/* CP-65 — vocabulaire GQ (DISCOVERY.md §35). */
static bool fn_g_find(SpBuiltinCtx *x)
{
    SpGraph *g;
    SpString *label = NULL;
    SpArray *out = NULL;
    int64_t lid;

    if (!graph_recv(x, &g)) {
        return false;
    }
    if (!sp_value_as_string(x->args[0], &label) || label == NULL) {
        sp_diag_set(x->diag, SP_ERR_TYPE, x->line, x->col,
                    "find attend une chaine (label)");
        return false;
    }
    lid = sp_graph_intern(x->arena, g, label);
    if (lid < 0) {
        sp_diag_set(x->diag, SP_ERR_OUT_OF_MEMORY, x->line, x->col,
                    "budget d'arene epuise (find)");
        return false;
    }
    /* label inconnu -> liste vide (règle C2 Glyphes), jamais d'erreur */
    if (!sp_graph_find(x->arena, g, (uint32_t)lid, &out)) {
        sp_diag_set(x->diag, SP_ERR_OUT_OF_MEMORY, x->line, x->col,
                    "budget d'arene epuise (find)");
        return false;
    }
    *x->out = sp_value_array(out);
    return true;
}

static bool fn_g_count(SpBuiltinCtx *x)
{
    SpGraph *g;
    size_t n = 0, i;

    if (!graph_recv(x, &g)) {
        return false;
    }
    if (x->argc == 0) {
        for (i = 0; i < g->node_count; i++) {
            if (g->nodes[i].alive) {
                n++;
            }
        }
    } else {
        SpString *label = NULL;
        int64_t lid;

        if (!sp_value_as_string(x->args[0], &label) || label == NULL) {
            sp_diag_set(x->diag, SP_ERR_TYPE, x->line, x->col,
                        "count attend une chaine (label)");
            return false;
        }
        lid = sp_graph_intern(x->arena, g, label);
        if (lid < 0) {
            sp_diag_set(x->diag, SP_ERR_OUT_OF_MEMORY, x->line, x->col,
                        "budget d'arene epuise (count)");
            return false;
        }
        n = sp_graph_count_label(g, (uint32_t)lid);
    }
    *x->out = sp_value_int((int64_t)n);
    return true;
}

static bool fn_g_labels(SpBuiltinCtx *x)
{
    SpGraph *g;
    SpArray *out = NULL;

    if (!graph_recv(x, &g)) {
        return false;
    }
    if (!sp_graph_labels(x->arena, g, &out)) {
        sp_diag_set(x->diag, SP_ERR_OUT_OF_MEMORY, x->line, x->col,
                    "budget d'arene epuise (labels)");
        return false;
    }
    *x->out = sp_value_array(out);
    return true;
}

static bool fn_g_edge_types(SpBuiltinCtx *x)
{
    SpGraph *g;
    SpArray *out = NULL;

    if (!graph_recv(x, &g)) {
        return false;
    }
    if (!sp_graph_edge_types(x->arena, g, &out)) {
        sp_diag_set(x->diag, SP_ERR_OUT_OF_MEMORY, x->line, x->col,
                    "budget d'arene epuise (edge_types)");
        return false;
    }
    *x->out = sp_value_array(out);
    return true;
}

static bool g_go_common(SpBuiltinCtx *x, bool backward)
{
    SpGraph *g;
    SpString *type = NULL;
    int64_t id, tid;
    SpArray *out = NULL;
    bool ok;

    if (!graph_recv(x, &g)) {
        return false;
    }
    if (!sp_value_as_int(x->args[0], &id) || id < 0 ||
        !sp_value_as_string(x->args[1], &type) || type == NULL) {
        sp_diag_set(x->diag, SP_ERR_TYPE, x->line, x->col,
                    backward ? "go_back attend (id, type)"
                             : "go attend (id, type)");
        return false;
    }
    tid = sp_graph_intern(x->arena, g, type);
    if (tid < 0) {
        sp_diag_set(x->diag, SP_ERR_OUT_OF_MEMORY, x->line, x->col,
                    "budget d'arene epuise (go)");
        return false;
    }
    ok = backward ? sp_graph_go_back(x->arena, g, (uint32_t)id,
                                     (uint32_t)tid, &out)
                  : sp_graph_go(x->arena, g, (uint32_t)id, (uint32_t)tid,
                                &out);
    if (!ok) {
        sp_diag_set(x->diag, SP_ERR_INDEX, x->line, x->col,
                    "go: id inconnu ou arene saturee");
        return false;
    }
    *x->out = sp_value_array(out);
    return true;
}

static bool fn_g_go(SpBuiltinCtx *x)
{
    return g_go_common(x, false);
}

static bool fn_g_go_back(SpBuiltinCtx *x)
{
    return g_go_common(x, true);
}

static bool fn_g_set(SpBuiltinCtx *x)
{
    SpGraph *g;
    SpString *key = NULL;
    int64_t id;

    if (!graph_recv(x, &g)) {
        return false;
    }
    if (!sp_value_as_int(x->args[0], &id) || id < 0 ||
        !sp_value_as_string(x->args[1], &key) || key == NULL) {
        sp_diag_set(x->diag, SP_ERR_TYPE, x->line, x->col,
                    "set attend (id, cle chaine, valeur)");
        return false;
    }
    if ((uint32_t)id >= g->node_count) {
        sp_diag_set(x->diag, SP_ERR_INDEX, x->line, x->col,
                    "set: id inconnu");
        return false;
    }
    if (!sp_graph_set_prop(x->arena, g, (uint32_t)id, key, x->args[2])) {
        sp_diag_set(x->diag, SP_ERR_INDEX, x->line, x->col,
                    "set: noeud mort ou arene saturee");
        return false;
    }
    /* CP-66 : delta WAL ["set", id, key, val] */
    {
        SpValue d[3];

        d[0] = sp_value_int(id);
        d[1] = sp_value_string(key);
        d[2] = x->args[2];
        if (!graph_wal(x, g, "set", d, 3)) {
            return false;
        }
    }
    *x->out = sp_value_bool(true);
    return true;
}

static bool fn_g_drop(SpBuiltinCtx *x)
{
    SpGraph *g;
    int64_t id;

    if (!graph_recv(x, &g)) {
        return false;
    }
    if (!sp_value_as_int(x->args[0], &id) || id < 0) {
        sp_diag_set(x->diag, SP_ERR_TYPE, x->line, x->col,
                    "drop attend un id entier");
        return false;
    }
    if ((uint32_t)id >= g->node_count) {
        sp_diag_set(x->diag, SP_ERR_INDEX, x->line, x->col,
                    "drop: id inconnu");
        return false;
    }
    if (!sp_graph_drop(g, (uint32_t)id)) {
        *x->out = sp_value_bool(false);
        return true;
    }
    /* CP-66 : delta WAL ["drop", id] */
    {
        SpValue d[1];

        d[0] = sp_value_int(id);
        if (!graph_wal(x, g, "drop", d, 1)) {
            return false;
        }
    }
    *x->out = sp_value_bool(true);
    return true;
}

static bool fn_g_link(SpBuiltinCtx *x)
{
    /* CP-65 : alias GQ de add_edge, ordre (a, type, b), poids 1.0 */
    SpGraph *g;
    SpString *type = NULL;
    int64_t a, b, tid;

    if (!graph_recv(x, &g)) {
        return false;
    }
    if (!sp_value_as_int(x->args[0], &a) || a < 0 ||
        !sp_value_as_string(x->args[1], &type) || type == NULL ||
        !sp_value_as_int(x->args[2], &b) || b < 0) {
        sp_diag_set(x->diag, SP_ERR_TYPE, x->line, x->col,
                    "link attend (a, type chaine, b)");
        return false;
    }
    tid = sp_graph_intern(x->arena, g, type);
    if (tid < 0 ||
        !sp_graph_add_edge(x->arena, g, (uint32_t)a, (uint32_t)b,
                           (uint32_t)tid, 1.0)) {
        sp_diag_set(x->diag, SP_ERR_INDEX, x->line, x->col,
                    "link: id de noeud inconnu ou arene saturee");
        return false;
    }
    /* CP-66 : delta WAL ["add_edge", a, b, type, 1.0] */
    {
        SpValue d[4];

        d[0] = sp_value_int(a);
        d[1] = sp_value_int(b);
        d[2] = sp_value_string(type);
        d[3] = sp_value_float(1.0);
        if (!graph_wal(x, g, "add_edge", d, 4)) {
            return false;
        }
    }
    *x->out = sp_value_bool(true);
    return true;
}

static bool fn_g_save(SpBuiltinCtx *x)
{
    SpGraph *g;
    SpString *path = NULL;
    char pbuf[4096];
    FILE *f;
    char *buf;
    size_t cap, i;
    int64_t n;
    SpHashNode *hn;
    const SpGraphEdge *e;

    if (!graph_recv(x, &g)) {
        return false;
    }
    if (!sp_value_as_string(x->args[0], &path) || path == NULL) {
        sp_diag_set(x->diag, SP_ERR_TYPE, x->line, x->col,
                    "save attend une chaine (chemin)");
        return false;
    }
    if (path->len >= sizeof(pbuf)) {
        sp_diag_set(x->diag, SP_ERR_LIMIT, x->line, x->col,
                    "chemin trop long (save)");
        return false;
    }
    /* borne supérieure : 12 + noms + par nœud 12 + props + arêtes*16 */
    cap = 16;
    for (i = 0; i < g->name_count; i++) {
        cap += 4 + g->names[i]->len;
    }
    cap += 4; /* node_count */
    for (i = 0; i < g->node_count; i++) {
        cap += 8; /* label + prop_count */
        for (hn = g->nodes[i].props->head; hn != NULL;
             hn = hn->order_next) {
            size_t vlen = 9; /* scalaire : tag + 8 octets max */

            if (hn->value.tag == SP_VAL_STRING &&
                hn->value.as.string != NULL) {
                vlen = 5 + hn->value.as.string->len;
            }
            cap += 4 + hn->key->len + vlen;
        }
    }
    cap += 4; /* edge_count global */
    for (i = 0; i < g->node_count; i++) {
        for (e = g->nodes[i].edges; e != NULL; e = e->next) {
            cap += 20;
        }
    }
    buf = sp_arena_alloc(x->arena, cap);
    if (buf == NULL) {
        sp_diag_set(x->diag, SP_ERR_OUT_OF_MEMORY, x->line, x->col,
                    "budget d'arene epuise (save)");
        return false;
    }
    n = sp_graph_serialize(g, buf, cap);
    if (n < 0) {
        sp_diag_set(x->diag,
                    n == -2 ? SP_ERR_UNSUPPORTED : SP_ERR_INTERNAL,
                    x->line, x->col,
                    n == -2 ? "save: propriete non scalaire non "
                              "serialisable"
                            : "serialisation impossible (interne)");
        return false;
    }
    memcpy(pbuf, path->bytes, path->len);
    pbuf[path->len] = '\0';
    f = fopen(pbuf, "wb");
    if (f == NULL) {
        sp_diag_set(x->diag, SP_ERR_IO, x->line, x->col,
                    "save: fichier inouvrable en ecriture");
        return false;
    }
    {
        size_t total = 0;

        while (total < (size_t)n) {
            size_t w = fwrite(buf + total, 1, (size_t)n - total, f);

            if (w == 0) {
                (void)fclose(f);
                sp_diag_set(x->diag, SP_ERR_IO, x->line, x->col,
                            "save: ecriture incomplete");
                return false;
            }
            total += w;
        }
    }
    if (fclose(f) != 0) {
        sp_diag_set(x->diag, SP_ERR_IO, x->line, x->col,
                    "save: fermeture echouee");
        return false;
    }
    /* CP-66 : save sur le path d'origine = snapshot + WAL tronqué */
    if (g->persist && g->path != NULL &&
        strlen(g->path) == path->len &&
        memcmp(g->path, path->bytes, path->len) == 0) {
        sp_graph_wal_truncate(g);
    }
    *x->out = sp_value_int(n);
    return true;
}

/* CP-66 : checkpoint explicite — snapshot + tronque le WAL si dirty. */
static bool fn_g_checkpoint(SpBuiltinCtx *x)
{
    SpGraph *g;

    if (!graph_recv(x, &g)) {
        return false;
    }
    if (!sp_graph_checkpoint(g)) {
        sp_diag_set(x->diag, SP_ERR_IO, x->line, x->col,
                    "checkpoint: ecriture snapshot ou WAL impossible");
        return false;
    }
    *x->out = sp_value_bool(true);
    return true;
}

/* CP-71 : g.commit(branch, author, deltas) -> génération (int).
 * Append une frame .ghist ["commit", gen, branch, author, deltas] si le
 * graphe est persistant, puis bump génération/watermark. */
static bool fn_g_commit(SpBuiltinCtx *x)
{
    SpGraph *g;
    SpString *branch = NULL;
    SpString *author = NULL;
    SpArray *deltas = NULL;
    SpArray *payload = NULL;
    SpString *enc = NULL;
    SpString *op_s = NULL;
    uint64_t gen;

    if (!graph_recv(x, &g)) {
        return false;
    }
    if (!sp_value_as_string(x->args[0], &branch) || branch == NULL ||
        !sp_value_as_string(x->args[1], &author) || author == NULL ||
        !sp_value_as_array(x->args[2], &deltas) || deltas == NULL) {
        sp_diag_set(x->diag, SP_ERR_TYPE, x->line, x->col,
                    "commit attend (branch:String, author:String, "
                    "deltas:Array)");
        return false;
    }
    gen = g->generation + 1;
    if (!sp_string_from_bytes(x->arena, "commit", 6, &op_s)) {
        goto oom;
    }
    payload = sp_array_new(x->arena);
    if (payload == NULL ||
        !sp_array_push(x->arena, payload, sp_value_string(op_s)) ||
        !sp_array_push(x->arena, payload, sp_value_int((int64_t)gen)) ||
        !sp_array_push(x->arena, payload, sp_value_string(branch)) ||
        !sp_array_push(x->arena, payload, sp_value_string(author)) ||
        !sp_array_push(x->arena, payload, sp_value_array(deltas))) {
        goto oom;
    }
    if (sp_mp_encode(x->arena, sp_value_array(payload), &enc) !=
        SP_MP_OK) {
        goto oom;
    }
    if (g->persist) {
        if (!sp_graph_ghist_append(g, gen, enc)) {
            sp_diag_set(x->diag, SP_ERR_IO, x->line, x->col,
                        "commit: append .ghist impossible");
            return false;
        }
    } else {
        g->generation = gen;
        g->watermark = gen;
    }
    *x->out = sp_value_int((int64_t)gen);
    return true;
oom:
    sp_diag_set(x->diag, SP_ERR_OUT_OF_MEMORY, x->line, x->col,
                "budget d'arene epuise (commit)");
    return false;
}

/* CP-71 : g.history -> [générations…] lues dans le .ghist. */
static bool fn_g_history(SpBuiltinCtx *x)
{
    SpGraph *g;
    SpArray *frames = NULL;
    SpArray *out;
    size_t i;

    if (!graph_recv(x, &g)) {
        return false;
    }
    out = sp_array_new(x->arena);
    if (out == NULL) {
        goto oom;
    }
    if (g->persist && g->watermark > 0 &&
        !sp_graph_ghist_read(x->arena, g, 0, g->watermark, &frames)) {
        sp_diag_set(x->diag, SP_ERR_IO, x->line, x->col,
                    "history: .ghist illisible");
        return false;
    }
    if (frames != NULL) {
        for (i = 0; i < frames->len; i++) {
            SpArray *fr = NULL;

            if (!sp_value_as_array(frames->items[i], &fr) ||
                fr == NULL || fr->len < 2 ||
                !sp_array_push(x->arena, out, fr->items[1])) {
                goto oom;
            }
        }
    }
    *x->out = sp_value_array(out);
    return true;
oom:
    sp_diag_set(x->diag, SP_ERR_OUT_OF_MEMORY, x->line, x->col,
                "budget d'arene epuise (history)");
    return false;
}

/* CP-71 : g.diff(r1, r2) -> frames des générations dans ]r1, r2]. */
static bool fn_g_diff(SpBuiltinCtx *x)
{
    SpGraph *g;
    int64_t r1, r2;
    SpArray *out = NULL;

    if (!graph_recv(x, &g)) {
        return false;
    }
    if (!sp_value_as_int(x->args[0], &r1) ||
        !sp_value_as_int(x->args[1], &r2) || r1 < 0 || r2 < r1) {
        sp_diag_set(x->diag, SP_ERR_TYPE, x->line, x->col,
                    "diff attend (r1:Integer, r2:Integer) avec 0 <= r1 <= r2");
        return false;
    }
    if (!g->persist ||
        !sp_graph_ghist_read(x->arena, g, (uint64_t)r1, (uint64_t)r2,
                             &out)) {
        sp_diag_set(x->diag, SP_ERR_IO, x->line, x->col,
                    "diff: .ghist illisible");
        return false;
    }
    *x->out = sp_value_array(out);
    return true;
}

/* CP-71 : g.watermark -> dernière génération publiée (int). */
static bool fn_g_watermark(SpBuiltinCtx *x)
{
    SpGraph *g;

    if (!graph_recv(x, &g)) {
        return false;
    }
    *x->out = sp_value_int((int64_t)g->watermark);
    return true;
}

/* CP-63 : MasgPack.pack(v) -> String binaire ; MasgPack.unpack(s) -> v.
 * Appelés via la pseudo-classe sentinelle -3 (comme Graph -2). */
static bool fn_mp_pack(SpBuiltinCtx *x)
{
    SpString *out = NULL;
    SpMpStatus st = sp_mp_encode(x->arena, x->args[0], &out);

    if (st != SP_MP_OK) {
        sp_diag_set(x->diag,
                    st == SP_MP_UNSUPPORTED ? SP_ERR_UNSUPPORTED
                    : st == SP_MP_LIMIT      ? SP_ERR_LIMIT
                                             : SP_ERR_OUT_OF_MEMORY,
                    x->line, x->col,
                    st == SP_MP_UNSUPPORTED
                        ? "MasgPack.pack: type non serialisable (graph/"
                          "objet/classe/bloc)"
                        : st == SP_MP_LIMIT
                              ? "MasgPack.pack: profondeur ou taille max"
                              : "budget d'arene epuise (MasgPack.pack)");
        return false;
    }
    *x->out = sp_value_string(out);
    return true;
}

static bool fn_mp_unpack(SpBuiltinCtx *x)
{
    SpString *s = NULL;
    SpValue out;
    SpMpStatus st;

    if (!sp_value_as_string(x->args[0], &s) || s == NULL) {
        sp_diag_set(x->diag, SP_ERR_TYPE, x->line, x->col,
                    "MasgPack.unpack attend une chaine (octets)");
        return false;
    }
    st = sp_mp_decode(x->arena, s->bytes, s->len, &out);
    if (st != SP_MP_OK) {
        sp_diag_set(x->diag,
                    st == SP_MP_IO ? SP_ERR_IO : SP_ERR_OUT_OF_MEMORY,
                    x->line, x->col,
                    st == SP_MP_IO
                        ? "MasgPack.unpack: buffer tronque ou tag inconnu"
                        : "budget d'arene epuise (MasgPack.unpack)");
        return false;
    }
    *x->out = out;
    return true;
}

/* ---------------------------------------------------------------- */
/* CP-64 : Property — persistance clé-valeur façon PStore (DISCOVERY  */
/* §34). Récepteur SpProperty ; le constructeur sans récepteur        */
/* "Property" sert au mode bytecode (codegen : sentinelle -4).        */
/* ---------------------------------------------------------------- */

static bool prop_recv(SpBuiltinCtx *x, SpProperty **p)
{
    if (!sp_value_as_property(x->recv, p) || *p == NULL) {
        sp_diag_set(x->diag, SP_ERR_INTERNAL, x->line, x->col,
                    "methode Property appelee sur un non-Property");
        return false;
    }
    return true;
}

static SpErrorCode prop_status_err(SpPropStatus st)
{
    return st == SP_PROP_IO ? SP_ERR_IO
         : st == SP_PROP_UNSUPPORTED ? SP_ERR_UNSUPPORTED
         : st == SP_PROP_LIMIT ? SP_ERR_LIMIT
                               : SP_ERR_OUT_OF_MEMORY;
}

/* Property.new(path) — utilisé en mode bytecode (en AST, géré dans
 * eval.c sentinelle -4). */
static bool fn_property_new(SpBuiltinCtx *x)
{
    SpString *path = NULL;
    SpProperty *p = NULL;
    SpPropStatus st;

    if (!sp_value_as_string(x->args[0], &path) || path == NULL) {
        sp_diag_set(x->diag, SP_ERR_TYPE, x->line, x->col,
                    "Property.new attend une chaine (chemin)");
        return false;
    }
    st = sp_property_load(x->arena, path, &p);
    if (st != SP_PROP_OK) {
        sp_diag_set(x->diag, prop_status_err(st), x->line, x->col,
                    st == SP_PROP_IO
                        ? "Property.new: fichier corrompu ou inouvrable"
                        : "Property.new: echec du chargement");
        return false;
    }
    *x->out = sp_value_property(p);
    return true;
}

static bool fn_prop_fetch(SpBuiltinCtx *x)
{
    SpProperty *p;
    SpString *ks = NULL;

    if (!prop_recv(x, &p)) {
        return false;
    }
    if (!sp_value_as_string(x->args[0], &ks) || ks == NULL) {
        sp_diag_set(x->diag, SP_ERR_TYPE, x->line, x->col,
                    "Property#fetch attend une cle String");
        return false;
    }
    if (!sp_hash_get(p->data, ks, x->out)) {
        sp_diag_set(x->diag, SP_ERR_NAME, x->line, x->col,
                    "Property#fetch: cle absente");
        return false;
    }
    return true;
}

static bool fn_prop_key(SpBuiltinCtx *x)
{
    SpProperty *p;
    SpString *ks = NULL;

    if (!prop_recv(x, &p)) {
        return false;
    }
    if (!sp_value_as_string(x->args[0], &ks) || ks == NULL) {
        sp_diag_set(x->diag, SP_ERR_TYPE, x->line, x->col,
                    "Property#has_key attend une cle String");
        return false;
    }
    *x->out = sp_value_bool(sp_hash_has_key(p->data, ks));
    return true;
}

static bool fn_prop_delete(SpBuiltinCtx *x)
{
    SpProperty *p;
    SpString *ks = NULL;
    SpPropStatus st;

    if (!prop_recv(x, &p)) {
        return false;
    }
    if (!sp_value_as_string(x->args[0], &ks) || ks == NULL) {
        sp_diag_set(x->diag, SP_ERR_TYPE, x->line, x->col,
                    "Property#delete attend une cle String");
        return false;
    }
    if (!sp_hash_delete(x->arena, p->data, ks, x->out)) {
        sp_diag_set(x->diag, SP_ERR_NAME, x->line, x->col,
                    "Property#delete: cle absente");
        return false;
    }
    if (p->in_tx) {
        return true; /* transaction : save unique au commit */
    }
    st = sp_property_save(x->arena, p);
    if (st != SP_PROP_OK) {
        sp_diag_set(x->diag, prop_status_err(st), x->line, x->col,
                    "Property#delete: echec du save automatique");
        return false;
    }
    return true;
}

static bool fn_prop_keys(SpBuiltinCtx *x)
{
    SpProperty *p;

    if (!prop_recv(x, &p)) {
        return false;
    }
    {
        SpArray *keys = NULL;

        if (!sp_hash_keys(x->arena, p->data, &keys)) {
            sp_diag_set(x->diag, SP_ERR_OUT_OF_MEMORY, x->line, x->col,
                        "budget d'arene epuise (Property#keys)");
            return false;
        }
        *x->out = sp_value_array(keys);
    }
    return true;
}

static bool fn_prop_size(SpBuiltinCtx *x)
{
    SpProperty *p;

    if (!prop_recv(x, &p)) {
        return false;
    }
    *x->out = sp_value_int((int64_t)sp_hash_length(p->data));
    return true;
}

static bool fn_prop_save(SpBuiltinCtx *x)
{
    SpProperty *p;
    SpPropStatus st;

    if (!prop_recv(x, &p)) {
        return false;
    }
    st = sp_property_save(x->arena, p);
    if (st != SP_PROP_OK) {
        sp_diag_set(x->diag, prop_status_err(st), x->line, x->col,
                    "Property#save: echec de l'ecriture");
        return false;
    }
    *x->out = sp_value_bool(true);
    return true;
}

/* CP-64 : Property.update(path) { |file| ... } — exécute le bloc dans
 * un acteur dédié (message = path) : l'acteur charge le Property,
 * modifie, sauve, puis meurt — son arène entière est libérée par
 * sp_actor_destroy (GC après écriture disque, sans attendre le GC
 * global). Le bloc reçoit le chemin : `p = Property.new(file)`.
 * AST uniquement (bloc attaché, LIM-047/065). */
static bool fn_property_update(SpBuiltinCtx *x)
{
    SpVm *sup;
    SpString *path = NULL;

    if (x->actors == NULL || x->actors->supervisor_vm == NULL) {
        sp_diag_set(x->diag, SP_ERR_UNSUPPORTED, x->line, x->col,
                    "Property.update exige la feature Actor");
        return false;
    }
    if (x->block == SP_NODE_INVALID) {
        sp_diag_set(x->diag, SP_ERR_UNSUPPORTED, x->line, x->col,
                    "Property.update exige un bloc : "
                    "Property.update(path) { |file| ... }");
        return false;
    }
    if (!sp_value_as_string(x->args[0], &path) || path == NULL) {
        sp_diag_set(x->diag, SP_ERR_TYPE, x->line, x->col,
                    "Property.update attend une chaine (chemin)");
        return false;
    }
    sup = x->actors->supervisor_vm;
    if (!spawn_block_actor(x, sup, x->args[0])) {
        return false;
    }
    {
        SpSchedStatus s = sp_scheduler_run(x->actors, sp_actor_step);

        if (s == SP_SCHED_CRASH) {
            if (!x->diag->has_error) {
                *x->diag = x->actors->first_crash_diag;
            }
            return false;
        }
        if (s == SP_SCHED_LIMIT) {
            sp_diag_set(x->diag, SP_ERR_LIMIT, x->line, x->col,
                        "acteur bloque ou tours max du scheduler "
                        "atteints");
            return false;
        }
    }
    *x->out = sp_value_bool(true);
    return true;
}

static bool fn_to_s(SpBuiltinCtx *x)
{
    char buf[32];
    SpString *s = NULL;

    switch (x->args[0].tag) {
    case SP_VAL_NIL:
        *x->out = sp_value_string(NULL); /* "" : sp_string_from_bytes len 0 */
        if (!sp_string_from_bytes(x->arena, "", 0, &s)) {
            sp_diag_set(x->diag, SP_ERR_OUT_OF_MEMORY, x->line, x->col,
                        "budget d'arene epuise (to_s)");
            return false;
        }
        *x->out = sp_value_string(s);
        return true;
    case SP_VAL_BOOL:
        if (!sp_string_from_bytes(x->arena,
                                  x->args[0].as.boolean ? "true" : "false",
                                  x->args[0].as.boolean ? 4u : 5u, &s)) {
            goto oom;
        }
        *x->out = sp_value_string(s);
        return true;
    case SP_VAL_INT: {
        int n = snprintf(buf, sizeof(buf), "%" PRId64, x->args[0].as.integer);

        if (n < 0 || (size_t)n >= sizeof(buf)) {
            sp_diag_set(x->diag, SP_ERR_INTERNAL, x->line, x->col,
                        "formatage d'entier impossible");
            return false;
        }
        if (!sp_string_from_bytes(x->arena, buf, (size_t)n, &s)) {
            goto oom;
        }
        *x->out = sp_value_string(s);
        return true;
    }
    case SP_VAL_DECIMAL: { /* CP-48 */
        int n = sp_dec_format(x->args[0].as.decimal, buf, sizeof(buf));

        if (n < 0 ||
            !sp_string_from_bytes(x->arena, buf, (size_t)n, &s)) {
            goto oom;
        }
        *x->out = sp_value_string(s);
        return true;
    }
    case SP_VAL_FLOAT: { /* CP-60 : plus court aller-retour (%.17g,
                          * re-parse, raccourci tant que round-trip) */
        double d = x->args[0].as.floating;
        int prec;
        int n = 0;

        if (isnan(d)) {
            n = snprintf(buf, sizeof(buf), "nan");
        } else if (isinf(d)) {
            n = snprintf(buf, sizeof(buf), d < 0 ? "-inf" : "inf");
        } else {
            for (prec = 1; prec <= 17; prec++) {
                n = snprintf(buf, sizeof(buf), "%.*g", prec, d);
                if (n > 0 && (size_t)n < sizeof(buf) &&
                    strtod(buf, NULL) == d) {
                    break;
                }
            }
        }
        if (n < 0 || (size_t)n >= sizeof(buf) ||
            !sp_string_from_bytes(x->arena, buf, (size_t)n, &s)) {
            goto oom;
        }
        *x->out = sp_value_string(s);
        return true;
    }
    case SP_VAL_STRING:
        *x->out = x->args[0];
        return true;
    case SP_VAL_VECTOR: { /* CP-78 */
        int n = snprintf(buf, sizeof(buf), "#<Vector len=%zu>",
                         x->args[0].as.vector->len);

        if (n < 0 || (size_t)n >= sizeof(buf) ||
            !sp_string_from_bytes(x->arena, buf, (size_t)n, &s)) {
            goto oom;
        }
        *x->out = sp_value_string(s);
        return true;
    }
    default:
        sp_diag_set(x->diag, SP_ERR_UNSUPPORTED, x->line, x->col,
                    "to_s non supporté pour ce type (MVP)");
        return false;
    }
oom:
    sp_diag_set(x->diag, SP_ERR_OUT_OF_MEMORY, x->line, x->col,
                "budget d'arene epuise (to_s)");
    return false;
}

/* ---------------------------------------------------------------- */
/* Réseau réel : sockets TCP POSIX (CP-30, docs/grammar.md §10)      */
/* ---------------------------------------------------------------- */

/* Borne dure d'une lecture réseau par appel (tampon de pile). */
#define SP_TCP_READ_MAX ((size_t)65536)

static bool fd_arg(SpBuiltinCtx *x, size_t i, int *out)
{
    int64_t v = 0;

    if (!sp_value_as_int(x->args[i], &v) || v < 0 || v > INT_MAX) {
        sp_diag_set(x->diag, SP_ERR_TYPE, x->line, x->col,
                    "descripteur de socket (entier >= 0) attendu");
        return false;
    }
    *out = (int)v;
    return true;
}

/* CP-53 (--io=reactor) : helpers reacteur. */
static bool reactor_on(const SpBuiltinCtx *x)
{
    return x->actors != NULL && x->actors->io_reactor;
}

static void set_nonblock(int fd)
{
    int flags = fcntl(fd, F_GETFL, 0);
    if (flags >= 0) {
        (void)fcntl(fd, F_SETFL, flags | O_NONBLOCK);
    }
}

/* Signale un yield coopératif : l'acteur courant est suspendu sur `fd`
 * (events = POLLIN/POLLOUT), le message interrompu sera re-joué quand
 * le fd sera prêt (scheduler.c). Hors acteur (main sans superviseur),
 * on retombe sur un poll() bloquant simple. Retourne false avec
 * SP_ERR_WOULDBLOCK dans diag. */
static bool io_yield(SpBuiltinCtx *x, int fd, short events)
{
    if (x->current_actor != NULL) {
        x->current_actor->wait_fd = fd;
        x->current_actor->wait_events = events;
        sp_diag_set(x->diag, SP_ERR_WOULDBLOCK, x->line, x->col,
                    "yield IO sur fd %d", fd);
        return false;
    }
    {
        struct pollfd pfd;
        pfd.fd = fd;
        pfd.events = events;
        pfd.revents = 0;
        while (poll(&pfd, 1, -1) < 0 && errno == EINTR) {
        }
    }
    return true; /* main hors acteur : poll bloquant, on continue */
}

/* tcp_listen(port) -> descripteur d'écoute (entier). */
static bool fn_tcp_listen(SpBuiltinCtx *x)
{
    int64_t port = 0;
    int fd;
    int one = 1;
    struct sockaddr_in addr;

    if (!sp_value_as_int(x->args[0], &port) || port <= 0 || port > 65535) {
        sp_diag_set(x->diag, SP_ERR_TYPE, x->line, x->col,
                    "tcp_listen attend un port (1..65535)");
        return false;
    }
    fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) {
        sp_diag_set(x->diag, SP_ERR_IO, x->line, x->col,
                    "socket() a echoue : %s", strerror(errno));
        return false;
    }
    (void)setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_ANY);
    addr.sin_port = htons((uint16_t)port);
    if (bind(fd, (struct sockaddr *)&addr, sizeof(addr)) != 0) {
        sp_diag_set(x->diag, SP_ERR_IO, x->line, x->col,
                    "bind(:%lld) a echoue : %s", (long long)port,
                    strerror(errno));
        (void)close(fd);
        return false;
    }
    if (listen(fd, 128) != 0) {
        sp_diag_set(x->diag, SP_ERR_IO, x->line, x->col,
                    "listen() a echoue : %s", strerror(errno));
        (void)close(fd);
        return false;
    }
    if (reactor_on(x)) {
        set_nonblock(fd); /* CP-53 : accept() non bloquant + yield */
    }
    *x->out = sp_value_int((int64_t)fd);
    return true;
}

/* Connexion TCP brute partagee par tcp_connect et tls_connect. */
static bool tcp_connect_raw(const char *hbuf, int64_t port, int *out_fd,
                            SpDiag *diag, uint32_t line, uint32_t col)
{
    char pbuf[8];
    struct addrinfo hints;
    struct addrinfo *res = NULL;
    struct addrinfo *ai;
    int fd = -1;

    snprintf(pbuf, sizeof(pbuf), "%lld", (long long)port);
    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    if (getaddrinfo(hbuf, pbuf, &hints, &res) != 0) {
        sp_diag_set(diag, SP_ERR_IO, line, col,
                    "getaddrinfo(%s) a echoue", hbuf);
        return false;
    }
    for (ai = res; ai != NULL; ai = ai->ai_next) {
        fd = socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
        if (fd < 0) {
            continue;
        }
        if (connect(fd, ai->ai_addr, ai->ai_addrlen) == 0) {
            break;
        }
        (void)close(fd);
        fd = -1;
    }
    freeaddrinfo(res);
    if (fd < 0) {
        sp_diag_set(diag, SP_ERR_IO, line, col,
                    "connect(%s:%lld) a echoue : %s", hbuf,
                    (long long)port, strerror(errno));
        return false;
    }
    *out_fd = fd;
    return true;
}

/* tcp_connect(host, port) -> descripteur connecté (entier, bloquant). */
static bool fn_tcp_connect(SpBuiltinCtx *x)
{
    SpString *host = NULL;
    int64_t port = 0;
    char hbuf[256];
    int fd = -1;

    if (!sp_value_as_string(x->args[0], &host) || host == NULL ||
        host->len >= sizeof(hbuf)) {
        sp_diag_set(x->diag, SP_ERR_TYPE, x->line, x->col,
                    "tcp_connect attend une chaine host");
        return false;
    }
    if (!sp_value_as_int(x->args[1], &port) || port <= 0 || port > 65535) {
        sp_diag_set(x->diag, SP_ERR_TYPE, x->line, x->col,
                    "tcp_connect attend un port (1..65535)");
        return false;
    }
    memcpy(hbuf, host->bytes, host->len);
    hbuf[host->len] = '\0';
    if (!tcp_connect_raw(hbuf, port, &fd, x->diag, x->line, x->col)) {
        return false;
    }
    if (reactor_on(x)) {
        set_nonblock(fd); /* CP-53 : read/write non bloquants + yield */
    }
    *x->out = sp_value_int((int64_t)fd);
    return true;
}

/* tcp_accept(ecoute) -> descripteur de connexion (entier, bloquant). */
static bool fn_tcp_accept(SpBuiltinCtx *x)
{
    int lfd;
    int cfd;

    if (!fd_arg(x, 0, &lfd)) {
        return false;
    }
    for (;;) {
        cfd = accept(lfd, NULL, NULL);
        if (cfd >= 0) {
            break;
        }
        if (errno == EAGAIN || errno == EWOULDBLOCK) {
            if (reactor_on(x) && !io_yield(x, lfd, POLLIN)) {
                return false; /* yield : message re-joué plus tard */
            }
            continue; /* main hors acteur : poll bloquant puis retry */
        }
        if (errno == EINTR) {
            continue; /* signal reçu — l'appelant doit checker shutdown() */
        }
        sp_diag_set(x->diag, SP_ERR_IO, x->line, x->col,
                    "accept() a echoue : %s", strerror(errno));
        return false;
    }
    if (reactor_on(x)) {
        set_nonblock(cfd);
    }
    *x->out = sp_value_int((int64_t)cfd);
    return true;
}

/* tcp_read(conn, max) -> chaîne (octets lus ; "" si EOF). */
static bool fn_tcp_read(SpBuiltinCtx *x)
{
    int cfd;
    int64_t max = 0;
    char buf[SP_TCP_READ_MAX];
    ssize_t n;
    SpString *s = NULL;

    if (!fd_arg(x, 0, &cfd)) {
        return false;
    }
    if (!sp_value_as_int(x->args[1], &max) || max < 0 ||
        (size_t)max > SP_TCP_READ_MAX) {
        sp_diag_set(x->diag, SP_ERR_TYPE, x->line, x->col,
                    "tcp_read attend un max entre 0 et %zu",
                    SP_TCP_READ_MAX);
        return false;
    }
    {
        int tls = sp_tls_is_active(cfd);

        for (;;) {
            if (tls) {
                n = sp_tls_read(cfd, buf, (size_t)max);
            } else {
                n = read(cfd, buf, (size_t)max);
            }
            if (n >= 0) {
                break;
            }
            if (errno == EAGAIN || errno == EWOULDBLOCK) {
                if (reactor_on(x) && !io_yield(x, cfd, POLLIN)) {
                    return false; /* yield : message re-joué plus tard */
                }
                continue; /* main hors acteur : poll bloquant puis retry */
            }
            if (errno == ECONNRESET || errno == EPIPE) {
                n = 0; /* ISS-057 : reset client = EOF, pas un crash */
                break;
            }
            if (tls) {
                sp_diag_set(x->diag, SP_ERR_IO, x->line, x->col,
                            "%s", sp_tls_last_error());
            } else {
                sp_diag_set(x->diag, SP_ERR_IO, x->line, x->col,
                            "read() a echoue : %s", strerror(errno));
            }
            return false;
        }
    }
    if (!sp_string_from_bytes(x->arena, buf, (size_t)n, &s)) {
        sp_diag_set(x->diag, SP_ERR_OUT_OF_MEMORY, x->line, x->col,
                    "budget d'arene epuise (lecture reseau)");
        return false;
    }
    *x->out = sp_value_string(s);
    return true;
}

/* tcp_write(conn, chaine) -> nombre d'octets écrits. */
static bool fn_tcp_write(SpBuiltinCtx *x)
{
    int cfd;
    SpString *s = NULL;
    size_t off = 0;

    if (!fd_arg(x, 0, &cfd)) {
        return false;
    }
    if (!sp_value_as_string(x->args[1], &s) || s == NULL) {
        sp_diag_set(x->diag, SP_ERR_TYPE, x->line, x->col,
                    "tcp_write attend une chaine");
        return false;
    }
    {
        int tls = sp_tls_is_active(cfd);

        while (off < s->len) {
            ssize_t n;

            if (tls) {
                n = sp_tls_write(cfd, s->bytes + off, s->len - off);
            } else {
                n = write(cfd, s->bytes + off, s->len - off);
            }
            if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
                if (reactor_on(x) && !io_yield(x, cfd, POLLOUT)) {
                    return false; /* yield : message re-joué plus tard */
                }
                continue; /* main hors acteur : poll bloquant puis retry */
            }
            if (n < 0 && (errno == ECONNRESET || errno == EPIPE)) {
                break; /* ISS-057 : reset client = fin de connexion, pas un crash */
            }
            if (n <= 0) {
                if (tls) {
                    sp_diag_set(x->diag, SP_ERR_IO, x->line, x->col,
                                "%s", sp_tls_last_error());
                } else {
                    sp_diag_set(x->diag, SP_ERR_IO, x->line, x->col,
                                "write() a echoue : %s", strerror(errno));
                }
                return false;
            }
            off += (size_t)n;
        }
    }
    *x->out = sp_value_int((int64_t)off);
    return true;
}

/* tcp_close(fd) -> nil. */
static bool fn_tcp_close(SpBuiltinCtx *x)
{
    int fd;

    if (!fd_arg(x, 0, &fd)) {
        return false;
    }
    sp_tls_close(fd);
    (void)close(fd);
    *x->out = sp_value_nil();
    return true;
}

/* CP-82 : builtins TLS optionnels. Les echecs de handshake/verification
 * ne sont pas des erreurs fatales du VM : ils renvoient -1/false et le
 * message est lisible via tls_last_error(). */
static bool tls_path_arg(SpBuiltinCtx *x, size_t i, char *buf, size_t cap)
{
    SpString *s = NULL;

    if (!sp_value_as_string(x->args[i], &s) || s == NULL ||
        s->len >= cap) {
        sp_diag_set(x->diag, SP_ERR_TYPE, x->line, x->col,
                    "argument chemin TLS invalide");
        return false;
    }
    memcpy(buf, s->bytes, s->len);
    buf[s->len] = '\0';
    return true;
}

static bool fn_tls_available(SpBuiltinCtx *x)
{
    *x->out = sp_value_bool(sp_tls_available() != 0);
    return true;
}

static bool fn_tls_server_new(SpBuiltinCtx *x)
{
    char cert[4096];
    char key[4096];
    int handle;

    if (!tls_path_arg(x, 0, cert, sizeof(cert)) ||
        !tls_path_arg(x, 1, key, sizeof(key))) {
        return false;
    }
    handle = sp_tls_server_new(cert, key);
    *x->out = sp_value_int((int64_t)handle);
    return true;
}

static bool fn_tls_accept(SpBuiltinCtx *x)
{
    int64_t ctx = 0;
    int fd = -1;
    int res;

    if (!sp_value_as_int(x->args[0], &ctx) || ctx < 0 ||
        ctx > INT_MAX) {
        sp_diag_set(x->diag, SP_ERR_TYPE, x->line, x->col,
                    "tls_accept attend un contexte serveur >= 0");
        return false;
    }
    if (!fd_arg(x, 1, &fd)) {
        return false;
    }
    res = sp_tls_accept((int)ctx, fd);
    *x->out = sp_value_int((int64_t)res);
    return true;
}

static bool fn_tls_connect(SpBuiltinCtx *x)
{
    SpString *host = NULL;
    int64_t port = 0;
    char hbuf[256];
    char cabuf[4096];
    int fd = -1;

    if (!sp_value_as_string(x->args[0], &host) || host == NULL ||
        host->len >= sizeof(hbuf)) {
        sp_diag_set(x->diag, SP_ERR_TYPE, x->line, x->col,
                    "tls_connect attend une chaine host");
        return false;
    }
    if (!sp_value_as_int(x->args[1], &port) || port <= 0 || port > 65535) {
        sp_diag_set(x->diag, SP_ERR_TYPE, x->line, x->col,
                    "tls_connect attend un port (1..65535)");
        return false;
    }
    if (!tls_path_arg(x, 2, cabuf, sizeof(cabuf))) {
        return false;
    }
    memcpy(hbuf, host->bytes, host->len);
    hbuf[host->len] = '\0';
    if (!tcp_connect_raw(hbuf, port, &fd, x->diag, x->line, x->col)) {
        return false;
    }
    if (sp_tls_client_start(fd, hbuf, cabuf) != 1) {
        (void)close(fd);
        *x->out = sp_value_int((int64_t)-1);
        return true;
    }
    if (reactor_on(x)) {
        set_nonblock(fd);
    }
    *x->out = sp_value_int((int64_t)fd);
    return true;
}

static bool fn_tls_starttls(SpBuiltinCtx *x)
{
    int fd = -1;
    char hbuf[256];
    char cabuf[4096];
    SpString *host = NULL;

    if (!fd_arg(x, 0, &fd)) {
        return false;
    }
    if (!sp_value_as_string(x->args[1], &host) || host == NULL ||
        host->len >= sizeof(hbuf)) {
        sp_diag_set(x->diag, SP_ERR_TYPE, x->line, x->col,
                    "tls_starttls attend une chaine host");
        return false;
    }
    if (!tls_path_arg(x, 2, cabuf, sizeof(cabuf))) {
        return false;
    }
    memcpy(hbuf, host->bytes, host->len);
    hbuf[host->len] = '\0';
    *x->out = sp_value_bool(sp_tls_client_start(fd, hbuf, cabuf) == 1);
    return true;
}

static bool fn_tls_is_active(SpBuiltinCtx *x)
{
    int fd = -1;

    if (!fd_arg(x, 0, &fd)) {
        return false;
    }
    *x->out = sp_value_bool(sp_tls_is_active(fd) != 0);
    return true;
}

static bool fn_tls_last_error(SpBuiltinCtx *x)
{
    const char *msg = sp_tls_last_error();
    SpString *s = NULL;

    if (!sp_string_from_bytes(x->arena, msg, strlen(msg), &s)) {
        sp_diag_set(x->diag, SP_ERR_OUT_OF_MEMORY, x->line, x->col,
                    "budget d'arene epuise (tls_last_error)");
        return false;
    }
    *x->out = sp_value_string(s);
    return true;
}

/* tcp_peer_addr(conn) -> String : adresse IP d'origine (hors port). */
static bool fn_tcp_peer_addr(SpBuiltinCtx *x)
{
    int fd;
    struct sockaddr_storage storage;
    socklen_t len = sizeof(storage);

    if (!fd_arg(x, 0, &fd)) {
        return false;
    }
    if (getpeername(fd, (struct sockaddr *)&storage, &len) != 0) {
        sp_diag_set(x->diag, SP_ERR_IO, x->line, x->col,
                    "getpeername() a echoue : %s", strerror(errno));
        return false;
    }
    {
        char ip_buf[INET6_ADDRSTRLEN];
        size_t len_out;

        if (storage.ss_family == AF_INET) {
            struct sockaddr_in *sa = (struct sockaddr_in *)&storage;
            if (!inet_ntop(AF_INET, &sa->sin_addr, ip_buf,
                           sizeof(ip_buf))) {
                sp_diag_set(x->diag, SP_ERR_IO, x->line, x->col,
                            "inet_ntop() a echoue");
                return false;
            }
        } else if (storage.ss_family == AF_INET6) {
            struct sockaddr_in6 *sa = (struct sockaddr_in6 *)&storage;
            if (!inet_ntop(AF_INET6, &sa->sin6_addr, ip_buf,
                           sizeof(ip_buf))) {
                sp_diag_set(x->diag, SP_ERR_IO, x->line, x->col,
                            "inet_ntop() a echoue");
                return false;
            }
        } else {
            sp_diag_set(x->diag, SP_ERR_TYPE, x->line, x->col,
                        "tcp_peer_addr attend un descripteur TCP");
            return false;
        }
        {
            char *buf;
            size_t ip_len;
            ip_len = strlen(ip_buf);
            buf = sp_arena_alloc(x->arena, ip_len + 1);
            if (buf == NULL) {
                sp_diag_set(x->diag, SP_ERR_OUT_OF_MEMORY, x->line, x->col,
                            "tcp_peer_addr: allocation echoue");
                return false;
            }
            memcpy(buf, ip_buf, ip_len);
            buf[ip_len] = '\0';
            len_out = ip_len;
            {
                SpString *s = NULL;
                if (!sp_string_from_bytes(x->arena, buf, len_out, &s)) {
                    sp_diag_set(x->diag, SP_ERR_OUT_OF_MEMORY, x->line, x->col,
                                "budget d'arene epuise (tcp_peer_addr)");
                    return false;
                }
                *x->out = sp_value_string(s);
            }
        }
    }
    return true;
}

/* shutdown() -> bool : vrai si un signal SIGTERM/SIGINT a été reçu.
 * Les handlers sont enregistrés à la première visite (idempotent). */
static volatile sig_atomic_t g_shutdown_received = 0;
static void shutdown_handler(int sig)
{
    (void)sig;
    g_shutdown_received = 1;
}

static bool fn_shutdown(SpBuiltinCtx *x)
{
    static int handlers_registered = 0;

    if (!handlers_registered) {
        (void)signal(SIGTERM, shutdown_handler);
        (void)signal(SIGINT, shutdown_handler);
        handlers_registered = 1;
    }
    *x->out = sp_value_bool(g_shutdown_received != 0);
    return true;
}

/* hot_restart() -> bool : vrai si un signal SIGHUP a été reçu.
 * Handler enregistré à la première visite (idempotent), comme shutdown().
 * Lecture DESTRUCTIVE : consomme et remet à 0 le flag (un déclenchement =
 * un signal : la boucle de supervision re-fork les fetchers à la tick
 * suivante — pas d'état persistant). */
static volatile sig_atomic_t g_hot_restart_received = 0;
static void hot_restart_handler(int sig)
{
    (void)sig;
    g_hot_restart_received = 1;
}

static bool fn_hot_restart(SpBuiltinCtx *x)
{
    static int handlers_registered = 0;
    int received;

    if (!handlers_registered) {
        (void)signal(SIGHUP, hot_restart_handler);
        handlers_registered = 1;
    }
    received = g_hot_restart_received;
    g_hot_restart_received = 0;
    *x->out = sp_value_bool(received != 0);
    return true;
}

/* token_compare(a, b) -> bool : comparaison en temps constant de deux
 * chaînes (le contenu n'est pas révélé par l'analyse de temps ; la longueur
 * n'est PAS masquée — le token est un octet-cluster de longueur fixe
 * (admin token)). Utilisé par le serveur admin pour le token ADMIN_TOKEN. */
static bool fn_token_compare(SpBuiltinCtx *x)
{
    SpString *a = NULL;
    SpString *b = NULL;
    uint8_t diff;
    size_t i;
    size_t n;

    if (x->argc != 2 || !sp_value_as_string(x->args[0], &a) ||
        !sp_value_as_string(x->args[1], &b) || a == NULL || b == NULL) {
        sp_diag_set(x->diag, SP_ERR_TYPE, x->line, x->col,
                    "token_compare attend deux String");
        return false;
    }
    diff = 0;
    n = a->len > b->len ? a->len : b->len;
    for (i = 0; i < n; i++) {
        uint8_t ca = i < a->len ? (uint8_t)a->bytes[i] : 0;
        uint8_t cb = i < b->len ? (uint8_t)b->bytes[i] : 0;
        diff |= (uint8_t)(ca ^ cb);
    }
    diff |= (uint8_t)(a->len ^ b->len);
    *x->out = sp_value_bool(diff == 0);
    return true;
}

/* parse_tokens(line) -> Array<String> : partitionne une ligne
 * d'instruction en tokens (RFC 3501 §5.1.3) : les espaces (et les
 * tabulations) séparent les tokens ; une chaîne entre guillemets est
 * retournée comme un seul token dont le contenu ignore les guillemets
 * et dont les échappements backslash sont résolus (\" -> ", \\ -> \\,
 * \( -> (, etc.). Une chaîne entre guillemets vide est ignorée
 * (comportement du parseur Nina d'origine). Remplace le parser Nina
 * caractère-par-caractère de ImapParser#tokenize qui consommait
 * trop de pas de budget par session (SP_ACTOR_STEP_BUDGET = 100000). */
static bool fn_parse_tokens(SpBuiltinCtx *x)
{
    SpString *s = NULL;
    SpArray *out = NULL;
    size_t i = 0;
    size_t n = 0;

    if (x->argc != 1 || !sp_value_as_string(x->args[0], &s) || s == NULL) {
        sp_diag_set(x->diag, SP_ERR_TYPE, x->line, x->col,
                    "parse_tokens attend une String");
        return false;
    }
    n = s->len;
    out = sp_array_new(x->arena);
    if (out == NULL) {
        sp_diag_set(x->diag, SP_ERR_OUT_OF_MEMORY, x->line, x->col,
                    "budget d'arene epuise (parse_tokens)");
        return false;
    }
    while (i < n) {
        char c = s->bytes[i];
        if (c == ' ' || c == '\t') {
            i = i + 1;
            continue;
        }
        if (c == '"') {
            SpString *tok = NULL;

            i = i + 1;
            tok = sp_string_new(x->arena);
            if (tok == NULL) {
                sp_diag_set(x->diag, SP_ERR_OUT_OF_MEMORY, x->line, x->col,
                            "budget d'arene epuise (parse_tokens)");
                return false;
            }
            for (;;) {
                if (i >= n) {
                    break; /* guillemet non fermant : on garde ce qu'on a */
                }
                c = s->bytes[i];
                if (c == '\\' && i + 1 < n) {
                    if (!sp_string_append(x->arena, tok, s->bytes + i + 1, 1)) {
                        sp_diag_set(x->diag, SP_ERR_OUT_OF_MEMORY, x->line, x->col,
                                    "budget d'arene epuise (parse_tokens)");
                        return false;
                    }
                    i = i + 2;
                    continue;
                }
                if (c == '"') {
                    i = i + 1;
                    break;
                }
                if (!sp_string_append(x->arena, tok, s->bytes + i, 1)) {
                    sp_diag_set(x->diag, SP_ERR_OUT_OF_MEMORY, x->line, x->col,
                                "budget d'arene epuise (parse_tokens)");
                    return false;
                }
                i = i + 1;
            }
            if (tok->len > 0 &&
                !sp_array_push(x->arena, out, sp_value_string(tok))) {
                sp_diag_set(x->diag, SP_ERR_OUT_OF_MEMORY, x->line, x->col,
                            "budget d'arene epuise (parse_tokens)");
                return false;
            }
            continue;
        }
        {
            /* run non cité jusqu'à un espace/tabulation/guillemet */
            SpString *tok = NULL;

            tok = sp_string_new(x->arena);
            if (tok == NULL) {
                sp_diag_set(x->diag, SP_ERR_OUT_OF_MEMORY, x->line, x->col,
                            "budget d'arene epuise (parse_tokens)");
                return false;
            }
            while (i < n) {
                c = s->bytes[i];
                if (c == ' ' || c == '\t' || c == '"') {
                    break;
                }
                if (!sp_string_append(x->arena, tok, s->bytes + i, 1)) {
                    sp_diag_set(x->diag, SP_ERR_OUT_OF_MEMORY, x->line, x->col,
                                "budget d'arene epuise (parse_tokens)");
                    return false;
                }
                i = i + 1;
            }
            if (tok->len > 0 &&
                !sp_array_push(x->arena, out, sp_value_string(tok))) {
                sp_diag_set(x->diag, SP_ERR_OUT_OF_MEMORY, x->line, x->col,
                            "budget d'arene epuise (parse_tokens)");
                return false;
            }
        }
    }
    *x->out = sp_value_array(out);
    return true;
}

/* parse_imap_tokens(line) -> Array<String> : tokénisation IMAP pour
 * ImapParser (NINAPS). Comme parse_tokens, mais : (1) les parenthèses
 * hors guillemets deviennent des tokens séparés, (2) un atome entre
 * crochets (BODY.PEEK[HEADER.FIELDS (SUBJECT)]) reste un seul token,
 * (3) une chaîne vide "" est conservée (LIST "" "*"), (4) tout est
 * coupé au premier CR/LF. Implémenté en C pour ne pas exploser le
 * budget de pas par session (SP_ACTOR_STEP_BUDGET). */
static bool fn_parse_imap_tokens(SpBuiltinCtx *x)
{
    SpString *s = NULL;
    SpArray *out = NULL;
    size_t i = 0;
    size_t n = 0;

    if (x->argc != 1 || !sp_value_as_string(x->args[0], &s) || s == NULL) {
        sp_diag_set(x->diag, SP_ERR_TYPE, x->line, x->col,
                    "parse_imap_tokens attend une String");
        return false;
    }
    n = s->len;
    for (i = 0; i < n; i++) {
        if (s->bytes[i] == '\r' || s->bytes[i] == '\n') {
            n = i;
            break;
        }
    }
    out = sp_array_new(x->arena);
    if (out == NULL) {
        sp_diag_set(x->diag, SP_ERR_OUT_OF_MEMORY, x->line, x->col,
                    "budget d'arene epuise (parse_imap_tokens)");
        return false;
    }
    i = 0;
    while (i < n) {
        char c = s->bytes[i];
        if (c == ' ' || c == '\t') {
            i = i + 1;
            continue;
        }
        if (c == '(' || c == ')') {
            SpString *p = sp_string_new(x->arena);
            if (p == NULL || !sp_string_append(x->arena, p, &c, 1) ||
                !sp_array_push(x->arena, out, sp_value_string(p))) {
                sp_diag_set(x->diag, SP_ERR_OUT_OF_MEMORY, x->line, x->col,
                            "budget d'arene epuise (parse_imap_tokens)");
                return false;
            }
            i = i + 1;
            continue;
        }
        if (c == '"') {
            SpString *tok = sp_string_new(x->arena);
            if (tok == NULL) {
                sp_diag_set(x->diag, SP_ERR_OUT_OF_MEMORY, x->line, x->col,
                            "budget d'arene epuise (parse_imap_tokens)");
                return false;
            }
            i = i + 1;
            while (i < n) {
                c = s->bytes[i];
                if (c == '\\' && i + 1 < n) {
                    if (!sp_string_append(x->arena, tok, s->bytes + i + 1, 1)) {
                        sp_diag_set(x->diag, SP_ERR_OUT_OF_MEMORY, x->line, x->col,
                                    "budget d'arene epuise (parse_imap_tokens)");
                        return false;
                    }
                    i = i + 2;
                    continue;
                }
                if (c == '"') {
                    i = i + 1;
                    break;
                }
                if (!sp_string_append(x->arena, tok, s->bytes + i, 1)) {
                    sp_diag_set(x->diag, SP_ERR_OUT_OF_MEMORY, x->line, x->col,
                                "budget d'arene epuise (parse_imap_tokens)");
                    return false;
                }
                i = i + 1;
            }
            if (!sp_array_push(x->arena, out, sp_value_string(tok))) {
                sp_diag_set(x->diag, SP_ERR_OUT_OF_MEMORY, x->line, x->col,
                            "budget d'arene epuise (parse_imap_tokens)");
                return false;
            }
            continue;
        }
        {
            SpString *tok = sp_string_new(x->arena);
            bool in_bracket = false;
            if (tok == NULL) {
                sp_diag_set(x->diag, SP_ERR_OUT_OF_MEMORY, x->line, x->col,
                            "budget d'arene epuise (parse_imap_tokens)");
                return false;
            }
            while (i < n) {
                c = s->bytes[i];
                if (in_bracket) {
                    if (!sp_string_append(x->arena, tok, &c, 1)) {
                        sp_diag_set(x->diag, SP_ERR_OUT_OF_MEMORY, x->line, x->col,
                                    "budget d'arene epuise (parse_imap_tokens)");
                        return false;
                    }
                    if (c == ']') {
                        in_bracket = false;
                    }
                    i = i + 1;
                    continue;
                }
                if (c == '[') {
                    in_bracket = true;
                    if (!sp_string_append(x->arena, tok, &c, 1)) {
                        sp_diag_set(x->diag, SP_ERR_OUT_OF_MEMORY, x->line, x->col,
                                    "budget d'arene epuise (parse_imap_tokens)");
                        return false;
                    }
                    i = i + 1;
                    continue;
                }
                if (c == ' ' || c == '\t' || c == '(' || c == ')' || c == '"') {
                    break;
                }
                if (!sp_string_append(x->arena, tok, &c, 1)) {
                    sp_diag_set(x->diag, SP_ERR_OUT_OF_MEMORY, x->line, x->col,
                                "budget d'arene epuise (parse_imap_tokens)");
                    return false;
                }
                i = i + 1;
            }
            if (tok->len > 0 &&
                !sp_array_push(x->arena, out, sp_value_string(tok))) {
                sp_diag_set(x->diag, SP_ERR_OUT_OF_MEMORY, x->line, x->col,
                            "budget d'arene epuise (parse_imap_tokens)");
                return false;
            }
        }
    }
    *x->out = sp_value_array(out);
    return true;
}

/* to_upper(s) -> String : casse majuscule (a-z -> A-Z). Entrée binaire
 * non décodée : tout octet hors a-z passe inchangé. */
static bool fn_to_upper(SpBuiltinCtx *x)
{
    SpString *s = NULL;
    SpString *out = NULL;
    size_t i;

    if (x->argc != 1 || !sp_value_as_string(x->args[0], &s) || s == NULL) {
        sp_diag_set(x->diag, SP_ERR_TYPE, x->line, x->col,
                    "to_upper attend une String");
        return false;
    }
    out = sp_string_new(x->arena);
    if (out == NULL) {
        sp_diag_set(x->diag, SP_ERR_OUT_OF_MEMORY, x->line, x->col,
                    "budget d'arene epuise (to_upper)");
        return false;
    }
    for (i = 0; i < s->len; i++) {
        uint8_t c = (uint8_t)s->bytes[i];

        if (c >= (uint8_t)'a' && c <= (uint8_t)'z') {
            c = (uint8_t)(c - (uint8_t)32);
        }
        if (!sp_string_append(x->arena, out, (const char *)&c, 1)) {
            sp_diag_set(x->diag, SP_ERR_OUT_OF_MEMORY, x->line, x->col,
                        "budget d'arene epuise (to_upper)");
            return false;
        }
    }
    *x->out = sp_value_string(out);
    return true;
}

/* ord(char) -> Integer : code octet d'une chaîne d'exactement un octet. */
static bool fn_ord(SpBuiltinCtx *x)
{
    SpString *s = NULL;

    if (x->argc != 1 || !sp_value_as_string(x->args[0], &s) ||
        s == NULL || s->len != 1) {
        sp_diag_set(x->diag, SP_ERR_TYPE, x->line, x->col,
                    "ord attend une chaîne d'un octet");
        return false;
    }
    *x->out = sp_value_int((int64_t)(uint8_t)s->bytes[0]);
    return true;
}

/* char_by_code(n) -> String : une chaîne d'un octet (0..255). */
static bool fn_char_by_code(SpBuiltinCtx *x)
{
    int64_t n = 0;
    uint8_t c;
    SpString *out = NULL;

    if (x->argc != 1 || !sp_value_as_int(x->args[0], &n)) {
        sp_diag_set(x->diag, SP_ERR_TYPE, x->line, x->col,
                    "char_by_code attend un entier");
        return false;
    }
    if (n < 0 || n > 255) {
        sp_diag_set(x->diag, SP_ERR_TYPE, x->line, x->col,
                    "char_by_code: entier hors plage (0..255)");
        return false;
    }
    c = (uint8_t)n;
    out = sp_string_new(x->arena);
    if (out == NULL) {
        sp_diag_set(x->diag, SP_ERR_OUT_OF_MEMORY, x->line, x->col,
                    "budget d'arene epuise (char_by_code)");
        return false;
    }
    if (!sp_string_append(x->arena, out, (const char *)&c, 1)) {
        sp_diag_set(x->diag, SP_ERR_OUT_OF_MEMORY, x->line, x->col,
                    "budget d'arene epuise (char_by_code)");
        return false;
    }
    *x->out = sp_value_string(out);
    return true;
}

/* base64_decode(s) -> String : décodage base64 (alphabétique standard
 * + padding '='). Entrée ignorée au-delà du padding ; octets invalides
 * sont ignorés (pas d'erreur dure — RFC 2047 Q/B n'exige pas de
 * validation stricte ; l'appelant gère l'échec silencieux). */
static int base64_char_value(char c)
{
    if (c >= 'A' && c <= 'Z') return c - 'A';
    if (c >= 'a' && c <= 'z') return c - 'a' + 26;
    if (c >= '0' && c <= '9') return c - '0' + 52;
    if (c == '+') return 62;
    if (c == '/') return 63;
    return -1;
}

static bool fn_base64_decode(SpBuiltinCtx *x)
{
    SpString *s = NULL;
    SpString *out = NULL;
    size_t i = 0;
    size_t n = 0;
    uint32_t acc = 0;
    int bits = 0;

    if (x->argc != 1 || !sp_value_as_string(x->args[0], &s) || s == NULL) {
        sp_diag_set(x->diag, SP_ERR_TYPE, x->line, x->col,
                    "base64_decode attend une String");
        return false;
    }
    n = s->len;
    out = sp_string_new(x->arena);
    if (out == NULL) {
        sp_diag_set(x->diag, SP_ERR_OUT_OF_MEMORY, x->line, x->col,
                    "budget d'arene epuise (base64_decode)");
        return false;
    }
    for (i = 0; i < n; i++) {
        char c = s->bytes[i];
        int v;

        if (c == '=' || c == ' ' || c == '\t' || c == '\r' || c == '\n') {
            continue;
        }
        v = base64_char_value(c);
        if (v < 0) {
            continue;
        }
        acc = (acc << 6) | (uint32_t)v;
        bits += 6;
        if (bits >= 8) {
            uint8_t byte = (uint8_t)((acc >> (bits - 8)) & 0xff);

            bits -= 8;
            acc = acc & (((uint32_t)1 << bits) - 1u);
            if (!sp_string_append(x->arena, out, (const char *)&byte, 1)) {
                sp_diag_set(x->diag, SP_ERR_OUT_OF_MEMORY, x->line, x->col,
                            "budget d'arene epuise (base64_decode)");
                return false;
            }
        }
    }
    *x->out = sp_value_string(out);
    return true;
}

/* base64_encode(s) -> String : encodage base64 standard avec padding. */
static bool fn_base64_encode(SpBuiltinCtx *x)
{
    static const char B64[] =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    SpString *s = NULL;
    SpString *out = NULL;
    char *buf;
    size_t n;
    size_t out_len;
    size_t i = 0;
    size_t j = 0;

    if (x->argc != 1 || !sp_value_as_string(x->args[0], &s) || s == NULL) {
        sp_diag_set(x->diag, SP_ERR_TYPE, x->line, x->col,
                    "base64_encode attend une String");
        return false;
    }
    n = s->len;
    if (n > (SIZE_MAX - 2) / 4) {
        sp_diag_set(x->diag, SP_ERR_LIMIT, x->line, x->col,
                    "base64_encode: taille d'entree excessive");
        return false;
    }
    out_len = ((n + 2) / 3) * 4;
    if (out_len > SP_MAX_STRING_BYTES) {
        sp_diag_set(x->diag, SP_ERR_LIMIT, x->line, x->col,
                    "base64_encode: sortie trop grande");
        return false;
    }
    buf = sp_arena_alloc(x->arena, out_len == 0 ? 1 : out_len);
    if (buf == NULL) {
        sp_diag_set(x->diag, SP_ERR_OUT_OF_MEMORY, x->line, x->col,
                    "budget d'arene epuise (base64_encode)");
        return false;
    }
    while (i < n) {
        size_t rem = n - i;
        uint32_t a = (uint8_t)s->bytes[i];
        uint32_t b = rem > 1 ? (uint8_t)s->bytes[i + 1] : 0;
        uint32_t c = rem > 2 ? (uint8_t)s->bytes[i + 2] : 0;
        uint32_t triple = (a << 16) | (b << 8) | c;

        buf[j++] = B64[(triple >> 18) & 0x3f];
        buf[j++] = B64[(triple >> 12) & 0x3f];
        if (rem > 1) {
            buf[j++] = B64[(triple >> 6) & 0x3f];
        } else {
            buf[j++] = '=';
        }
        if (rem > 2) {
            buf[j++] = B64[triple & 0x3f];
        } else {
            buf[j++] = '=';
        }
        i += 3;
    }
    if (!sp_string_from_bytes(x->arena, buf, out_len, &out)) {
        sp_diag_set(x->diag, SP_ERR_OUT_OF_MEMORY, x->line, x->col,
                    "budget d'arene epuise (base64_encode)");
        return false;
    }
    *x->out = sp_value_string(out);
    return true;
}

static int url_unhex(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

/* url_decode(s) -> String : decode %XX (hex valide) et '+' -> espace.
 * Un '%' invalide (pas deux hex) reste litteral. */
static bool fn_url_decode(SpBuiltinCtx *x)
{
    SpString *s = NULL;
    SpString *out = NULL;
    char *buf;
    size_t i = 0;
    size_t j = 0;

    if (x->argc != 1 || !sp_value_as_string(x->args[0], &s) || s == NULL) {
        sp_diag_set(x->diag, SP_ERR_TYPE, x->line, x->col,
                    "url_decode attend une String");
        return false;
    }
    buf = sp_arena_alloc(x->arena, s->len == 0 ? 1 : s->len);
    if (buf == NULL) {
        sp_diag_set(x->diag, SP_ERR_OUT_OF_MEMORY, x->line, x->col,
                    "budget d'arene epuise (url_decode)");
        return false;
    }
    while (i < s->len) {
        char c = s->bytes[i];

        if (c == '%' && i + 2 < s->len) {
            int hi = url_unhex(s->bytes[i + 1]);
            int lo = url_unhex(s->bytes[i + 2]);

            if (hi >= 0 && lo >= 0) {
                buf[j++] = (char)((hi << 4) | lo);
                i += 3;
                continue;
            }
        }
        if (c == '+') {
            buf[j++] = ' ';
        } else {
            buf[j++] = c;
        }
        i++;
    }
    if (!sp_string_from_bytes(x->arena, buf, j, &out)) {
        sp_diag_set(x->diag, SP_ERR_OUT_OF_MEMORY, x->line, x->col,
                    "budget d'arene epuise (url_decode)");
        return false;
    }
    *x->out = sp_value_string(out);
    return true;
}

/* url_encode(s) -> String : percent-encodage RFC 3986, octets non
 * unreserved -> %XX majuscules (espace -> %20, '+' -> %2B). */
static bool fn_url_encode(SpBuiltinCtx *x)
{
    static const char HEXU[] = "0123456789ABCDEF";
    SpString *s = NULL;
    SpString *out = NULL;
    char *buf;
    size_t i;
    size_t j = 0;

    if (x->argc != 1 || !sp_value_as_string(x->args[0], &s) || s == NULL) {
        sp_diag_set(x->diag, SP_ERR_TYPE, x->line, x->col,
                    "url_encode attend une String");
        return false;
    }
    if (s->len > SP_MAX_STRING_BYTES / 3) {
        sp_diag_set(x->diag, SP_ERR_LIMIT, x->line, x->col,
                    "url_encode: sortie trop grande");
        return false;
    }
    buf = sp_arena_alloc(x->arena, s->len * 3 + 1);
    if (buf == NULL) {
        sp_diag_set(x->diag, SP_ERR_OUT_OF_MEMORY, x->line, x->col,
                    "budget d'arene epuise (url_encode)");
        return false;
    }
    for (i = 0; i < s->len; i++) {
        unsigned char c = (unsigned char)s->bytes[i];

        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
            (c >= '0' && c <= '9') || c == '-' || c == '_' ||
            c == '.' || c == '~') {
            buf[j++] = (char)c;
        } else {
            buf[j++] = '%';
            buf[j++] = HEXU[c >> 4];
            buf[j++] = HEXU[c & 0x0f];
        }
    }
    if (!sp_string_from_bytes(x->arena, buf, j, &out)) {
        sp_diag_set(x->diag, SP_ERR_OUT_OF_MEMORY, x->line, x->col,
                    "budget d'arene epuise (url_encode)");
        return false;
    }
    *x->out = sp_value_string(out);
    return true;
}

/* ---------------------------------------------------------------- */
/* M1 Stück — helpers chaînes (S1.5)                                 */
/* ---------------------------------------------------------------- */

static bool str_arg(SpBuiltinCtx *x, size_t idx, const char *fn,
                    SpString **out)
{
    if (!sp_value_as_string(x->args[idx], out) || *out == NULL) {
        sp_diag_set(x->diag, SP_ERR_TYPE, x->line, x->col,
                    "%s attend une String en argument %zu", fn, idx + 1);
        return false;
    }
    return true;
}

/* str_replace(s, old, new) -> String : remplace toutes les occurrences
 * littérales non chevauchantes, de gauche à droite. old vide -> copie
 * inchangée. */
static bool fn_str_replace(SpBuiltinCtx *x)
{
    SpString *s = NULL;
    SpString *old = NULL;
    SpString *rep = NULL;
    SpString *out = NULL;
    size_t i = 0;
    size_t count = 0;
    size_t total;

    if (!str_arg(x, 0, "str_replace", &s) ||
        !str_arg(x, 1, "str_replace", &old) ||
        !str_arg(x, 2, "str_replace", &rep)) {
        return false;
    }
    if (old->len == 0) {
        if (!sp_string_from_bytes(x->arena, s->bytes, s->len, &out)) {
            sp_diag_set(x->diag, SP_ERR_OUT_OF_MEMORY, x->line, x->col,
                        "budget d'arene epuise (str_replace)");
            return false;
        }
        *x->out = sp_value_string(out);
        return true;
    }
    while (i + old->len <= s->len) {
        if (memcmp(s->bytes + i, old->bytes, old->len) == 0) {
            count++;
            i += old->len;
        } else {
            i++;
        }
    }
    total = s->len - count * old->len;
    if (rep->len > 0 && count > (SP_MAX_STRING_BYTES - total) / rep->len) {
        sp_diag_set(x->diag, SP_ERR_LIMIT, x->line, x->col,
                    "str_replace: sortie trop grande");
        return false;
    }
    total += count * rep->len;
    out = sp_string_new(x->arena);
    if (out == NULL) {
        sp_diag_set(x->diag, SP_ERR_OUT_OF_MEMORY, x->line, x->col,
                    "budget d'arene epuise (str_replace)");
        return false;
    }
    i = 0;
    while (i < s->len) {
        if (i + old->len <= s->len &&
            memcmp(s->bytes + i, old->bytes, old->len) == 0) {
            if (rep->len > 0 &&
                !sp_string_append(x->arena, out, rep->bytes, rep->len)) {
                sp_diag_set(x->diag, SP_ERR_OUT_OF_MEMORY, x->line, x->col,
                            "budget d'arene epuise (str_replace)");
                return false;
            }
            i += old->len;
        } else {
            if (!sp_string_append(x->arena, out, s->bytes + i, 1)) {
                sp_diag_set(x->diag, SP_ERR_OUT_OF_MEMORY, x->line, x->col,
                            "budget d'arene epuise (str_replace)");
                return false;
            }
            i++;
        }
    }
    *x->out = sp_value_string(out);
    return true;
}

/* str_index_of(s, needle) -> Integer : premier index d'octet, -1 si
 * absent ; needle vide -> 0. */
static bool fn_str_index_of(SpBuiltinCtx *x)
{
    SpString *s = NULL;
    SpString *needle = NULL;
    size_t i;

    if (!str_arg(x, 0, "str_index_of", &s) ||
        !str_arg(x, 1, "str_index_of", &needle)) {
        return false;
    }
    if (needle->len == 0) {
        *x->out = sp_value_int(0);
        return true;
    }
    for (i = 0; i + needle->len <= s->len; i++) {
        if (memcmp(s->bytes + i, needle->bytes, needle->len) == 0) {
            *x->out = sp_value_int((int64_t)i);
            return true;
        }
    }
    *x->out = sp_value_int(-1);
    return true;
}

/* str_join(array, sep) -> String : éléments String uniquement. */
static bool fn_str_join(SpBuiltinCtx *x)
{
    SpArray *arr = NULL;
    SpString *sep = NULL;
    SpString *out = NULL;
    size_t i;
    size_t total = 0;

    if (!sp_value_as_array(x->args[0], &arr) || arr == NULL) {
        sp_diag_set(x->diag, SP_ERR_TYPE, x->line, x->col,
                    "str_join attend un Array en argument 1");
        return false;
    }
    if (!str_arg(x, 1, "str_join", &sep)) {
        return false;
    }
    for (i = 0; i < arr->len; i++) {
        SpString *item = NULL;

        if (!sp_value_as_string(arr->items[i], &item) || item == NULL) {
            sp_diag_set(x->diag, SP_ERR_TYPE, x->line, x->col,
                        "str_join: element %zu non String", i);
            return false;
        }
        if (item->len > SP_MAX_STRING_BYTES - total) {
            sp_diag_set(x->diag, SP_ERR_LIMIT, x->line, x->col,
                        "str_join: sortie trop grande");
            return false;
        }
        total += item->len;
        if (i + 1 < arr->len) {
            if (sep->len > SP_MAX_STRING_BYTES - total) {
                sp_diag_set(x->diag, SP_ERR_LIMIT, x->line, x->col,
                            "str_join: sortie trop grande");
                return false;
            }
            total += sep->len;
        }
    }
    out = sp_string_new(x->arena);
    if (out == NULL) {
        sp_diag_set(x->diag, SP_ERR_OUT_OF_MEMORY, x->line, x->col,
                    "budget d'arene epuise (str_join)");
        return false;
    }
    for (i = 0; i < arr->len; i++) {
        SpString *item = NULL;

        (void)sp_value_as_string(arr->items[i], &item);
        if (item->len > 0 &&
            !sp_string_append(x->arena, out, item->bytes, item->len)) {
            sp_diag_set(x->diag, SP_ERR_OUT_OF_MEMORY, x->line, x->col,
                        "budget d'arene epuise (str_join)");
            return false;
        }
        if (i + 1 < arr->len && sep->len > 0 &&
            !sp_string_append(x->arena, out, sep->bytes, sep->len)) {
            sp_diag_set(x->diag, SP_ERR_OUT_OF_MEMORY, x->line, x->col,
                        "budget d'arene epuise (str_join)");
            return false;
        }
    }
    *x->out = sp_value_string(out);
    return true;
}

static bool str_is_ws(unsigned char c)
{
    return c == ' ' || c == '\t' || c == '\n' || c == '\r' ||
           c == '\v' || c == '\f';
}

/* str_trim(s) -> String : retire les espaces ASCII (space, \t, \n, \r,
 * \v, \f) au début et à la fin. */
static bool fn_str_trim(SpBuiltinCtx *x)
{
    SpString *s = NULL;
    SpString *out = NULL;
    size_t start = 0;
    size_t end;

    if (!str_arg(x, 0, "str_trim", &s)) {
        return false;
    }
    end = s->len;
    while (start < end && str_is_ws((unsigned char)s->bytes[start])) {
        start++;
    }
    while (end > start && str_is_ws((unsigned char)s->bytes[end - 1])) {
        end--;
    }
    if (!sp_string_from_bytes(x->arena, s->bytes + start, end - start,
                              &out)) {
        sp_diag_set(x->diag, SP_ERR_OUT_OF_MEMORY, x->line, x->col,
                    "budget d'arene epuise (str_trim)");
        return false;
    }
    *x->out = sp_value_string(out);
    return true;
}

/* str_starts_with(s, prefix) -> bool */
static bool fn_str_starts_with(SpBuiltinCtx *x)
{
    SpString *s = NULL;
    SpString *p = NULL;

    if (!str_arg(x, 0, "str_starts_with", &s) ||
        !str_arg(x, 1, "str_starts_with", &p)) {
        return false;
    }
    if (p->len > s->len) {
        *x->out = sp_value_bool(false);
        return true;
    }
    *x->out = sp_value_bool(p->len == 0 ||
                            memcmp(s->bytes, p->bytes, p->len) == 0);
    return true;
}

/* str_ends_with(s, suffix) -> bool */
static bool fn_str_ends_with(SpBuiltinCtx *x)
{
    SpString *s = NULL;
    SpString *p = NULL;

    if (!str_arg(x, 0, "str_ends_with", &s) ||
        !str_arg(x, 1, "str_ends_with", &p)) {
        return false;
    }
    if (p->len > s->len) {
        *x->out = sp_value_bool(false);
        return true;
    }
    *x->out = sp_value_bool(p->len == 0 ||
                            memcmp(s->bytes + (s->len - p->len), p->bytes,
                                   p->len) == 0);
    return true;
}

/* str_css_balanced(s) -> bool : accolades CSS equilibrees, en ignorant
 * les commentaires et chaines (meme algorithme que l'ancien scan NINA,
 * en C pour rester dans le budget de pas acteur). */
static bool fn_str_css_balanced(SpBuiltinCtx *x)
{
    SpString *s = NULL;
    size_t i = 0;
    int64_t depth = 0;
    int quote = 0;
    bool comment = false;

    if (!str_arg(x, 0, "str_css_balanced", &s)) {
        return false;
    }
    while (i < s->len) {
        unsigned char c = (unsigned char)s->bytes[i];

        if (comment) {
            if (c == 42 && i + 1 < s->len && s->bytes[i + 1] == 47) {
                comment = false;
                i++;
            }
        } else if (quote != 0) {
            if (c == 92) {
                i++;
            } else if (c == (unsigned char)quote) {
                quote = 0;
            }
        } else if (c == 47 && i + 1 < s->len && s->bytes[i + 1] == 42) {
            comment = true;
            i++;
        } else if (c == 34 || c == 39) {
            quote = (int)c;
        } else if (c == 123) {
            depth++;
        } else if (c == 125) {
            depth--;
            if (depth < 0) {
                *x->out = sp_value_bool(false);
                return true;
            }
        }
        i++;
    }
    *x->out = sp_value_bool(quote == 0 && !comment && depth == 0);
    return true;
}

/* str_js_balanced(s) -> bool : ()[]{} equilibres en ignorant chaines et
 * commentaires JS (meme algorithme que l'ancien scan NINA, en C). */
static bool fn_str_js_balanced(SpBuiltinCtx *x)
{
    SpString *s = NULL;
    size_t i = 0;
    int64_t paren = 0;
    int64_t brack = 0;
    int64_t brace = 0;
    int quote = 0;
    bool comment_line = false;
    bool comment_block = false;

    if (!str_arg(x, 0, "str_js_balanced", &s)) {
        return false;
    }
    while (i < s->len) {
        unsigned char c = (unsigned char)s->bytes[i];
        unsigned char nxt = (unsigned char)((i + 1 < s->len) ? s->bytes[i + 1] : 0);

        if (comment_line) {
            if (c == 10) {
                comment_line = false;
            }
        } else if (comment_block) {
            if (c == 42 && i + 1 < s->len && nxt == 47) {
                comment_block = false;
                i++;
            }
        } else if (quote != 0) {
            if (c == 92) {
                i++;
            } else if (c == (unsigned char)quote) {
                quote = 0;
            }
        } else if (c == 47 && i + 1 < s->len && nxt == 47) {
            comment_line = true;
            i++;
        } else if (c == 47 && i + 1 < s->len && nxt == 42) {
            comment_block = true;
            i++;
        } else if (c == 34 || c == 39 || c == 96) {
            quote = (int)c;
        } else if (c == 40) {
            paren++;
        } else if (c == 41) {
            paren--;
            if (paren < 0) {
                *x->out = sp_value_bool(false);
                return true;
            }
        } else if (c == 91) {
            brack++;
        } else if (c == 93) {
            brack--;
            if (brack < 0) {
                *x->out = sp_value_bool(false);
                return true;
            }
        } else if (c == 123) {
            brace++;
        } else if (c == 125) {
            brace--;
            if (brace < 0) {
                *x->out = sp_value_bool(false);
                return true;
            }
        }
        i++;
    }
    *x->out = sp_value_bool(quote == 0 && !comment_block &&
                            paren == 0 && brack == 0 && brace == 0);
    return true;
}

/* ---------------------------------------------------------------- */
/* M1 Stück — filesystem atomique (D7 / S1.4)                        */
/* ---------------------------------------------------------------- */

#define SP_FS_PATH_MAX ((size_t)4096)

static bool fs_path_arg(SpBuiltinCtx *x, size_t idx, const char *fn,
                        char *pbuf, size_t cap)
{
    SpString *path = NULL;

    if (!sp_value_as_string(x->args[idx], &path) || path == NULL) {
        sp_diag_set(x->diag, SP_ERR_TYPE, x->line, x->col,
                    "%s attend une chaine (chemin) en argument %zu", fn,
                    idx + 1);
        return false;
    }
    if (path->len >= cap) {
        sp_diag_set(x->diag, SP_ERR_LIMIT, x->line, x->col,
                    "%s: chemin trop long", fn);
        return false;
    }
    memcpy(pbuf, path->bytes, path->len);
    pbuf[path->len] = '\0';
    return true;
}

static bool fs_mode_arg(SpBuiltinCtx *x, size_t idx, int64_t defval,
                        const char *fn, mode_t *out)
{
    int64_t mode = defval;

    if (x->argc > idx) {
        if (!sp_value_as_int(x->args[idx], &mode) || mode < 0 ||
            mode > 0777) {
            sp_diag_set(x->diag, SP_ERR_TYPE, x->line, x->col,
                        "%s: mode attendu entier 0..511 (decimal)", fn);
            return false;
        }
    }
    *out = (mode_t)mode;
    return true;
}

/* atomic_write_file(path, data[, mode]) -> octets ecrits.
 * Temp sibling meme repertoire (nom aleatoire CSPRNG), ecriture, fsync,
 * fchmod, rename, puis fsync best-effort du repertoire parent. */
static bool fn_atomic_write_file(SpBuiltinCtx *x)
{
    SpString *data = NULL;
    char pbuf[SP_FS_PATH_MAX];
    char tbuf[SP_FS_PATH_MAX];
    char dbuf[SP_FS_PATH_MAX];
    mode_t mode = 0;
    size_t slash = 0;
    size_t dlen = 0;
    size_t tlen = 0;
    size_t total = 0;
    bool have_slash = false;
    int fd = -1;
    int attempt;
    struct stat st;

    if (!fs_path_arg(x, 0, "atomic_write_file", pbuf, sizeof(pbuf))) {
        return false;
    }
    if (!sp_value_as_string(x->args[1], &data) || data == NULL) {
        sp_diag_set(x->diag, SP_ERR_TYPE, x->line, x->col,
                    "atomic_write_file attend une chaine (donnees)");
        return false;
    }
    if (!fs_mode_arg(x, 2, 420, "atomic_write_file", &mode)) {
        return false;
    }
    {
        size_t i;

        for (i = 0; i < SP_FS_PATH_MAX && pbuf[i] != '\0'; i++) {
            if (pbuf[i] == '/') {
                slash = i;
                have_slash = true;
            }
        }
    }
    if (have_slash) {
        dlen = slash == 0 ? 1 : slash;
    } else {
        dlen = 1;
    }
    if (dlen + 1 + 12 + 18 >= sizeof(tbuf) ||
        strlen(pbuf + (have_slash ? slash + 1 : 0)) + dlen + 22 >=
            sizeof(tbuf)) {
        sp_diag_set(x->diag, SP_ERR_LIMIT, x->line, x->col,
                    "atomic_write_file: chemin temporaire trop long");
        return false;
    }
    if (have_slash) {
        memcpy(dbuf, pbuf, dlen);
        dbuf[dlen] = '\0';
    } else {
        dbuf[0] = '.';
        dbuf[1] = '\0';
    }
    if (lstat(pbuf, &st) == 0 && S_ISLNK(st.st_mode)) {
        sp_diag_set(x->diag, SP_ERR_IO, x->line, x->col,
                    "atomic_write_file: cible symlink refusee");
        return false;
    }
    for (attempt = 0; attempt < 16; attempt++) {
        uint8_t rnd[8];
        static const char HEX[] = "0123456789abcdef";
        size_t k;

        if (sp_csprng_bytes(rnd, sizeof(rnd)) != 0) {
            sp_diag_set(x->diag, SP_ERR_IO, x->line, x->col,
                        "atomic_write_file: CSPRNG indisponible");
            return false;
        }
        tlen = 0;
        if (have_slash) {
            memcpy(tbuf, pbuf, dlen);
            tlen = dlen;
            if (dlen == 1 && pbuf[0] == '/') {
                /* dlen == 1 couvre deja le '/' racine */
            } else {
                tbuf[tlen++] = '/';
            }
            memcpy(tbuf + tlen, pbuf + slash + 1, pbuf[slash + 1] == '\0'
                                                    ? 0
                                                    : strlen(pbuf + slash + 1));
            tlen += strlen(pbuf + slash + 1);
        } else {
            memcpy(tbuf, pbuf, strlen(pbuf));
            tlen = strlen(pbuf);
        }
        tbuf[tlen++] = '.';
        tbuf[tlen++] = 't';
        tbuf[tlen++] = 'm';
        tbuf[tlen++] = 'p';
        tbuf[tlen++] = '.';
        for (k = 0; k < sizeof(rnd); k++) {
            tbuf[tlen++] = HEX[rnd[k] >> 4];
            tbuf[tlen++] = HEX[rnd[k] & 0x0f];
        }
        tbuf[tlen] = '\0';
        fd = open(tbuf, O_WRONLY | O_CREAT | O_EXCL, 0600);
        if (fd >= 0) {
            break;
        }
        if (errno != EEXIST) {
            sp_diag_set(x->diag, SP_ERR_IO, x->line, x->col,
                        "atomic_write_file: creation temporaire echouee: %s",
                        strerror(errno));
            return false;
        }
    }
    if (fd < 0) {
        sp_diag_set(x->diag, SP_ERR_IO, x->line, x->col,
                    "atomic_write_file: nom temporaire unique introuvable");
        return false;
    }
    while (total < data->len) {
        ssize_t n = write(fd, data->bytes + total, data->len - total);

        if (n < 0) {
            if (errno == EINTR) {
                continue;
            }
            (void)close(fd);
            (void)unlink(tbuf);
            sp_diag_set(x->diag, SP_ERR_IO, x->line, x->col,
                        "atomic_write_file: ecriture echouee: %s",
                        strerror(errno));
            return false;
        }
        total += (size_t)n;
    }
    if (fsync(fd) != 0 || fchmod(fd, mode) != 0) {
        int saved = errno;

        (void)close(fd);
        (void)unlink(tbuf);
        sp_diag_set(x->diag, SP_ERR_IO, x->line, x->col,
                    "atomic_write_file: fsync/fchmod echoue: %s",
                    strerror(saved));
        return false;
    }
    if (close(fd) != 0) {
        int saved = errno;

        (void)unlink(tbuf);
        sp_diag_set(x->diag, SP_ERR_IO, x->line, x->col,
                    "atomic_write_file: close echoue: %s",
                    strerror(saved));
        return false;
    }
    fd = -1;
    if (lstat(pbuf, &st) == 0 && S_ISLNK(st.st_mode)) {
        (void)unlink(tbuf);
        sp_diag_set(x->diag, SP_ERR_IO, x->line, x->col,
                    "atomic_write_file: cible symlink refusee");
        return false;
    }
    if (rename(tbuf, pbuf) != 0) {
        int saved = errno;

        (void)unlink(tbuf);
        sp_diag_set(x->diag, SP_ERR_IO, x->line, x->col,
                    "atomic_write_file: rename echoue: %s",
                    strerror(saved));
        return false;
    }
    {
        int dfd = open(dbuf, O_RDONLY);

        if (dfd >= 0) {
            (void)fsync(dfd);
            (void)close(dfd);
        }
    }
    *x->out = sp_value_int((int64_t)total);
    return true;
}

/* mkdir(path[, mode]) -> bool : un seul niveau (parents existants
 * requis). true si cree, false si le repertoire existe deja. */
static bool fn_mkdir(SpBuiltinCtx *x)
{
    char pbuf[SP_FS_PATH_MAX];
    mode_t mode = 0;

    if (!fs_path_arg(x, 0, "mkdir", pbuf, sizeof(pbuf))) {
        return false;
    }
    if (!fs_mode_arg(x, 1, 493, "mkdir", &mode)) {
        return false;
    }
    if (mkdir(pbuf, mode) == 0) {
        *x->out = sp_value_bool(true);
        return true;
    }
    if (errno == EEXIST) {
        struct stat st;

        if (lstat(pbuf, &st) == 0 && S_ISDIR(st.st_mode)) {
            *x->out = sp_value_bool(false);
            return true;
        }
    }
    sp_diag_set(x->diag, SP_ERR_IO, x->line, x->col,
                "mkdir: echec: %s", strerror(errno));
    return false;
}

/* remove(path) -> bool : fichier, symlink ou repertoire vide seulement.
 * false si absent ou repertoire non vide ; SP_ERR_IO sinon. */
static bool fn_remove(SpBuiltinCtx *x)
{
    char pbuf[SP_FS_PATH_MAX];
    struct stat st;

    if (!fs_path_arg(x, 0, "remove", pbuf, sizeof(pbuf))) {
        return false;
    }
    if (lstat(pbuf, &st) != 0) {
        if (errno == ENOENT) {
            *x->out = sp_value_bool(false);
            return true;
        }
        sp_diag_set(x->diag, SP_ERR_IO, x->line, x->col,
                    "remove: lstat echoue: %s", strerror(errno));
        return false;
    }
    if (S_ISDIR(st.st_mode)) {
        if (rmdir(pbuf) == 0) {
            *x->out = sp_value_bool(true);
            return true;
        }
        if (errno == ENOTEMPTY || errno == EEXIST) {
            *x->out = sp_value_bool(false);
            return true;
        }
        sp_diag_set(x->diag, SP_ERR_IO, x->line, x->col,
                    "remove: rmdir echoue: %s", strerror(errno));
        return false;
    }
    if (unlink(pbuf) == 0) {
        *x->out = sp_value_bool(true);
        return true;
    }
    if (errno == ENOENT) {
        *x->out = sp_value_bool(false);
        return true;
    }
    sp_diag_set(x->diag, SP_ERR_IO, x->line, x->col,
                "remove: unlink echoue: %s", strerror(errno));
    return false;
}

/* rename(old, new) -> bool : meme systeme de fichiers ; refuse une
 * cible symlink ; false si la source est absente. */
static bool fn_rename(SpBuiltinCtx *x)
{
    char oldp[SP_FS_PATH_MAX];
    char newp[SP_FS_PATH_MAX];
    struct stat st;

    if (!fs_path_arg(x, 0, "rename", oldp, sizeof(oldp)) ||
        !fs_path_arg(x, 1, "rename", newp, sizeof(newp))) {
        return false;
    }
    if (lstat(newp, &st) == 0 && S_ISLNK(st.st_mode)) {
        sp_diag_set(x->diag, SP_ERR_IO, x->line, x->col,
                    "rename: cible symlink refusee");
        return false;
    }
    if (rename(oldp, newp) == 0) {
        *x->out = sp_value_bool(true);
        return true;
    }
    if (errno == ENOENT) {
        *x->out = sp_value_bool(false);
        return true;
    }
    sp_diag_set(x->diag, SP_ERR_IO, x->line, x->col,
                "rename: echec: %s", strerror(errno));
    return false;
}

/* realpath(path) -> String : chemin absolu resolvant symlinks et '..'.
 * SP_ERR_IO si le chemin n'existe pas / n'est pas resolvable. */
static bool fn_realpath(SpBuiltinCtx *x)
{
    char pbuf[SP_FS_PATH_MAX];
    char rbuf[PATH_MAX];
    SpString *out = NULL;
    size_t len;

    if (!fs_path_arg(x, 0, "realpath", pbuf, sizeof(pbuf))) {
        return false;
    }
    if (realpath(pbuf, rbuf) == NULL) {
        sp_diag_set(x->diag, SP_ERR_IO, x->line, x->col,
                    "realpath: echec: %s", strerror(errno));
        return false;
    }
    len = strlen(rbuf);
    if (!sp_string_from_bytes(x->arena, rbuf, len, &out)) {
        sp_diag_set(x->diag, SP_ERR_OUT_OF_MEMORY, x->line, x->col,
                    "budget d'arene epuise (realpath)");
        return false;
    }
    *x->out = sp_value_string(out);
    return true;
}

/* read_file_optional(path) -> String|nil : nil si absent (ENOENT). */
static bool fn_read_file_optional(SpBuiltinCtx *x)
{
    char pbuf[SP_FS_PATH_MAX];
    FILE *f;
    char *buf;
    size_t len = 0;
    size_t cap = 65536;
    SpString *out = NULL;

    if (!fs_path_arg(x, 0, "read_file_optional", pbuf, sizeof(pbuf))) {
        return false;
    }
    f = fopen(pbuf, "rb");
    if (f == NULL) {
        if (errno == ENOENT) {
            *x->out = sp_value_nil();
            return true;
        }
        sp_diag_set(x->diag, SP_ERR_IO, x->line, x->col,
                    "read_file_optional: ouverture echouee: %s",
                    strerror(errno));
        return false;
    }
    buf = sp_arena_alloc(x->arena, cap);
    if (buf == NULL) {
        (void)fclose(f);
        sp_diag_set(x->diag, SP_ERR_OUT_OF_MEMORY, x->line, x->col,
                    "budget d'arene epuise (read_file_optional)");
        return false;
    }
    for (;;) {
        size_t n;

        if (len + 1 >= cap) {
            char *nb;

            if (cap > SP_MAX_STRING_BYTES / 2) {
                (void)fclose(f);
                sp_diag_set(x->diag, SP_ERR_LIMIT, x->line, x->col,
                            "read_file_optional: fichier trop grand");
                return false;
            }
            cap *= 2;
            nb = sp_arena_alloc(x->arena, cap);
            if (nb == NULL) {
                (void)fclose(f);
                sp_diag_set(x->diag, SP_ERR_OUT_OF_MEMORY, x->line, x->col,
                            "budget d'arene epuise (read_file_optional)");
                return false;
            }
            memcpy(nb, buf, len);
            buf = nb;
        }
        n = fread(buf + len, 1, cap - len - 1, f);
        len += n;
        if (n == 0) {
            break;
        }
    }
    (void)fclose(f);
    if (!sp_string_from_bytes(x->arena, buf, len, &out)) {
        sp_diag_set(x->diag, SP_ERR_OUT_OF_MEMORY, x->line, x->col,
                    "budget d'arene epuise (read_file_optional)");
        return false;
    }
    *x->out = sp_value_string(out);
    return true;
}

/* ---------------------------------------------------------------- */
/* M1 Stück — lecteur HTTP/1.x (D3 / S1.1) :                         */
/* http_read_request(fd, max_head, max_body, timeout_ms) -> Hash     */
/* ---------------------------------------------------------------- */

#define SP_HTTP_MAX_HEAD_CAP ((size_t)1024 * 1024)
#define SP_HTTP_TIMEOUT_MAX ((int64_t)3600000)

typedef struct SpHttpReader {
    SpBuiltinCtx *x;
    int fd;
    int tls;
    int64_t deadline;
} SpHttpReader;

typedef struct SpHttpErr {
    const char *error;
    int64_t status;
    const char *detail;
} SpHttpErr;

static int64_t http_now_ms(void)
{
    struct timespec ts;

    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0) {
        return -1;
    }
    return (int64_t)ts.tv_sec * 1000 + (int64_t)(ts.tv_nsec / 1000000);
}

/* 1 = lisible, 0 = timeout, -1 = erreur. */
static int http_wait_readable(SpHttpReader *r)
{
    struct pollfd pfd;

    if (r->tls && sp_tls_pending(r->fd) > 0) {
        return 1;
    }
    pfd.fd = r->fd;
    pfd.events = POLLIN;
    pfd.revents = 0;
    for (;;) {
        int64_t now = http_now_ms();
        int64_t rem;
        int pr;

        if (now < 0) {
            return -1;
        }
        rem = r->deadline - now;
        if (rem < 0) {
            rem = 0;
        }
        pr = poll(&pfd, 1, (int)rem);
        if (pr > 0) {
            if ((pfd.revents & (POLLIN | POLLHUP | POLLERR | POLLNVAL)) != 0) {
                return 1;
            }
            continue;
        }
        if (pr == 0) {
            now = http_now_ms();
            if (now < 0 || now >= r->deadline) {
                return 0;
            }
            continue;
        }
        if (errno == EINTR) {
            now = http_now_ms();
            if (now < 0 || now >= r->deadline) {
                return 0;
            }
            continue;
        }
        return -1;
    }
}

/* 1 = octet lu, 0 = EOF, -2 = timeout, -1 = erreur. */
static int http_read_byte(SpHttpReader *r, unsigned char *out)
{
    for (;;) {
        int w = http_wait_readable(r);
        ssize_t n;

        if (w == 0) {
            return -2;
        }
        if (w < 0) {
            return -1;
        }
        if (r->tls) {
            n = sp_tls_read(r->fd, out, 1);
        } else {
            n = read(r->fd, out, 1);
        }
        if (n == 1) {
            return 1;
        }
        if (n == 0) {
            return 0;
        }
        if (errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK) {
            continue;
        }
        if (errno == ECONNRESET || errno == EPIPE) {
            return 0;
        }
        return -1;
    }
}

/* >0 octets lus, 0 = EOF, -2 = timeout, -1 = erreur. */
static ssize_t http_read_chunk(SpHttpReader *r, void *buf, size_t want)
{
    for (;;) {
        int w = http_wait_readable(r);
        ssize_t n;

        if (w == 0) {
            return -2;
        }
        if (w < 0) {
            return -1;
        }
        if (r->tls) {
            n = sp_tls_read(r->fd, buf, want);
        } else {
            n = read(r->fd, buf, want);
        }
        if (n > 0) {
            return n;
        }
        if (n == 0) {
            return 0;
        }
        if (errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK) {
            continue;
        }
        if (errno == ECONNRESET || errno == EPIPE) {
            return 0;
        }
        return -1;
    }
}

static bool http_hash_put(SpArena *a, SpHash *h, const char *key,
                          SpValue v)
{
    SpString *ks = NULL;

    if (!sp_string_from_bytes(a, key, strlen(key), &ks)) {
        return false;
    }
    return sp_hash_set(a, h, ks, v);
}

static bool http_result_error(SpBuiltinCtx *x, const SpHttpErr *e,
                              SpValue *out)
{
    SpHash *h = sp_hash_new(x->arena);
    SpString *es = NULL;
    SpString *ds = NULL;

    if (h == NULL ||
        !http_hash_put(x->arena, h, "ok", sp_value_bool(false)) ||
        !http_hash_put(x->arena, h, "status", sp_value_int(e->status)) ||
        !sp_string_from_bytes(x->arena, e->error, strlen(e->error), &es) ||
        !sp_string_from_bytes(x->arena, e->detail, strlen(e->detail), &ds) ||
        !http_hash_put(x->arena, h, "error", sp_value_string(es)) ||
        !http_hash_put(x->arena, h, "detail", sp_value_string(ds))) {
        sp_diag_set(x->diag, SP_ERR_OUT_OF_MEMORY, x->line, x->col,
                    "budget d'arene epuise (http_read_request)");
        return false;
    }
    *out = sp_value_hash(h);
    return true;
}

static bool http_is_tchar(unsigned char c)
{
    if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
        (c >= '0' && c <= '9')) {
        return true;
    }
    switch (c) {
    case '!': case '#': case '$': case '%': case '&': case '\'':
    case '*': case '+': case '-': case '.': case '^': case '_':
    case '`': case '|': case '~':
        return true;
    default:
        return false;
    }
}

/* cherche CRLF a partir de *pos dans buf[0..len) */
static bool http_next_line(const char *buf, size_t len, size_t *pos,
                           size_t *start, size_t *line_len)
{
    size_t i = *pos;

    while (i + 1 < len) {
        if (buf[i] == '\r' && buf[i + 1] == '\n') {
            *start = *pos;
            *line_len = i - *pos;
            *pos = i + 2;
            return true;
        }
        i++;
    }
    return false;
}

static bool http_ci_has_token(const SpString *s, const char *token)
{
    size_t tlen = strlen(token);
    size_t i = 0;

    while (i < s->len) {
        size_t a;
        size_t b;
        size_t k;

        while (i < s->len && (s->bytes[i] == ' ' ||
                              s->bytes[i] == '\t' ||
                              s->bytes[i] == ',')) {
            i++;
        }
        a = i;
        while (i < s->len && s->bytes[i] != ',') {
            i++;
        }
        b = i;
        while (b > a && (s->bytes[b - 1] == ' ' ||
                         s->bytes[b - 1] == '\t')) {
            b--;
        }
        if (b - a == tlen) {
            bool same = true;

            for (k = 0; k < tlen; k++) {
                unsigned char c = (unsigned char)s->bytes[a + k];

                if (c >= 'A' && c <= 'Z') {
                    c = (unsigned char)(c + 32);
                }
                if (c != (unsigned char)token[k]) {
                    same = false;
                    break;
                }
            }
            if (same) {
                return true;
            }
        }
        if (i < s->len && s->bytes[i] == ',') {
            i++;
        }
    }
    return false;
}

static bool fn_http_read_request(SpBuiltinCtx *x)
{
    int cfd;
    int64_t max_head_i = 0;
    int64_t max_body_i = 0;
    int64_t timeout_i = 0;
    size_t max_head;
    size_t max_body;
    SpHttpReader rd;
    SpHttpErr err;
    char *headbuf;
    size_t head_len = 0;
    bool header_done = false;
    size_t pos = 0;
    size_t lstart = 0;
    size_t llen = 0;
    unsigned char ch = 0;
    int rb;
    SpHash *headers = NULL;
    SpString *method_s = NULL;
    SpString *target_s = NULL;
    SpString *path_s = NULL;
    SpString *query_s = NULL;
    SpString *version_s = NULL;
    SpString *body_s = NULL;
    bool cl_seen = false;
    int64_t cl_val = 0;
    bool te_present = false;
    bool expect_present = false;
    char *bodybuf = NULL;

    if (!fd_arg(x, 0, &cfd)) {
        return false;
    }
    if (!sp_value_as_int(x->args[1], &max_head_i) || max_head_i < 1 ||
        (size_t)max_head_i > SP_HTTP_MAX_HEAD_CAP) {
        sp_diag_set(x->diag, SP_ERR_TYPE, x->line, x->col,
                    "http_read_request: max_head attendu entier 1..%zu",
                    SP_HTTP_MAX_HEAD_CAP);
        return false;
    }
    if (!sp_value_as_int(x->args[2], &max_body_i) || max_body_i < 0 ||
        (size_t)max_body_i > SP_MAX_STRING_BYTES) {
        sp_diag_set(x->diag, SP_ERR_TYPE, x->line, x->col,
                    "http_read_request: max_body attendu entier 0..%zu",
                    SP_MAX_STRING_BYTES);
        return false;
    }
    if (!sp_value_as_int(x->args[3], &timeout_i) || timeout_i < 0 ||
        timeout_i > SP_HTTP_TIMEOUT_MAX) {
        sp_diag_set(x->diag, SP_ERR_TYPE, x->line, x->col,
                    "http_read_request: timeout_ms attendu entier 0..%lld",
                    (long long)SP_HTTP_TIMEOUT_MAX);
        return false;
    }
    max_head = (size_t)max_head_i;
    max_body = (size_t)max_body_i;
    rd.x = x;
    rd.fd = cfd;
    rd.tls = sp_tls_is_active(cfd);
    {
        int64_t now = http_now_ms();

        if (now < 0) {
            err.error = "io_error";
            err.status = 0;
            err.detail = "horloge monotone indisponible";
            return http_result_error(x, &err, x->out);
        }
        rd.deadline = now + timeout_i;
    }
    headbuf = sp_arena_alloc(x->arena, max_head);
    if (headbuf == NULL) {
        sp_diag_set(x->diag, SP_ERR_OUT_OF_MEMORY, x->line, x->col,
                    "budget d'arene epuise (http_read_request)");
        return false;
    }
    while (!header_done) {
        if (head_len >= max_head) {
            err.error = "too_large";
            err.status = 431;
            err.detail = "en-tetes trop volumineux";
            return http_result_error(x, &err, x->out);
        }
        rb = http_read_byte(&rd, &ch);
        if (rb == -2) {
            err.error = "timeout";
            err.status = 408;
            err.detail = "delai de lecture depasse";
            return http_result_error(x, &err, x->out);
        }
        if (rb == 0) {
            if (head_len == 0) {
                err.error = "eof";
                err.status = 0;
                err.detail = "connexion fermee avant requete";
            } else {
                err.error = "eof";
                err.status = 400;
                err.detail = "EOF avant la fin des en-tetes";
            }
            return http_result_error(x, &err, x->out);
        }
        if (rb < 0) {
            err.error = "io_error";
            err.status = 0;
            err.detail = "lecture socket echouee";
            return http_result_error(x, &err, x->out);
        }
        headbuf[head_len++] = (char)ch;
        if (head_len >= 4 &&
            memcmp(headbuf + head_len - 4, "\r\n\r\n", 4) == 0) {
            header_done = true;
        }
    }
    headers = sp_hash_new(x->arena);
    if (headers == NULL) {
        sp_diag_set(x->diag, SP_ERR_OUT_OF_MEMORY, x->line, x->col,
                    "budget d'arene epuise (http_read_request)");
        return false;
    }
    /* Ligne de requete */
    if (!http_next_line(headbuf, head_len, &pos, &lstart, &llen) ||
        llen == 0) {
        err.error = "bad_request";
        err.status = 400;
        err.detail = "ligne de requete absente";
        return http_result_error(x, &err, x->out);
    }
    {
        const char *line = headbuf + lstart;
        size_t sp1 = 0;
        size_t sp2 = 0;
        size_t i;
        bool found1 = false;
        bool found2 = false;

        for (i = 0; i < llen; i++) {
            unsigned char c = (unsigned char)line[i];

            if (c < 0x20 || c == 0x7f) {
                err.error = "bad_request";
                err.status = 400;
                err.detail = "controle dans la ligne de requete";
                return http_result_error(x, &err, x->out);
            }
            if (c == ' ' && !found1) {
                sp1 = i;
                found1 = true;
            } else if (c == ' ' && !found2) {
                sp2 = i;
                found2 = true;
            } else if (c == ' ' && found2) {
                err.error = "bad_request";
                err.status = 400;
                err.detail = "trop d'espaces dans la ligne de requete";
                return http_result_error(x, &err, x->out);
            }
        }
        if (!found1 || !found2 || sp1 == 0 || sp2 == sp1 + 1 ||
            sp2 + 1 >= llen) {
            err.error = "bad_request";
            err.status = 400;
            err.detail = "ligne de requete mal formee";
            return http_result_error(x, &err, x->out);
        }
        for (i = 0; i < sp1; i++) {
            if (!http_is_tchar((unsigned char)line[i])) {
                err.error = "bad_request";
                err.status = 400;
                err.detail = "methode invalide";
                return http_result_error(x, &err, x->out);
            }
        }
        if (line[sp1 + 1] != '/') {
            err.error = "bad_request";
            err.status = 400;
            err.detail = "cible de requete non origin-form";
            return http_result_error(x, &err, x->out);
        }
        if (!((llen - sp2 - 1) == 8 &&
              memcmp(line + sp2 + 1, "HTTP/1.1", 8) == 0) &&
            !((llen - sp2 - 1) == 8 &&
              memcmp(line + sp2 + 1, "HTTP/1.0", 8) == 0)) {
            err.error = "bad_request";
            err.status = 400;
            err.detail = "version HTTP non supportee";
            return http_result_error(x, &err, x->out);
        }
        if (!sp_string_from_bytes(x->arena, line, sp1, &method_s) ||
            !sp_string_from_bytes(x->arena, line + sp1 + 1, sp2 - sp1 - 1,
                                  &target_s) ||
            !sp_string_from_bytes(x->arena, line + sp2 + 1, llen - sp2 - 1,
                                  &version_s)) {
            sp_diag_set(x->diag, SP_ERR_OUT_OF_MEMORY, x->line, x->col,
                        "budget d'arene epuise (http_read_request)");
            return false;
        }
        {
            const char *tgt = line + sp1 + 1;
            size_t tlen = sp2 - sp1 - 1;
            size_t q = tlen;

            for (i = 0; i < tlen; i++) {
                if (tgt[i] == '?') {
                    q = i;
                    break;
                }
            }
            if (!sp_string_from_bytes(x->arena, tgt, q, &path_s) ||
                !sp_string_from_bytes(x->arena, tgt + q + (q < tlen ? 1 : 0),
                                      q < tlen ? tlen - q - 1 : 0,
                                      &query_s)) {
                sp_diag_set(x->diag, SP_ERR_OUT_OF_MEMORY, x->line, x->col,
                            "budget d'arene epuise (http_read_request)");
                return false;
            }
        }
    }
    /* En-tetes */
    for (;;) {
        const char *line;
        size_t colon = 0;
        bool have_colon = false;
        size_t name_len;
        size_t vstart;
        size_t vend;
        size_t i;
        char namebuf[256];
        SpString *val_s = NULL;

        if (!http_next_line(headbuf, head_len, &pos, &lstart, &llen)) {
            err.error = "bad_request";
            err.status = 400;
            err.detail = "en-tete non termine";
            return http_result_error(x, &err, x->out);
        }
        if (llen == 0) {
            break;
        }
        line = headbuf + lstart;
        if (line[0] == ' ' || line[0] == '\t') {
            err.error = "bad_request";
            err.status = 400;
            err.detail = "obs-fold refuse";
            return http_result_error(x, &err, x->out);
        }
        for (i = 0; i < llen; i++) {
            unsigned char c = (unsigned char)line[i];

            if (c == ':') {
                colon = i;
                have_colon = true;
                break;
            }
        }
        if (!have_colon || colon == 0) {
            err.error = "bad_request";
            err.status = 400;
            err.detail = "en-tete sans nom ou sans ':'";
            return http_result_error(x, &err, x->out);
        }
        if (colon > sizeof(namebuf) - 1) {
            err.error = "bad_request";
            err.status = 400;
            err.detail = "nom d'en-tete trop long";
            return http_result_error(x, &err, x->out);
        }
        for (i = 0; i < colon; i++) {
            unsigned char c = (unsigned char)line[i];

            if (!http_is_tchar(c)) {
                err.error = "bad_request";
                err.status = 400;
                err.detail = "nom d'en-tete invalide";
                return http_result_error(x, &err, x->out);
            }
            if (c >= 'A' && c <= 'Z') {
                c = (unsigned char)(c + 32);
            }
            namebuf[i] = (char)c;
        }
        namebuf[colon] = '\0';
        name_len = colon;
        vstart = colon + 1;
        vend = llen;
        while (vstart < vend &&
               (line[vstart] == ' ' || line[vstart] == '\t')) {
            vstart++;
        }
        while (vend > vstart &&
               (line[vend - 1] == ' ' || line[vend - 1] == '\t')) {
            vend--;
        }
        for (i = vstart; i < vend; i++) {
            unsigned char c = (unsigned char)line[i];

            if ((c < 0x20 && c != '\t') || c == 0x7f) {
                err.error = "bad_request";
                err.status = 400;
                err.detail = "valeur d'en-tete invalide";
                return http_result_error(x, &err, x->out);
            }
        }
        if (!sp_string_from_bytes(x->arena, line + vstart, vend - vstart,
                                  &val_s)) {
            sp_diag_set(x->diag, SP_ERR_OUT_OF_MEMORY, x->line, x->col,
                        "budget d'arene epuise (http_read_request)");
            return false;
        }
        {
            SpString *ks = NULL;

            if (!sp_string_from_bytes(x->arena, namebuf, name_len, &ks) ||
                !sp_hash_set(x->arena, headers, ks,
                             sp_value_string(val_s))) {
                sp_diag_set(x->diag, SP_ERR_OUT_OF_MEMORY, x->line, x->col,
                            "budget d'arene epuise (http_read_request)");
                return false;
            }
        }
        if (strcmp(namebuf, "content-length") == 0) {
            uint64_t acc = 0;
            bool ok_digits = val_s->len > 0;

            for (i = 0; i < val_s->len; i++) {
                unsigned char c = (unsigned char)val_s->bytes[i];

                if (c < '0' || c > '9') {
                    ok_digits = false;
                    break;
                }
                {
                    uint64_t d = (uint64_t)(c - '0');

                    if (acc > ((uint64_t)INT64_MAX - d) / 10u) {
                        ok_digits = false;
                        break;
                    }
                    acc = acc * 10u + d;
                }
            }
            if (!ok_digits) {
                err.error = "bad_request";
                err.status = 400;
                err.detail = "Content-Length invalide";
                return http_result_error(x, &err, x->out);
            }
            if (cl_seen && cl_val != (int64_t)acc) {
                err.error = "bad_request";
                err.status = 400;
                err.detail = "Content-Length conflictuel";
                return http_result_error(x, &err, x->out);
            }
            cl_seen = true;
            cl_val = (int64_t)acc;
        } else if (strcmp(namebuf, "transfer-encoding") == 0) {
            te_present = true;
        } else if (strcmp(namebuf, "expect") == 0) {
            expect_present = true;
        }
    }
    if (te_present) {
        err.error = "unsupported";
        err.status = 501;
        err.detail = "Transfer-Encoding non supporte";
        return http_result_error(x, &err, x->out);
    }
    if (expect_present) {
        err.error = "expectation_failed";
        err.status = 417;
        err.detail = "Expect non supporte";
        return http_result_error(x, &err, x->out);
    }
    if (cl_seen && (uint64_t)cl_val > (uint64_t)max_body) {
        err.error = "too_large";
        err.status = 413;
        err.detail = "corps trop volumineux";
        return http_result_error(x, &err, x->out);
    }
    if (cl_seen && cl_val > 0) {
        size_t total = 0;

        bodybuf = sp_arena_alloc(x->arena, (size_t)cl_val);
        if (bodybuf == NULL) {
            sp_diag_set(x->diag, SP_ERR_OUT_OF_MEMORY, x->line, x->col,
                        "budget d'arene epuise (http_read_request)");
            return false;
        }
        while (total < (size_t)cl_val) {
            size_t want = (size_t)cl_val - total;
            ssize_t n;

            if (want > 8192) {
                want = 8192;
            }
            n = http_read_chunk(&rd, bodybuf + total, want);
            if (n == -2) {
                err.error = "timeout";
                err.status = 408;
                err.detail = "delai de lecture du corps depasse";
                return http_result_error(x, &err, x->out);
            }
            if (n == -1) {
                err.error = "io_error";
                err.status = 0;
                err.detail = "lecture socket echouee";
                return http_result_error(x, &err, x->out);
            }
            if (n == 0) {
                err.error = "eof";
                err.status = 400;
                err.detail = "EOF avant la fin du corps";
                return http_result_error(x, &err, x->out);
            }
            total += (size_t)n;
        }
        if (!sp_string_from_bytes(x->arena, bodybuf, (size_t)cl_val,
                                  &body_s)) {
            sp_diag_set(x->diag, SP_ERR_OUT_OF_MEMORY, x->line, x->col,
                        "budget d'arene epuise (http_read_request)");
            return false;
        }
    } else {
        if (!sp_string_from_bytes(x->arena, "", 0, &body_s)) {
            sp_diag_set(x->diag, SP_ERR_OUT_OF_MEMORY, x->line, x->col,
                        "budget d'arene epuise (http_read_request)");
            return false;
        }
    }
    {
        bool keep_alive = false;
        SpValue connv;
        SpString *conn_key = NULL;
        bool have_conn = false;

        if (sp_string_from_bytes(x->arena, "connection", 10, &conn_key) &&
            sp_hash_get(headers, conn_key, &connv) &&
            connv.tag == SP_VAL_STRING && connv.as.string != NULL) {
            have_conn = true;
        }
        if (version_s->len == 8 &&
            memcmp(version_s->bytes, "HTTP/1.1", 8) == 0) {
            keep_alive = !(have_conn &&
                           http_ci_has_token(connv.as.string, "close"));
        } else {
            keep_alive = have_conn &&
                         http_ci_has_token(connv.as.string, "keep-alive");
        }
        {
            SpHash *h = sp_hash_new(x->arena);

            if (h == NULL ||
                !http_hash_put(x->arena, h, "ok", sp_value_bool(true)) ||
                !http_hash_put(x->arena, h, "method",
                               sp_value_string(method_s)) ||
                !http_hash_put(x->arena, h, "target",
                               sp_value_string(target_s)) ||
                !http_hash_put(x->arena, h, "path",
                               sp_value_string(path_s)) ||
                !http_hash_put(x->arena, h, "query",
                               sp_value_string(query_s)) ||
                !http_hash_put(x->arena, h, "version",
                               sp_value_string(version_s)) ||
                !http_hash_put(x->arena, h, "headers",
                               sp_value_hash(headers)) ||
                !http_hash_put(x->arena, h, "body",
                               sp_value_string(body_s)) ||
                !http_hash_put(x->arena, h, "keep_alive",
                               sp_value_bool(keep_alive))) {
                sp_diag_set(x->diag, SP_ERR_OUT_OF_MEMORY, x->line, x->col,
                            "budget d'arene epuise (http_read_request)");
                return false;
            }
            *x->out = sp_value_hash(h);
        }
    }
    return true;
}

/* ---------------------------------------------------------------- */
/* M1 Stück — client HTTP/1.1 (D9 W1 / S1.6) :                       */
/* http_request(method, url, headers, body, timeout_ms) -> Hash      */
/* ---------------------------------------------------------------- */

#define SP_HTTPC_MAX_HEAD ((size_t)65536)
#define SP_HTTPC_MAX_BODY ((size_t)16 * 1024 * 1024)
#define SP_HTTPC_MAX_URL ((size_t)8192)

typedef struct SpHttpClient {
    int fd;
    int tls;
    int64_t deadline;
} SpHttpClient;

/* 1 = pret, 0 = timeout, -1 = erreur. */
static int httpc_wait(SpHttpClient *c, short events)
{
    struct pollfd pfd;

    pfd.fd = c->fd;
    pfd.events = events;
    pfd.revents = 0;
    for (;;) {
        int64_t now = http_now_ms();
        int64_t rem;
        int pr;

        if (now < 0) {
            return -1;
        }
        rem = c->deadline - now;
        if (rem < 0) {
            rem = 0;
        }
        pr = poll(&pfd, 1, (int)rem);
        if (pr > 0) {
            if ((pfd.revents & (events | POLLHUP | POLLERR | POLLNVAL)) != 0) {
                return 1;
            }
            continue;
        }
        if (pr == 0) {
            now = http_now_ms();
            if (now < 0 || now >= c->deadline) {
                return 0;
            }
            continue;
        }
        if (errno == EINTR) {
            now = http_now_ms();
            if (now < 0 || now >= c->deadline) {
                return 0;
            }
            continue;
        }
        return -1;
    }
}

/* 1 = octet lu, 0 = EOF, -2 = timeout, -1 = io. */
static int httpc_read_byte(SpHttpClient *c, unsigned char *out)
{
    for (;;) {
        int w = httpc_wait(c, POLLIN);
        ssize_t n;

        if (w == 0) {
            return -2;
        }
        if (w < 0) {
            return -1;
        }
        if (c->tls) {
            n = sp_tls_read(c->fd, out, 1);
        } else {
            n = read(c->fd, out, 1);
        }
        if (n == 1) {
            return 1;
        }
        if (n == 0) {
            return 0;
        }
        if (errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK) {
            continue;
        }
        if (errno == ECONNRESET || errno == EPIPE) {
            return 0;
        }
        return -1;
    }
}

/* >0 octets lus, 0 = EOF, -2 = timeout, -1 = io. */
static ssize_t httpc_read_chunk(SpHttpClient *c, void *buf, size_t want)
{
    for (;;) {
        int w = httpc_wait(c, POLLIN);
        ssize_t n;

        if (w == 0) {
            return -2;
        }
        if (w < 0) {
            return -1;
        }
        if (c->tls) {
            n = sp_tls_read(c->fd, buf, want);
        } else {
            n = read(c->fd, buf, want);
        }
        if (n > 0) {
            return n;
        }
        if (n == 0) {
            return 0;
        }
        if (errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK) {
            continue;
        }
        if (errno == ECONNRESET || errno == EPIPE) {
            return 0;
        }
        return -1;
    }
}

/* 1 = ok, -2 = timeout, -1 = io. */
static int httpc_write_all(SpHttpClient *c, const char *bytes, size_t len)
{
    size_t off = 0;

    while (off < len) {
        ssize_t n;
        int w;

        w = httpc_wait(c, POLLOUT);
        if (w == 0) {
            return -2;
        }
        if (w < 0) {
            return -1;
        }
        if (c->tls) {
            n = sp_tls_write(c->fd, bytes + off, len - off);
        } else {
            n = write(c->fd, bytes + off, len - off);
        }
        if (n > 0) {
            off += (size_t)n;
            continue;
        }
        if (n < 0 && (errno == EINTR || errno == EAGAIN ||
                      errno == EWOULDBLOCK)) {
            continue;
        }
        return -1;
    }
    return 1;
}

/* Lit jusqu'a CRLFCRLF ; 1 ok, 0 EOF avant tout, 2 EOF partiel,
 * -2 timeout, -1 io, -3 trop grand. */
static int httpc_read_head(SpHttpClient *c, char *buf, size_t cap,
                           size_t *out_len)
{
    size_t len = 0;

    while (len < cap) {
        unsigned char ch = 0;
        int rb = httpc_read_byte(c, &ch);

        if (rb == -2) {
            return -2;
        }
        if (rb == 0) {
            return len == 0 ? 0 : 2;
        }
        if (rb < 0) {
            return -1;
        }
        buf[len++] = (char)ch;
        if (len >= 4 && memcmp(buf + len - 4, "\r\n\r\n", 4) == 0) {
            *out_len = len;
            return 1;
        }
    }
    return -3;
}

/* 1 = ok, 0 = EOF, -2 = timeout, -1 = io. */
static int httpc_read_exact(SpHttpClient *c, char *buf, size_t n)
{
    size_t off = 0;

    while (off < n) {
        ssize_t r = httpc_read_chunk(c, buf + off, n - off);

        if (r == -2) {
            return -2;
        }
        if (r < 0) {
            return -1;
        }
        if (r == 0) {
            return 0;
        }
        off += (size_t)r;
    }
    return 1;
}

static void httpc_set_nonblock(int fd)
{
    int flags = fcntl(fd, F_GETFL, 0);

    if (flags >= 0) {
        (void)fcntl(fd, F_SETFL, flags | O_NONBLOCK);
    }
}

static void httpc_set_block(int fd)
{
    int flags = fcntl(fd, F_GETFL, 0);

    if (flags >= 0) {
        (void)fcntl(fd, F_SETFL, flags & ~O_NONBLOCK);
    }
}

static bool httpc_is_token_ci(const SpString *s, const char *lower)
{
    size_t n = strlen(lower);
    size_t i;

    if (s->len != n) {
        return false;
    }
    for (i = 0; i < n; i++) {
        unsigned char c = (unsigned char)s->bytes[i];

        if (c >= 'A' && c <= 'Z') {
            c = (unsigned char)(c + 32);
        }
        if (c != (unsigned char)lower[i]) {
            return false;
        }
    }
    return true;
}

/* Resultat erreur sans statut HTTP (ou avec statut si deja recu). */
static bool httpc_fail_result(SpBuiltinCtx *x, const char *error,
                              int64_t status, const char *detail,
                              SpValue *out)
{
    SpHttpErr e;

    e.error = error;
    e.status = status;
    e.detail = detail;
    return http_result_error(x, &e, out);
}

/* Connexion TCP avec echeance ; renvoie fd dans *out_fd. En cas d'echec
 * remplit err et renvoie false. */
static bool httpc_connect(const char *host, int64_t port, SpHttpClient *c,
                          SpHttpErr *err, char *detail_buf, size_t dbcap)
{
    char pbuf[16];
    struct addrinfo hints;
    struct addrinfo *res = NULL;
    struct addrinfo *ai;
    int fd = -1;
    int saved_errno = 0;

    (void)snprintf(pbuf, sizeof(pbuf), "%lld", (long long)port);
    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    if (getaddrinfo(host, pbuf, &hints, &res) != 0) {
        err->error = "resolve";
        err->status = 0;
        err->detail = "resolution DNS echouee";
        return false;
    }
    for (ai = res; ai != NULL; ai = ai->ai_next) {
        int rc;
        int flags;

        fd = socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
        if (fd < 0) {
            continue;
        }
        flags = fcntl(fd, F_GETFL, 0);
        if (flags < 0) {
            (void)close(fd);
            fd = -1;
            continue;
        }
        (void)fcntl(fd, F_SETFL, flags | O_NONBLOCK);
        rc = connect(fd, ai->ai_addr, ai->ai_addrlen);
        if (rc != 0 && errno == EINPROGRESS) {
            int w;
            int soerr = 0;
            socklen_t slen = (socklen_t)sizeof(soerr);

            c->fd = fd;
            w = httpc_wait(c, POLLOUT);
            if (w == 0) {
                (void)close(fd);
                freeaddrinfo(res);
                err->error = "timeout";
                err->status = 0;
                err->detail = "delai de connexion depasse";
                return false;
            }
            if (w > 0 &&
                getsockopt(fd, SOL_SOCKET, SO_ERROR, &soerr, &slen) == 0 &&
                soerr == 0) {
                rc = 0;
            } else {
                saved_errno = soerr != 0 ? soerr : errno;
                rc = -1;
            }
        } else if (rc != 0) {
            saved_errno = errno;
        }
        if (rc == 0) {
            break;
        }
        (void)close(fd);
        fd = -1;
    }
    freeaddrinfo(res);
    if (fd < 0) {
        err->error = "connect";
        err->status = 0;
        (void)snprintf(detail_buf, dbcap, "connexion echouee: %s",
                       strerror(saved_errno != 0 ? saved_errno : ECONNREFUSED));
        err->detail = detail_buf;
        return false;
    }
    (void)fcntl(fd, F_SETFL, fcntl(fd, F_GETFL, 0) & ~O_NONBLOCK);
    c->fd = fd;
    return true;
}

static bool fn_http_request(SpBuiltinCtx *x)
{
    SpString *method = NULL;
    SpString *url = NULL;
    SpString *body = NULL;
    SpHash *hdrs_in = NULL;
    int64_t timeout_i = 0;
    SpHttpClient c;
    SpHttpErr err;
    char dbuf[256];
    bool https = false;
    char host[256];
    size_t host_len = 0;
    int64_t port = 80;
    bool explicit_port = false;
    char target[SP_HTTPC_MAX_URL + 2];
    size_t target_len = 0;
    char *headbuf;
    size_t head_len = 0;
    int status = 0;
    SpHash *rhdrs = NULL;
    bool cl_seen = false;
    int64_t cl_val = 0;
    bool te_present = false;
    SpString *te_val = NULL;
    bool te_chunked = false;
    bool is_head = false;
    char *bodybuf = NULL;
    size_t body_len = 0;
    size_t body_cap = 0;
    SpString *body_s = NULL;
    SpString *req = NULL;
    int wr;
    int64_t now;

    if (!sp_value_as_string(x->args[0], &method) || method == NULL ||
        method->len == 0) {
        sp_diag_set(x->diag, SP_ERR_TYPE, x->line, x->col,
                    "http_request attend method String non vide");
        return false;
    }
    if (!sp_value_as_string(x->args[1], &url) || url == NULL) {
        sp_diag_set(x->diag, SP_ERR_TYPE, x->line, x->col,
                    "http_request attend url String");
        return false;
    }
    if (x->args[2].tag != SP_VAL_NIL) {
        if (x->args[2].tag != SP_VAL_HASH || x->args[2].as.hash == NULL) {
            sp_diag_set(x->diag, SP_ERR_TYPE, x->line, x->col,
                        "http_request attend headers Hash ou nil");
            return false;
        }
        hdrs_in = x->args[2].as.hash;
    }
    if (!sp_value_as_string(x->args[3], &body) || body == NULL) {
        sp_diag_set(x->diag, SP_ERR_TYPE, x->line, x->col,
                    "http_request attend body String");
        return false;
    }
    if (!sp_value_as_int(x->args[4], &timeout_i) || timeout_i < 0 ||
        timeout_i > SP_HTTP_TIMEOUT_MAX) {
        sp_diag_set(x->diag, SP_ERR_TYPE, x->line, x->col,
                    "http_request attend timeout_ms entier 0..%lld",
                    (long long)SP_HTTP_TIMEOUT_MAX);
        return false;
    }
    if (body->len > SP_HTTPC_MAX_BODY) {
        return httpc_fail_result(x, "too_large", 0,
                                 "corps de requete trop grand", x->out);
    }
    /* Méthode token */
    {
        size_t i;

        for (i = 0; i < method->len; i++) {
            if (!http_is_tchar((unsigned char)method->bytes[i])) {
                return httpc_fail_result(x, "bad_method", 0,
                                         "methode invalide", x->out);
            }
        }
    }
    is_head = httpc_is_token_ci(method, "head");
    /* URL */
    if (url->len == 0 || url->len > SP_HTTPC_MAX_URL) {
        return httpc_fail_result(x, "bad_url", 0, "URL invalide", x->out);
    }
    {
        const char *u = url->bytes;
        size_t ulen = url->len;
        size_t p = 0;
        size_t astart;
        size_t aend;
        size_t end;
        size_t i;

        if (ulen >= 7 && memcmp(u, "http://", 7) == 0) {
            https = false;
            p = 7;
            port = 80;
        } else if (ulen >= 8 && memcmp(u, "https://", 8) == 0) {
            https = true;
            p = 8;
            port = 443;
        } else {
            return httpc_fail_result(x, "bad_url", 0,
                                     "schema http/https attendu", x->out);
        }
        astart = p;
        while (p < ulen && u[p] != '/' && u[p] != '?' && u[p] != '#') {
            p++;
        }
        aend = p;
        if (aend == astart) {
            return httpc_fail_result(x, "bad_url", 0, "hote absent", x->out);
        }
        for (i = astart; i < aend; i++) {
            unsigned char ch = (unsigned char)u[i];

            if (ch <= 0x20 || ch == 0x7f || ch == '@' || ch == '[' ||
                ch == ']') {
                return httpc_fail_result(x, "bad_url", 0,
                                         "hote ou userinfo invalide", x->out);
            }
        }
        {
            size_t colon = aend;

            for (i = astart; i < aend; i++) {
                if (u[i] == ':') {
                    colon = i;
                    break;
                }
            }
            host_len = colon - astart;
            if (host_len == 0 || host_len >= sizeof(host)) {
                return httpc_fail_result(x, "bad_url", 0,
                                         "hote invalide", x->out);
            }
            memcpy(host, u + astart, host_len);
            host[host_len] = '\0';
            if (colon < aend) {
                int64_t pv = 0;
                size_t k;

                if (aend - colon - 1 == 0 || aend - colon - 1 > 5) {
                    return httpc_fail_result(x, "bad_url", 0,
                                             "port invalide", x->out);
                }
                for (k = colon + 1; k < aend; k++) {
                    if (u[k] < '0' || u[k] > '9') {
                        return httpc_fail_result(x, "bad_url", 0,
                                                 "port invalide", x->out);
                    }
                    pv = pv * 10 + (int64_t)(u[k] - '0');
                }
                if (pv < 1 || pv > 65535) {
                    return httpc_fail_result(x, "bad_url", 0,
                                             "port invalide", x->out);
                }
                port = pv;
                explicit_port = true;
            }
        }
        end = ulen;
        for (i = aend; i < ulen; i++) {
            if (u[i] == '#') {
                end = i;
                break;
            }
        }
        if (aend == end) {
            target[0] = '/';
            target_len = 1;
        } else if (u[aend] == '/') {
            target_len = end - aend;
            if (target_len > SP_HTTPC_MAX_URL) {
                return httpc_fail_result(x, "bad_url", 0,
                                         "cible trop longue", x->out);
            }
            memcpy(target, u + aend, target_len);
        } else {
            /* '?' direct : path "/" + query */
            target[0] = '/';
            target_len = 1 + (end - aend);
            if (target_len > SP_HTTPC_MAX_URL + 1) {
                return httpc_fail_result(x, "bad_url", 0,
                                         "cible trop longue", x->out);
            }
            memcpy(target + 1, u + aend, end - aend);
        }
        for (i = 0; i < target_len; i++) {
            unsigned char ch = (unsigned char)target[i];

            if (ch <= 0x20 || ch == 0x7f) {
                return httpc_fail_result(x, "bad_url", 0,
                                         "cible invalide", x->out);
            }
        }
    }
    /* En-têtes fournis */
    if (hdrs_in != NULL) {
        const SpHashNode *node = hdrs_in->head;

        while (node != NULL) {
            const SpString *k = node->key;
            const SpString *v = NULL;
            size_t i;

            if (node->value.tag != SP_VAL_STRING ||
                node->value.as.string == NULL) {
                return httpc_fail_result(x, "bad_header", 0,
                                         "valeur d'en-tete non String",
                                         x->out);
            }
            v = node->value.as.string;
            if (k == NULL || k->len == 0) {
                return httpc_fail_result(x, "bad_header", 0,
                                         "nom d'en-tete vide", x->out);
            }
            for (i = 0; i < k->len; i++) {
                if (!http_is_tchar((unsigned char)k->bytes[i])) {
                    return httpc_fail_result(x, "bad_header", 0,
                                             "nom d'en-tete invalide",
                                             x->out);
                }
            }
            for (i = 0; i < v->len; i++) {
                unsigned char ch = (unsigned char)v->bytes[i];

                if ((ch < 0x20 && ch != '\t') || ch == 0x7f) {
                    return httpc_fail_result(x, "bad_header", 0,
                                             "valeur d'en-tete invalide",
                                             x->out);
                }
            }
            if (httpc_is_token_ci(k, "host") ||
                httpc_is_token_ci(k, "content-length") ||
                httpc_is_token_ci(k, "transfer-encoding") ||
                httpc_is_token_ci(k, "connection")) {
                return httpc_fail_result(x, "bad_header", 0,
                                         "en-tete reserve par http_request",
                                         x->out);
            }
            node = node->order_next;
        }
    }
    now = http_now_ms();
    if (now < 0) {
        return httpc_fail_result(x, "io", 0,
                                 "horloge monotone indisponible", x->out);
    }
    memset(&c, 0, sizeof(c));
    c.fd = -1;
    c.deadline = now + timeout_i;
    memset(&err, 0, sizeof(err));
    if (!httpc_connect(host, port, &c, &err, dbuf, sizeof(dbuf))) {
        return http_result_error(x, &err, x->out);
    }
    c.tls = 0;
    if (https) {
        const char *ca = getenv("NINA78_HTTP_CA");

        httpc_set_block(c.fd);
        if (sp_tls_client_start(c.fd, host, ca != NULL ? ca : "") != 1) {
            const char *tlserr = sp_tls_last_error();

            (void)snprintf(dbuf, sizeof(dbuf), "TLS: %s",
                           tlserr != NULL ? tlserr : "echec");
            (void)close(c.fd);
            return httpc_fail_result(x, "tls", 0, dbuf, x->out);
        }
        c.tls = 1;
    }
    httpc_set_nonblock(c.fd);
    /* Construire la requête */
    req = sp_string_new(x->arena);
    if (req == NULL) {
        sp_tls_close(c.fd);
        (void)close(c.fd);
        return false;
    }
    {
        char line[64];
        char portbuf[32];

        if (method->len > 32) {
            sp_tls_close(c.fd);
            (void)close(c.fd);
            return httpc_fail_result(x, "bad_method", 0,
                                     "methode trop longue", x->out);
        }
        (void)snprintf(line, sizeof(line), "%.*s ", (int)method->len,
                       method->bytes);
        if (!sp_string_append(x->arena, req, line, strlen(line)) ||
            !sp_string_append(x->arena, req, target, target_len) ||
            !sp_string_append(x->arena, req, " HTTP/1.1\r\nHost: ", 17) ||
            !sp_string_append(x->arena, req, host, host_len)) {
            sp_tls_close(c.fd);
            (void)close(c.fd);
            sp_diag_set(x->diag, SP_ERR_OUT_OF_MEMORY, x->line, x->col,
                        "budget d'arene epuise (http_request)");
            return false;
        }
        if (explicit_port &&
            !((https && port == 443) || (!https && port == 80))) {
            (void)snprintf(portbuf, sizeof(portbuf), ":%lld",
                           (long long)port);
            if (!sp_string_append(x->arena, req, portbuf,
                                  strlen(portbuf))) {
                sp_tls_close(c.fd);
                (void)close(c.fd);
                sp_diag_set(x->diag, SP_ERR_OUT_OF_MEMORY, x->line, x->col,
                            "budget d'arene epuise (http_request)");
                return false;
            }
        }
        if (!sp_string_append(x->arena, req, "\r\n", 2)) {
            sp_tls_close(c.fd);
            (void)close(c.fd);
            sp_diag_set(x->diag, SP_ERR_OUT_OF_MEMORY, x->line, x->col,
                        "budget d'arene epuise (http_request)");
            return false;
        }
        if (hdrs_in != NULL) {
            const SpHashNode *node = hdrs_in->head;

            while (node != NULL) {
                const SpString *k = node->key;
                const SpString *v = node->value.as.string;

                if (!sp_string_append(x->arena, req, k->bytes, k->len) ||
                    !sp_string_append(x->arena, req, ": ", 2) ||
                    !sp_string_append(x->arena, req, v->bytes, v->len) ||
                    !sp_string_append(x->arena, req, "\r\n", 2)) {
                    sp_tls_close(c.fd);
                    (void)close(c.fd);
                    sp_diag_set(x->diag, SP_ERR_OUT_OF_MEMORY, x->line,
                                x->col,
                                "budget d'arene epuise (http_request)");
                    return false;
                }
                node = node->order_next;
            }
        }
        {
            char clbuf[64];
            int n = snprintf(clbuf, sizeof(clbuf),
                             "Content-Length: %zu\r\nConnection: close\r\n\r\n",
                             body->len);

            if (n < 0 || (size_t)n >= sizeof(clbuf) ||
                !sp_string_append(x->arena, req, clbuf, (size_t)n) ||
                (body->len > 0 &&
                 !sp_string_append(x->arena, req, body->bytes,
                                   body->len))) {
                sp_tls_close(c.fd);
                (void)close(c.fd);
                sp_diag_set(x->diag, SP_ERR_OUT_OF_MEMORY, x->line, x->col,
                            "budget d'arene epuise (http_request)");
                return false;
            }
        }
    }
    if (req->len > SP_HTTPC_MAX_HEAD + SP_HTTPC_MAX_BODY) {
        sp_tls_close(c.fd);
        (void)close(c.fd);
        return httpc_fail_result(x, "too_large", 0,
                                 "requete trop grande", x->out);
    }
    wr = httpc_write_all(&c, req->bytes, req->len);
    if (wr == -2) {
        sp_tls_close(c.fd);
        (void)close(c.fd);
        return httpc_fail_result(x, "timeout", 0,
                                 "delai d'ecriture depasse", x->out);
    }
    if (wr < 0) {
        sp_tls_close(c.fd);
        (void)close(c.fd);
        return httpc_fail_result(x, "io", 0,
                                 "ecriture socket echouee", x->out);
    }
    headbuf = sp_arena_alloc(x->arena, SP_HTTPC_MAX_HEAD);
    if (headbuf == NULL) {
        sp_tls_close(c.fd);
        (void)close(c.fd);
        sp_diag_set(x->diag, SP_ERR_OUT_OF_MEMORY, x->line, x->col,
                    "budget d'arene epuise (http_request)");
        return false;
    }
    /* Boucle de reponse (saute les 1xx sauf 101) */
    for (;;) {
        int hr;
        size_t pos = 0;
        size_t lstart = 0;
        size_t llen = 0;
        const char *line;
        size_t i;

        hr = httpc_read_head(&c, headbuf, SP_HTTPC_MAX_HEAD, &head_len);
        if (hr == -2) {
            sp_tls_close(c.fd);
            (void)close(c.fd);
            return httpc_fail_result(x, "timeout", 0,
                                     "delai de lecture depasse", x->out);
        }
        if (hr < 0) {
            sp_tls_close(c.fd);
            (void)close(c.fd);
            if (hr == -3) {
                return httpc_fail_result(x, "too_large", 0,
                                         "en-tetes de reponse trop grands",
                                         x->out);
            }
            return httpc_fail_result(x, "io", 0,
                                     "lecture socket echouee", x->out);
        }
        if (!http_next_line(headbuf, head_len, &pos, &lstart, &llen) ||
            llen == 0) {
            sp_tls_close(c.fd);
            (void)close(c.fd);
            return httpc_fail_result(x, "bad_response", 0,
                                     "ligne de statut absente", x->out);
        }
        line = headbuf + lstart;
        for (i = 0; i < llen; i++) {
            unsigned char ch = (unsigned char)line[i];

            if (ch < 0x20 || ch == 0x7f) {
                sp_tls_close(c.fd);
                (void)close(c.fd);
                return httpc_fail_result(x, "bad_response", 0,
                                         "controle dans la ligne de statut",
                                         x->out);
            }
        }
        if (llen < 12 || memcmp(line, "HTTP/1.", 7) != 0 ||
            (line[7] != '0' && line[7] != '1') || line[8] != ' ' ||
            line[9] < '1' || line[9] > '5' || line[10] < '0' ||
            line[10] > '9' || line[11] < '0' || line[11] > '9' ||
            (llen > 12 && line[12] != ' ')) {
            sp_tls_close(c.fd);
            (void)close(c.fd);
            return httpc_fail_result(x, "bad_response", 0,
                                     "ligne de statut invalide", x->out);
        }
        status = (line[9] - '0') * 100 + (line[10] - '0') * 10 +
                 (line[11] - '0');
        if (status == 101) {
            sp_tls_close(c.fd);
            (void)close(c.fd);
            return httpc_fail_result(x, "unsupported", status,
                                     "upgrade 101 non supporte", x->out);
        }
        rhdrs = sp_hash_new(x->arena);
        if (rhdrs == NULL) {
            sp_tls_close(c.fd);
            (void)close(c.fd);
            sp_diag_set(x->diag, SP_ERR_OUT_OF_MEMORY, x->line, x->col,
                        "budget d'arene epuise (http_request)");
            return false;
        }
        cl_seen = false;
        cl_val = 0;
        te_present = false;
        te_val = NULL;
        for (;;) {
            size_t colon = 0;
            bool have_colon = false;
            size_t vstart;
            size_t vend;
            char namebuf[256];
            SpString *val_s = NULL;

            if (!http_next_line(headbuf, head_len, &pos, &lstart, &llen)) {
                sp_tls_close(c.fd);
                (void)close(c.fd);
                return httpc_fail_result(x, "bad_response", status,
                                         "en-tete non termine", x->out);
            }
            if (llen == 0) {
                break;
            }
            line = headbuf + lstart;
            if (line[0] == ' ' || line[0] == '\t') {
                sp_tls_close(c.fd);
                (void)close(c.fd);
                return httpc_fail_result(x, "bad_response", status,
                                         "obs-fold refuse", x->out);
            }
            for (i = 0; i < llen; i++) {
                if (line[i] == ':') {
                    colon = i;
                    have_colon = true;
                    break;
                }
            }
            if (!have_colon || colon == 0 ||
                colon > sizeof(namebuf) - 1) {
                sp_tls_close(c.fd);
                (void)close(c.fd);
                return httpc_fail_result(x, "bad_response", status,
                                         "nom d'en-tete invalide", x->out);
            }
            for (i = 0; i < colon; i++) {
                unsigned char ch = (unsigned char)line[i];

                if (!http_is_tchar(ch)) {
                    sp_tls_close(c.fd);
                    (void)close(c.fd);
                    return httpc_fail_result(x, "bad_response", status,
                                             "nom d'en-tete invalide",
                                             x->out);
                }
                if (ch >= 'A' && ch <= 'Z') {
                    ch = (unsigned char)(ch + 32);
                }
                namebuf[i] = (char)ch;
            }
            namebuf[colon] = '\0';
            vstart = colon + 1;
            vend = llen;
            while (vstart < vend &&
                   (line[vstart] == ' ' || line[vstart] == '\t')) {
                vstart++;
            }
            while (vend > vstart &&
                   (line[vend - 1] == ' ' || line[vend - 1] == '\t')) {
                vend--;
            }
            for (i = vstart; i < vend; i++) {
                unsigned char ch = (unsigned char)line[i];

                if ((ch < 0x20 && ch != '\t') || ch == 0x7f) {
                    sp_tls_close(c.fd);
                    (void)close(c.fd);
                    return httpc_fail_result(x, "bad_response", status,
                                             "valeur d'en-tete invalide",
                                             x->out);
                }
            }
            if (!sp_string_from_bytes(x->arena, line + vstart,
                                      vend - vstart, &val_s) ||
                !http_hash_put(x->arena, rhdrs, namebuf,
                               sp_value_string(val_s))) {
                sp_tls_close(c.fd);
                (void)close(c.fd);
                sp_diag_set(x->diag, SP_ERR_OUT_OF_MEMORY, x->line, x->col,
                            "budget d'arene epuise (http_request)");
                return false;
            }
            if (strcmp(namebuf, "content-length") == 0) {
                uint64_t acc = 0;
                bool okd = val_s->len > 0;

                for (i = 0; i < val_s->len; i++) {
                    unsigned char ch = (unsigned char)val_s->bytes[i];

                    if (ch < '0' || ch > '9') {
                        okd = false;
                        break;
                    }
                    {
                        uint64_t d = (uint64_t)(ch - '0');

                        if (acc > ((uint64_t)INT64_MAX - d) / 10u) {
                            okd = false;
                            break;
                        }
                        acc = acc * 10u + d;
                    }
                }
                if (!okd || (cl_seen && cl_val != (int64_t)acc)) {
                    sp_tls_close(c.fd);
                    (void)close(c.fd);
                    return httpc_fail_result(x, "bad_response", status,
                                             "Content-Length invalide",
                                             x->out);
                }
                cl_seen = true;
                cl_val = (int64_t)acc;
            } else if (strcmp(namebuf, "transfer-encoding") == 0) {
                te_present = true;
                te_val = val_s;
            }
        }
        if (status >= 100 && status < 200) {
            continue;
        }
        break;
    }
    if (te_present) {
        te_chunked = te_val != NULL &&
                     http_ci_has_token(te_val, "chunked");
        if (!te_chunked) {
            sp_tls_close(c.fd);
            (void)close(c.fd);
            return httpc_fail_result(x, "unsupported", status,
                                     "Transfer-Encoding non supporte",
                                     x->out);
        }
    }
    /* Corps */
    {
        bodybuf = sp_arena_alloc(x->arena, 4096);
        if (bodybuf == NULL) {
            sp_tls_close(c.fd);
            (void)close(c.fd);
            sp_diag_set(x->diag, SP_ERR_OUT_OF_MEMORY, x->line, x->col,
                        "budget d'arene epuise (http_request)");
            return false;
        }
        body_cap = 4096;
    }
    if (is_head || status == 204 || status == 304) {
        body_len = 0;
    } else if (te_present && te_chunked) {
        for (;;) {
            char linebuf[4096];
            size_t ll = 0;
            int rb;
            size_t k;
            uint64_t sz = 0;
            bool hex_ok = false;
            size_t nl;
            int rr;

            for (;;) {
                unsigned char ch = 0;

                if (ll >= sizeof(linebuf) - 1) {
                    sp_tls_close(c.fd);
                    (void)close(c.fd);
                    return httpc_fail_result(x, "bad_response", status,
                                             "ligne de chunk trop longue",
                                             x->out);
                }
                rb = httpc_read_byte(&c, &ch);
                if (rb == -2) {
                    sp_tls_close(c.fd);
                    (void)close(c.fd);
                    return httpc_fail_result(x, "timeout", status,
                                             "delai de lecture depasse",
                                             x->out);
                }
                if (rb <= 0) {
                    sp_tls_close(c.fd);
                    (void)close(c.fd);
                    return httpc_fail_result(x, "bad_response", status,
                                             "chunk tronque", x->out);
                }
                linebuf[ll++] = (char)ch;
                if (ll >= 2 && linebuf[ll - 2] == '\r' &&
                    linebuf[ll - 1] == '\n') {
                    break;
                }
                if (ch == '\n' || ch == '\r') {
                    if (ch == '\n' && (ll < 2 || linebuf[ll - 2] != '\r')) {
                        sp_tls_close(c.fd);
                        (void)close(c.fd);
                        return httpc_fail_result(x, "bad_response", status,
                                                 "CRLF de chunk invalide",
                                                 x->out);
                    }
                }
            }
            nl = ll - 2;
            for (k = 0; k < nl; k++) {
                char ch = linebuf[k];
                int d;

                if (ch == ';') {
                    break;
                }
                if (ch >= '0' && ch <= '9') {
                    d = ch - '0';
                } else if (ch >= 'a' && ch <= 'f') {
                    d = ch - 'a' + 10;
                } else if (ch >= 'A' && ch <= 'F') {
                    d = ch - 'A' + 10;
                } else {
                    hex_ok = false;
                    break;
                }
                if (sz > (uint64_t)(SP_HTTPC_MAX_BODY - body_len) / 16u) {
                    sp_tls_close(c.fd);
                    (void)close(c.fd);
                    return httpc_fail_result(x, "too_large", status,
                                             "reponse trop grande", x->out);
                }
                sz = sz * 16u + (uint64_t)d;
                hex_ok = true;
            }
            if (!hex_ok || (k < nl && linebuf[k] != ';')) {
                sp_tls_close(c.fd);
                (void)close(c.fd);
                return httpc_fail_result(x, "bad_response", status,
                                         "taille de chunk invalide", x->out);
            }
            if (sz == 0) {
                /* trailers jusqu'a ligne vide */
                size_t tbytes = 0;

                for (;;) {
                    char tline[4096];
                    size_t tl = 0;

                    for (;;) {
                        unsigned char ch = 0;

                        if (tl >= sizeof(tline) - 1) {
                            sp_tls_close(c.fd);
                            (void)close(c.fd);
                            return httpc_fail_result(
                                x, "bad_response", status,
                                "trailer trop long", x->out);
                        }
                        rb = httpc_read_byte(&c, &ch);
                        if (rb == -2) {
                            sp_tls_close(c.fd);
                            (void)close(c.fd);
                            return httpc_fail_result(
                                x, "timeout", status,
                                "delai de lecture depasse", x->out);
                        }
                        if (rb <= 0) {
                            sp_tls_close(c.fd);
                            (void)close(c.fd);
                            return httpc_fail_result(
                                x, "bad_response", status,
                                "trailer tronque", x->out);
                        }
                        tline[tl++] = (char)ch;
                        if (tl >= 2 && tline[tl - 2] == '\r' &&
                            tline[tl - 1] == '\n') {
                            break;
                        }
                    }
                    tbytes += tl;
                    if (tbytes > 8192) {
                        sp_tls_close(c.fd);
                        (void)close(c.fd);
                        return httpc_fail_result(x, "too_large", status,
                                                 "trailers trop grands",
                                                 x->out);
                    }
                    if (tl == 2) {
                        break;
                    }
                }
                break;
            }
            if (sz > (uint64_t)(SP_HTTPC_MAX_BODY - body_len)) {
                sp_tls_close(c.fd);
                (void)close(c.fd);
                return httpc_fail_result(x, "too_large", status,
                                         "reponse trop grande", x->out);
            }
            {
                size_t need = (size_t)sz;
                size_t wanted = body_len + need;

                if (wanted > body_cap) {
                    size_t ncap = body_cap;
                    char *nb;

                    while (ncap < wanted) {
                        if (ncap > SP_HTTPC_MAX_BODY / 2) {
                            ncap = SP_HTTPC_MAX_BODY;
                            break;
                        }
                        ncap *= 2;
                    }
                    if (ncap < wanted) {
                        sp_tls_close(c.fd);
                        (void)close(c.fd);
                        return httpc_fail_result(x, "too_large", status,
                                                 "reponse trop grande",
                                                 x->out);
                    }
                    nb = sp_arena_alloc(x->arena, ncap);
                    if (nb == NULL) {
                        sp_tls_close(c.fd);
                        (void)close(c.fd);
                        sp_diag_set(x->diag, SP_ERR_OUT_OF_MEMORY, x->line,
                                    x->col,
                                    "budget d'arene epuise (http_request)");
                        return false;
                    }
                    memcpy(nb, bodybuf, body_len);
                    bodybuf = nb;
                    body_cap = ncap;
                }
            }
            rr = httpc_read_exact(&c, bodybuf + body_len, (size_t)sz);
            if (rr == -2) {
                sp_tls_close(c.fd);
                (void)close(c.fd);
                return httpc_fail_result(x, "timeout", status,
                                         "delai de lecture depasse",
                                         x->out);
            }
            if (rr <= 0) {
                sp_tls_close(c.fd);
                (void)close(c.fd);
                return httpc_fail_result(x, "bad_response", status,
                                         "chunk tronque", x->out);
            }
            body_len += (size_t)sz;
            {
                unsigned char cr = 0;
                unsigned char lf = 0;

                rb = httpc_read_byte(&c, &cr);
                if (rb <= 0) {
                    sp_tls_close(c.fd);
                    (void)close(c.fd);
                    if (rb == -2) {
                        return httpc_fail_result(x, "timeout", status,
                                                 "delai de lecture depasse",
                                                 x->out);
                    }
                    return httpc_fail_result(x, "bad_response", status,
                                             "CRLF de chunk manquant",
                                             x->out);
                }
                rb = httpc_read_byte(&c, &lf);
                if (rb <= 0 || cr != '\r' || lf != '\n') {
                    sp_tls_close(c.fd);
                    (void)close(c.fd);
                    if (rb == -2) {
                        return httpc_fail_result(x, "timeout", status,
                                                 "delai de lecture depasse",
                                                 x->out);
                    }
                    return httpc_fail_result(x, "bad_response", status,
                                             "CRLF de chunk invalide",
                                             x->out);
                }
            }
        }
    } else if (cl_seen) {
        if ((uint64_t)cl_val > (uint64_t)SP_HTTPC_MAX_BODY) {
            sp_tls_close(c.fd);
            (void)close(c.fd);
            return httpc_fail_result(x, "too_large", status,
                                     "reponse trop grande", x->out);
        }
        if (cl_val > 0) {
            char *nb = sp_arena_alloc(x->arena, (size_t)cl_val);
            int rr;

            if (nb == NULL) {
                sp_tls_close(c.fd);
                (void)close(c.fd);
                sp_diag_set(x->diag, SP_ERR_OUT_OF_MEMORY, x->line, x->col,
                            "budget d'arene epuise (http_request)");
                return false;
            }
            bodybuf = nb;
            body_cap = (size_t)cl_val;
            rr = httpc_read_exact(&c, bodybuf, (size_t)cl_val);
            if (rr == -2) {
                sp_tls_close(c.fd);
                (void)close(c.fd);
                return httpc_fail_result(x, "timeout", status,
                                         "delai de lecture depasse",
                                         x->out);
            }
            if (rr <= 0) {
                sp_tls_close(c.fd);
                (void)close(c.fd);
                return httpc_fail_result(x, "bad_response", status,
                                         "corps tronque", x->out);
            }
            body_len = (size_t)cl_val;
        }
    } else {
        for (;;) {
            ssize_t r;
            char tmp[8192];

            r = httpc_read_chunk(&c, tmp, sizeof(tmp));
            if (r == -2) {
                sp_tls_close(c.fd);
                (void)close(c.fd);
                return httpc_fail_result(x, "timeout", status,
                                         "delai de lecture depasse",
                                         x->out);
            }
            if (r < 0) {
                sp_tls_close(c.fd);
                (void)close(c.fd);
                return httpc_fail_result(x, "io", status,
                                         "lecture socket echouee", x->out);
            }
            if (r == 0) {
                break;
            }
            if ((size_t)r > SP_HTTPC_MAX_BODY - body_len) {
                sp_tls_close(c.fd);
                (void)close(c.fd);
                return httpc_fail_result(x, "too_large", status,
                                         "reponse trop grande", x->out);
            }
            if (body_len + (size_t)r > body_cap) {
                size_t ncap = body_cap;
                char *nb;

                while (ncap < body_len + (size_t)r) {
                    if (ncap > SP_HTTPC_MAX_BODY / 2) {
                        ncap = SP_HTTPC_MAX_BODY;
                        break;
                    }
                    ncap *= 2;
                }
                nb = sp_arena_alloc(x->arena, ncap);
                if (nb == NULL) {
                    sp_tls_close(c.fd);
                    (void)close(c.fd);
                    sp_diag_set(x->diag, SP_ERR_OUT_OF_MEMORY, x->line,
                                x->col,
                                "budget d'arene epuise (http_request)");
                    return false;
                }
                memcpy(nb, bodybuf, body_len);
                bodybuf = nb;
                body_cap = ncap;
            }
            memcpy(bodybuf + body_len, tmp, (size_t)r);
            body_len += (size_t)r;
        }
    }
    sp_tls_close(c.fd);
    (void)close(c.fd);
    if (!sp_string_from_bytes(x->arena, bodybuf, body_len, &body_s)) {
        sp_diag_set(x->diag, SP_ERR_OUT_OF_MEMORY, x->line, x->col,
                    "budget d'arene epuise (http_request)");
        return false;
    }
    {
        SpHash *h = sp_hash_new(x->arena);

        if (h == NULL ||
            !http_hash_put(x->arena, h, "ok", sp_value_bool(true)) ||
            !http_hash_put(x->arena, h, "status", sp_value_int(status)) ||
            !http_hash_put(x->arena, h, "headers",
                           sp_value_hash(rhdrs)) ||
            !http_hash_put(x->arena, h, "body", sp_value_string(body_s))) {
            sp_diag_set(x->diag, SP_ERR_OUT_OF_MEMORY, x->line, x->col,
                        "budget d'arene epuise (http_request)");
            return false;
        }
        *x->out = sp_value_hash(h);
    }
    return true;
}

/* ---------------------------------------------------------------- */
/* M1 Stück — JSON (D4) : json_parse(s) -> Hash résultat,            */
/* json_stringify(value) -> String                                   */
/* ---------------------------------------------------------------- */

#define SP_JSON_MAX_INPUT ((size_t)1024 * 1024)
#define SP_JSON_MAX_DEPTH ((size_t)64)
#define SP_JSON_MAX_NODES ((size_t)65536)

typedef struct SpJsonParser {
    SpArena *arena;
    const char *src;
    size_t len;
    size_t pos;
    size_t depth;
    size_t nodes;
    bool oom;
    char err[160];
} SpJsonParser;

static void json_fail(SpJsonParser *p, const char *msg)
{
    if (p->err[0] == '\0') {
        (void)snprintf(p->err, sizeof(p->err), "%s (octet %zu)", msg,
                       p->pos);
    }
}

static void json_fail_oom(SpJsonParser *p)
{
    p->oom = true;
    json_fail(p, "memoire epuisee");
}

static void json_skip_ws(SpJsonParser *p)
{
    while (p->pos < p->len) {
        char c = p->src[p->pos];

        if (c != ' ' && c != '\t' && c != '\n' && c != '\r') {
            break;
        }
        p->pos++;
    }
}

/* Valide une séquence UTF-8 complète. */
static bool json_utf8_valid(const unsigned char *bytes, size_t n)
{
    size_t i = 0;

    while (i < n) {
        unsigned char c = bytes[i];

        if (c < 0x80) {
            i++;
            continue;
        }
        if (c >= 0xc2 && c <= 0xdf) {
            if (i + 1 >= n || (bytes[i + 1] & 0xc0) != 0x80) {
                return false;
            }
            i += 2;
            continue;
        }
        if (c >= 0xe0 && c <= 0xef) {
            unsigned char c1;
            unsigned char c2;

            if (i + 2 >= n) {
                return false;
            }
            c1 = bytes[i + 1];
            c2 = bytes[i + 2];
            if ((c1 & 0xc0) != 0x80 || (c2 & 0xc0) != 0x80) {
                return false;
            }
            if (c == 0xe0 && c1 < 0xa0) {
                return false;
            }
            if (c == 0xed && c1 >= 0xa0) {
                return false;
            }
            i += 3;
            continue;
        }
        if (c >= 0xf0 && c <= 0xf4) {
            unsigned char c1;
            unsigned char c2;
            unsigned char c3;

            if (i + 3 >= n) {
                return false;
            }
            c1 = bytes[i + 1];
            c2 = bytes[i + 2];
            c3 = bytes[i + 3];
            if ((c1 & 0xc0) != 0x80 || (c2 & 0xc0) != 0x80 ||
                (c3 & 0xc0) != 0x80) {
                return false;
            }
            if (c == 0xf0 && c1 < 0x90) {
                return false;
            }
            if (c == 0xf4 && c1 >= 0x90) {
                return false;
            }
            i += 4;
            continue;
        }
        return false;
    }
    return true;
}

static size_t json_utf8_put(char *buf, uint32_t cp)
{
    if (cp < 0x80) {
        buf[0] = (char)cp;
        return 1;
    }
    if (cp < 0x800) {
        buf[0] = (char)(0xc0 | (cp >> 6));
        buf[1] = (char)(0x80 | (cp & 0x3f));
        return 2;
    }
    if (cp < 0x10000) {
        buf[0] = (char)(0xe0 | (cp >> 12));
        buf[1] = (char)(0x80 | ((cp >> 6) & 0x3f));
        buf[2] = (char)(0x80 | (cp & 0x3f));
        return 3;
    }
    buf[0] = (char)(0xf0 | (cp >> 18));
    buf[1] = (char)(0x80 | ((cp >> 12) & 0x3f));
    buf[2] = (char)(0x80 | ((cp >> 6) & 0x3f));
    buf[3] = (char)(0x80 | (cp & 0x3f));
    return 4;
}

static int json_hex_val(char c)
{
    if (c >= '0' && c <= '9') {
        return c - '0';
    }
    if (c >= 'a' && c <= 'f') {
        return c - 'a' + 10;
    }
    if (c >= 'A' && c <= 'F') {
        return c - 'A' + 10;
    }
    return -1;
}

/* Lit 4 chiffres hex après \u ; p->pos pointe sur le premier chiffre. */
static bool json_read_u4(SpJsonParser *p, uint32_t *out)
{
    uint32_t v = 0;
    size_t k;

    if (p->len - p->pos < 4) {
        json_fail(p, "echappement \\u incomplet");
        return false;
    }
    for (k = 0; k < 4; k++) {
        int h = json_hex_val(p->src[p->pos + k]);

        if (h < 0) {
            json_fail(p, "echappement \\u invalide");
            return false;
        }
        v = (v << 4) | (uint32_t)h;
    }
    p->pos += 4;
    *out = v;
    return true;
}

static bool json_parse_string(SpJsonParser *p, SpString **out)
{
    char *buf;
    size_t j = 0;

    if (p->pos >= p->len || p->src[p->pos] != '"') {
        json_fail(p, "chaine JSON attendue");
        return false;
    }
    p->pos++;
    buf = sp_arena_alloc(p->arena, p->len - p->pos + 1);
    if (buf == NULL) {
        json_fail_oom(p);
        return false;
    }
    while (p->pos < p->len) {
        unsigned char c = (unsigned char)p->src[p->pos++];

        if (c == '"') {
            if (!sp_string_from_bytes(p->arena, buf, j, out)) {
                json_fail_oom(p);
                return false;
            }
            return true;
        }
        if (c == '\\') {
            unsigned char esc;

            if (p->pos >= p->len) {
                json_fail(p, "echappement incomplet");
                return false;
            }
            esc = (unsigned char)p->src[p->pos++];
            if (esc == '"' || esc == '\\' || esc == '/') {
                buf[j++] = (char)esc;
            } else if (esc == 'b') {
                buf[j++] = '\b';
            } else if (esc == 'f') {
                buf[j++] = '\f';
            } else if (esc == 'n') {
                buf[j++] = '\n';
            } else if (esc == 'r') {
                buf[j++] = '\r';
            } else if (esc == 't') {
                buf[j++] = '\t';
            } else if (esc == 'u') {
                uint32_t cp = 0;
                char enc[4];
                size_t enc_len;

                if (!json_read_u4(p, &cp)) {
                    return false;
                }
                if (cp >= 0xd800 && cp <= 0xdbff) {
                    uint32_t lo = 0;

                    if (p->len - p->pos < 2 || p->src[p->pos] != '\\' ||
                        p->src[p->pos + 1] != 'u') {
                        json_fail(p, "surrogate haut isole");
                        return false;
                    }
                    p->pos += 2;
                    if (!json_read_u4(p, &lo)) {
                        return false;
                    }
                    if (lo < 0xdc00 || lo > 0xdfff) {
                        json_fail(p, "surrogate bas invalide");
                        return false;
                    }
                    cp = 0x10000 + ((cp - 0xd800) << 10) + (lo - 0xdc00);
                } else if (cp >= 0xdc00 && cp <= 0xdfff) {
                    json_fail(p, "surrogate bas isole");
                    return false;
                }
                enc_len = json_utf8_put(enc, cp);
                memcpy(buf + j, enc, enc_len);
                j += enc_len;
            } else {
                json_fail(p, "echappement inconnu");
                return false;
            }
            continue;
        }
        if (c < 0x20) {
            json_fail(p, "caractere de controle dans une chaine");
            return false;
        }
        if (c < 0x80) {
            buf[j++] = (char)c;
            continue;
        }
        /* Multibyte UTF-8 : valider et copier la séquence. */
        {
            size_t need = 0;
            size_t k;

            if (c >= 0xc2 && c <= 0xdf) {
                need = 2;
            } else if (c >= 0xe0 && c <= 0xef) {
                need = 3;
            } else if (c >= 0xf0 && c <= 0xf4) {
                need = 4;
            } else {
                json_fail(p, "UTF-8 invalide");
                return false;
            }
            if (p->len - p->pos < need - 1) {
                json_fail(p, "UTF-8 tronque");
                return false;
            }
            buf[j] = (char)c;
            for (k = 1; k < need; k++) {
                unsigned char cc = (unsigned char)p->src[p->pos + k - 1];

                if ((cc & 0xc0) != 0x80) {
                    json_fail(p, "UTF-8 invalide");
                    return false;
                }
                if (k == 1 && c == 0xe0 && cc < 0xa0) {
                    json_fail(p, "UTF-8 surlong");
                    return false;
                }
                if (k == 1 && c == 0xed && cc >= 0xa0) {
                    json_fail(p, "UTF-8 surrogate");
                    return false;
                }
                if (k == 1 && c == 0xf0 && cc < 0x90) {
                    json_fail(p, "UTF-8 surlong");
                    return false;
                }
                if (k == 1 && c == 0xf4 && cc >= 0x90) {
                    json_fail(p, "UTF-8 hors plage");
                    return false;
                }
                buf[j + k] = (char)cc;
            }
            j += need;
            p->pos += need - 1;
        }
    }
    json_fail(p, "chaine non terminee");
    return false;
}

static bool json_parse_value(SpJsonParser *p, SpValue *out)
{
    char c;

    p->nodes++;
    if (p->nodes > SP_JSON_MAX_NODES) {
        json_fail(p, "trop de valeurs JSON");
        return false;
    }
    json_skip_ws(p);
    if (p->pos >= p->len) {
        json_fail(p, "valeur JSON attendue");
        return false;
    }
    c = p->src[p->pos];
    if (c == '{') {
        SpHash *h;

        if (p->depth + 1 > SP_JSON_MAX_DEPTH) {
            json_fail(p, "profondeur JSON depassee");
            return false;
        }
        p->depth++;
        p->pos++;
        h = sp_hash_new(p->arena);
        if (h == NULL) {
            json_fail_oom(p);
            return false;
        }
        json_skip_ws(p);
        if (p->pos < p->len && p->src[p->pos] == '}') {
            p->pos++;
            p->depth--;
            *out = sp_value_hash(h);
            return true;
        }
        for (;;) {
            SpString *key = NULL;
            SpValue val;

            json_skip_ws(p);
            if (!json_parse_string(p, &key)) {
                return false;
            }
            json_skip_ws(p);
            if (p->pos >= p->len || p->src[p->pos] != ':') {
                json_fail(p, "':' attendu");
                return false;
            }
            p->pos++;
            if (!json_parse_value(p, &val)) {
                return false;
            }
            if (sp_hash_has_key(h, key)) {
                json_fail(p, "cle JSON dupliquee");
                return false;
            }
            if (!sp_hash_set(p->arena, h, key, val)) {
                json_fail_oom(p);
                return false;
            }
            json_skip_ws(p);
            if (p->pos < p->len && p->src[p->pos] == ',') {
                p->pos++;
                continue;
            }
            if (p->pos < p->len && p->src[p->pos] == '}') {
                p->pos++;
                break;
            }
            json_fail(p, "',' ou '}' attendu");
            return false;
        }
        p->depth--;
        *out = sp_value_hash(h);
        return true;
    }
    if (c == '[') {
        SpArray *arr;

        if (p->depth + 1 > SP_JSON_MAX_DEPTH) {
            json_fail(p, "profondeur JSON depassee");
            return false;
        }
        p->depth++;
        p->pos++;
        arr = sp_array_new(p->arena);
        if (arr == NULL) {
            json_fail_oom(p);
            return false;
        }
        json_skip_ws(p);
        if (p->pos < p->len && p->src[p->pos] == ']') {
            p->pos++;
            p->depth--;
            *out = sp_value_array(arr);
            return true;
        }
        for (;;) {
            SpValue val;

            if (!json_parse_value(p, &val)) {
                return false;
            }
            if (!sp_array_push(p->arena, arr, val)) {
                json_fail_oom(p);
                return false;
            }
            json_skip_ws(p);
            if (p->pos < p->len && p->src[p->pos] == ',') {
                p->pos++;
                continue;
            }
            if (p->pos < p->len && p->src[p->pos] == ']') {
                p->pos++;
                break;
            }
            json_fail(p, "',' ou ']' attendu");
            return false;
        }
        p->depth--;
        *out = sp_value_array(arr);
        return true;
    }
    if (c == '"') {
        SpString *str = NULL;

        if (!json_parse_string(p, &str)) {
            return false;
        }
        *out = sp_value_string(str);
        return true;
    }
    if (c == 't') {
        if (p->len - p->pos >= 4 && memcmp(p->src + p->pos, "true", 4) == 0) {
            p->pos += 4;
            *out = sp_value_bool(true);
            return true;
        }
        json_fail(p, "litteral JSON invalide");
        return false;
    }
    if (c == 'f') {
        if (p->len - p->pos >= 5 &&
            memcmp(p->src + p->pos, "false", 5) == 0) {
            p->pos += 5;
            *out = sp_value_bool(false);
            return true;
        }
        json_fail(p, "litteral JSON invalide");
        return false;
    }
    if (c == 'n') {
        if (p->len - p->pos >= 4 && memcmp(p->src + p->pos, "null", 4) == 0) {
            p->pos += 4;
            *out = sp_value_nil();
            return true;
        }
        json_fail(p, "litteral JSON invalide");
        return false;
    }
    if (c == '-' || (c >= '0' && c <= '9')) {
        size_t start = p->pos;
        size_t tok_len;
        bool is_float = false;

        if (p->src[p->pos] == '-') {
            p->pos++;
        }
        if (p->pos >= p->len) {
            json_fail(p, "nombre JSON invalide");
            return false;
        }
        c = p->src[p->pos];
        if (c == '0') {
            p->pos++;
            if (p->pos < p->len && p->src[p->pos] >= '0' &&
                p->src[p->pos] <= '9') {
                json_fail(p, "zero en tete interdit");
                return false;
            }
        } else if (c >= '1' && c <= '9') {
            while (p->pos < p->len && p->src[p->pos] >= '0' &&
                   p->src[p->pos] <= '9') {
                p->pos++;
            }
        } else {
            json_fail(p, "nombre JSON invalide");
            return false;
        }
        if (p->pos < p->len && p->src[p->pos] == '.') {
            is_float = true;
            p->pos++;
            if (p->pos >= p->len || p->src[p->pos] < '0' ||
                p->src[p->pos] > '9') {
                json_fail(p, "fraction JSON invalide");
                return false;
            }
            while (p->pos < p->len && p->src[p->pos] >= '0' &&
                   p->src[p->pos] <= '9') {
                p->pos++;
            }
        }
        if (p->pos < p->len &&
            (p->src[p->pos] == 'e' || p->src[p->pos] == 'E')) {
            is_float = true;
            p->pos++;
            if (p->pos < p->len &&
                (p->src[p->pos] == '+' || p->src[p->pos] == '-')) {
                p->pos++;
            }
            if (p->pos >= p->len || p->src[p->pos] < '0' ||
                p->src[p->pos] > '9') {
                json_fail(p, "exposant JSON invalide");
                return false;
            }
            while (p->pos < p->len && p->src[p->pos] >= '0' &&
                   p->src[p->pos] <= '9') {
                p->pos++;
            }
        }
        tok_len = p->pos - start;
        if (!is_float) {
            uint64_t acc = 0;
            uint64_t limit;
            size_t k = 0;
            bool neg = false;

            if (tok_len > 20) {
                json_fail(p, "entier JSON hors limites int64");
                return false;
            }
            if (p->src[start] == '-') {
                neg = true;
                k = 1;
            }
            limit = neg ? (uint64_t)INT64_MAX + 1u : (uint64_t)INT64_MAX;
            for (; k < tok_len; k++) {
                uint64_t d = (uint64_t)(p->src[start + k] - '0');

                if (acc > (limit - d) / 10u) {
                    json_fail(p, "entier JSON hors limites int64");
                    return false;
                }
                acc = acc * 10u + d;
            }
            if (!neg) {
                *out = sp_value_int((int64_t)acc);
            } else if (acc == (uint64_t)INT64_MAX + 1u) {
                *out = sp_value_int(INT64_MIN);
            } else {
                *out = sp_value_int(-(int64_t)acc);
            }
            return true;
        } else {
            char buf[128];
            char *endp = NULL;
            double d;

            if (tok_len >= sizeof(buf)) {
                json_fail(p, "nombre JSON trop long");
                return false;
            }
            memcpy(buf, p->src + start, tok_len);
            buf[tok_len] = '\0';
            errno = 0;
            d = strtod(buf, &endp);
            if (endp == NULL || *endp != '\0' || !isfinite(d)) {
                json_fail(p, "nombre flottant JSON invalide");
                return false;
            }
            *out = sp_value_float(d);
            return true;
        }
    }
    json_fail(p, "caractere JSON inattendu");
    return false;
}

static bool json_result_hash(SpArena *a, bool ok, SpValue value,
                             const char *err, SpHash **out)
{
    SpHash *h = sp_hash_new(a);
    SpString *k_ok = NULL;
    SpString *k_val = NULL;
    SpString *k_err = NULL;

    if (h == NULL) {
        return false;
    }
    if (!sp_string_from_bytes(a, "ok", 2, &k_ok) ||
        !sp_string_from_bytes(a, "value", 5, &k_val) ||
        !sp_string_from_bytes(a, "error", 5, &k_err)) {
        return false;
    }
    if (!sp_hash_set(a, h, k_ok, sp_value_bool(ok))) {
        return false;
    }
    if (ok) {
        if (!sp_hash_set(a, h, k_val, value)) {
            return false;
        }
    } else {
        SpString *es = NULL;

        if (!sp_string_from_bytes(a, err, strlen(err), &es)) {
            return false;
        }
        if (!sp_hash_set(a, h, k_err, sp_value_string(es))) {
            return false;
        }
    }
    *out = h;
    return true;
}

static bool fn_json_parse(SpBuiltinCtx *x)
{
    SpString *s = NULL;
    SpJsonParser p;
    SpValue value = sp_value_nil();
    SpHash *res = NULL;
    const char *err = NULL;

    memset(&p, 0, sizeof(p));
    if (x->argc != 1 || !sp_value_as_string(x->args[0], &s) || s == NULL) {
        sp_diag_set(x->diag, SP_ERR_TYPE, x->line, x->col,
                    "json_parse attend une String");
        return false;
    }
    if (s->len > SP_JSON_MAX_INPUT) {
        if (!json_result_hash(x->arena, false, sp_value_nil(),
                              "entree JSON trop grande", &res)) {
            sp_diag_set(x->diag, SP_ERR_OUT_OF_MEMORY, x->line, x->col,
                        "budget d'arene epuise (json_parse)");
            return false;
        }
        *x->out = sp_value_hash(res);
        return true;
    }
    p.arena = x->arena;
    p.src = s->bytes;
    p.len = s->len;
    if (!json_parse_value(&p, &value)) {
        if (p.oom) {
            sp_diag_set(x->diag, SP_ERR_OUT_OF_MEMORY, x->line, x->col,
                        "budget d'arene epuise (json_parse)");
            return false;
        }
        err = p.err;
    } else {
        json_skip_ws(&p);
        if (p.pos != p.len) {
            json_fail(&p, "octets apres la valeur JSON");
            err = p.err;
        }
    }
    if (err != NULL) {
        if (!json_result_hash(x->arena, false, sp_value_nil(), err, &res)) {
            sp_diag_set(x->diag, SP_ERR_OUT_OF_MEMORY, x->line, x->col,
                        "budget d'arene epuise (json_parse)");
            return false;
        }
        *x->out = sp_value_hash(res);
        return true;
    }
    if (!json_result_hash(x->arena, true, value, NULL, &res)) {
        sp_diag_set(x->diag, SP_ERR_OUT_OF_MEMORY, x->line, x->col,
                    "budget d'arene epuise (json_parse)");
        return false;
    }
    *x->out = sp_value_hash(res);
    return true;
}

typedef struct SpJsonWriter {
    SpArena *arena;
    SpString *out;
} SpJsonWriter;

static bool json_emit(SpJsonWriter *w, const char *bytes, size_t len,
                      SpBuiltinCtx *x)
{
    if (len > SP_MAX_STRING_BYTES - w->out->len) {
        sp_diag_set(x->diag, SP_ERR_LIMIT, x->line, x->col,
                    "json_stringify: sortie trop grande");
        return false;
    }
    if (!sp_string_append(w->arena, w->out, bytes, len)) {
        sp_diag_set(x->diag, SP_ERR_OUT_OF_MEMORY, x->line, x->col,
                    "budget d'arene epuise (json_stringify)");
        return false;
    }
    return true;
}

static bool json_emit_cstr(SpJsonWriter *w, const char *cstr,
                           SpBuiltinCtx *x)
{
    return json_emit(w, cstr, strlen(cstr), x);
}

static bool json_write_string(SpJsonWriter *w, const SpString *s,
                              SpBuiltinCtx *x)
{
    size_t i = 0;

    if (s != NULL && !json_utf8_valid((const unsigned char *)s->bytes,
                                      s->len)) {
        sp_diag_set(x->diag, SP_ERR_UNSUPPORTED, x->line, x->col,
                    "json_stringify: chaine non UTF-8");
        return false;
    }
    if (!json_emit(w, "\"", 1, x)) {
        return false;
    }
    while (i < s->len) {
        size_t start = i;
        unsigned char c;

        while (i < s->len) {
            c = (unsigned char)s->bytes[i];
            if (c == '"' || c == '\\' || c < 0x20) {
                break;
            }
            i++;
        }
        if (i > start && !json_emit(w, s->bytes + start, i - start, x)) {
            return false;
        }
        if (i >= s->len) {
            break;
        }
        c = (unsigned char)s->bytes[i++];
        if (c == '"') {
            if (!json_emit(w, "\\\"", 2, x)) {
                return false;
            }
        } else if (c == '\\') {
            if (!json_emit(w, "\\\\", 2, x)) {
                return false;
            }
        } else if (c == '\b') {
            if (!json_emit(w, "\\b", 2, x)) {
                return false;
            }
        } else if (c == '\f') {
            if (!json_emit(w, "\\f", 2, x)) {
                return false;
            }
        } else if (c == '\n') {
            if (!json_emit(w, "\\n", 2, x)) {
                return false;
            }
        } else if (c == '\r') {
            if (!json_emit(w, "\\r", 2, x)) {
                return false;
            }
        } else if (c == '\t') {
            if (!json_emit(w, "\\t", 2, x)) {
                return false;
            }
        } else {
            char esc[8];
            int en = snprintf(esc, sizeof(esc), "\\u%04x", (unsigned)c);

            if (en < 0 || en != 6 || !json_emit(w, esc, 6, x)) {
                return false;
            }
        }
    }
    return json_emit(w, "\"", 1, x);
}

static bool json_write_value(SpJsonWriter *w, SpValue v, size_t depth,
                             size_t *nodes, SpBuiltinCtx *x)
{
    (*nodes)++;
    if (*nodes > SP_JSON_MAX_NODES) {
        sp_diag_set(x->diag, SP_ERR_LIMIT, x->line, x->col,
                    "json_stringify: trop de valeurs");
        return false;
    }
    switch (v.tag) {
    case SP_VAL_NIL:
        return json_emit_cstr(w, "null", x);
    case SP_VAL_BOOL:
        return json_emit_cstr(w, v.as.boolean ? "true" : "false", x);
    case SP_VAL_INT: {
        char buf[32];
        int n = snprintf(buf, sizeof(buf), "%" PRId64, v.as.integer);

        if (n < 0 || (size_t)n >= sizeof(buf)) {
            sp_diag_set(x->diag, SP_ERR_INTERNAL, x->line, x->col,
                        "json_stringify: formatage entier impossible");
            return false;
        }
        return json_emit(w, buf, (size_t)n, x);
    }
    case SP_VAL_FLOAT: {
        double d = v.as.floating;
        char buf[64];
        int prec = 0;
        int n = -1;

        if (!isfinite(d)) {
            sp_diag_set(x->diag, SP_ERR_UNSUPPORTED, x->line, x->col,
                        "json_stringify: float non fini");
            return false;
        }
        for (prec = 1; prec <= 17; prec++) {
            n = snprintf(buf, sizeof(buf), "%.*g", prec, d);
            if (n > 0 && (size_t)n < sizeof(buf) && strtod(buf, NULL) == d) {
                break;
            }
        }
        if (n < 0 || (size_t)n >= sizeof(buf)) {
            sp_diag_set(x->diag, SP_ERR_INTERNAL, x->line, x->col,
                        "json_stringify: formatage float impossible");
            return false;
        }
        if (strchr(buf, '.') == NULL && strchr(buf, 'e') == NULL &&
            strchr(buf, 'E') == NULL) {
            if ((size_t)n + 2 >= sizeof(buf)) {
                sp_diag_set(x->diag, SP_ERR_INTERNAL, x->line, x->col,
                            "json_stringify: formatage float impossible");
                return false;
            }
            buf[n++] = '.';
            buf[n++] = '0';
            buf[n] = '\0';
        }
        return json_emit(w, buf, (size_t)n, x);
    }
    case SP_VAL_STRING:
        if (v.as.string == NULL) {
            sp_diag_set(x->diag, SP_ERR_INTERNAL, x->line, x->col,
                        "json_stringify: chaine nulle");
            return false;
        }
        return json_write_string(w, v.as.string, x);
    case SP_VAL_ARRAY: {
        size_t i;

        if (depth + 1 > SP_JSON_MAX_DEPTH) {
            sp_diag_set(x->diag, SP_ERR_LIMIT, x->line, x->col,
                        "json_stringify: profondeur depassee");
            return false;
        }
        if (!json_emit(w, "[", 1, x)) {
            return false;
        }
        for (i = 0; i < v.as.array->len; i++) {
            if (i > 0 && !json_emit(w, ",", 1, x)) {
                return false;
            }
            if (!json_write_value(w, v.as.array->items[i], depth + 1,
                                  nodes, x)) {
                return false;
            }
        }
        return json_emit(w, "]", 1, x);
    }
    case SP_VAL_HASH: {
        const SpHashNode *node;

        if (depth + 1 > SP_JSON_MAX_DEPTH) {
            sp_diag_set(x->diag, SP_ERR_LIMIT, x->line, x->col,
                        "json_stringify: profondeur depassee");
            return false;
        }
        if (!json_emit(w, "{", 1, x)) {
            return false;
        }
        node = v.as.hash->head;
        while (node != NULL) {
            if (node != v.as.hash->head && !json_emit(w, ",", 1, x)) {
                return false;
            }
            if (!json_write_string(w, node->key, x) ||
                !json_emit(w, ":", 1, x) ||
                !json_write_value(w, node->value, depth + 1, nodes, x)) {
                return false;
            }
            node = node->order_next;
        }
        return json_emit(w, "}", 1, x);
    }
    default:
        sp_diag_set(x->diag, SP_ERR_UNSUPPORTED, x->line, x->col,
                    "json_stringify: type non supporte");
        return false;
    }
}

static bool fn_json_stringify(SpBuiltinCtx *x)
{
    SpJsonWriter w;
    SpString *out = NULL;
    size_t nodes = 0;

    if (x->argc != 1) {
        sp_diag_set(x->diag, SP_ERR_ARITY, x->line, x->col,
                    "json_stringify attend 1 argument");
        return false;
    }
    out = sp_string_new(x->arena);
    if (out == NULL) {
        sp_diag_set(x->diag, SP_ERR_OUT_OF_MEMORY, x->line, x->col,
                    "budget d'arene epuise (json_stringify)");
        return false;
    }
    w.arena = x->arena;
    w.out = out;
    if (!json_write_value(&w, x->args[0], 0, &nodes, x)) {
        return false;
    }
    *x->out = sp_value_string(out);
    return true;
}

/* exit(code) -> nil : sortie immédiate du processus (code 0..255). */
static bool fn_exit(SpBuiltinCtx *x)
{
    int64_t code = 0;

    if (x->argc >= 1 && !sp_value_as_int(x->args[0], &code)) {
        sp_diag_set(x->diag, SP_ERR_TYPE, x->line, x->col,
                    "exit attend un entier");
        return false;
    }
    if (code < 0) {
        code = 0;
    }
    fflush(stdout);
    fflush(stderr);
    _exit((int)(code & 0xff));
}

/* env(name) -> String : valeur de la variable d'environnement ("" si absente). */
static bool fn_env(SpBuiltinCtx *x)
{
    SpString *name = NULL;
    const char *value;
    SpString *out = NULL;
    char nbuf[256];
    size_t i;

    if (x->argc < 1 || !sp_value_as_string(x->args[0], &name) ||
        name == NULL) {
        sp_diag_set(x->diag, SP_ERR_TYPE, x->line, x->col,
                    "env attend une String (nom)");
        return false;
    }
    if (name->len >= sizeof(nbuf)) {
        sp_diag_set(x->diag, SP_ERR_LIMIT, x->line, x->col,
                    "env: nom de variable trop long");
        return false;
    }
    for (i = 0; i < name->len; i++) {
        if (name->bytes[i] == '\0') {
            sp_diag_set(x->diag, SP_ERR_TYPE, x->line, x->col,
                        "env: nom de variable contient NUL");
            return false;
        }
        nbuf[i] = name->bytes[i];
    }
    nbuf[name->len] = '\0';
    value = getenv(nbuf);
    if (value == NULL) {
        if (!sp_string_from_bytes(x->arena, "", 0, &out)) {
            sp_diag_set(x->diag, SP_ERR_OUT_OF_MEMORY, x->line, x->col,
                        "budget d'arene epuise (env)");
            return false;
        }
        *x->out = sp_value_string(out);
        return true;
    }
    if (!sp_string_from_bytes(x->arena, value, strlen(value), &out)) {
        sp_diag_set(x->diag, SP_ERR_OUT_OF_MEMORY, x->line, x->col,
                    "budget d'arene epuise (env)");
        return false;
    }
    *x->out = sp_value_string(out);
    return true;
}

/* actor_drain() -> nil : exécute maintenant tous les acteurs prêts
 * (scheduler coopératif), ex. pour traiter les gestionnaires de
 * connexion spawned depuis la boucle principale. Un crash d'acteur
 * propage le diagnostic du premier crash. */
static bool fn_actor_drain(SpBuiltinCtx *x)
{
    SpSchedStatus s;

    if (x->actors == NULL) {
        sp_diag_set(x->diag, SP_ERR_UNSUPPORTED, x->line, x->col,
                    "actor_drain hors feature Actor");
        return false;
    }
    s = sp_scheduler_run(x->actors, sp_actor_step);
    if (s == SP_SCHED_CRASH) {
        if (!x->diag->has_error) {
            *x->diag = x->actors->first_crash_diag;
        }
        return false;
    }
    if (s == SP_SCHED_LIMIT) {
        sp_diag_set(x->diag, SP_ERR_LIMIT, x->line, x->col,
                    "acteur bloque ou tours max du scheduler atteints");
        return false;
    }
    *x->out = sp_value_nil();
    return true;
}

/* ---------------------------------------------------------------- */
/* Builtins Actor (CP-20, docs/grammar.md §8)                        */
/* ---------------------------------------------------------------- */

/* actor_spawn("NomClasse", "methode") -> handle (entier). */
static bool fn_actor_spawn(SpBuiltinCtx *x)
{
    SpString *cls = NULL;
    SpString *mth = NULL;
    SpActor *a;
    SpVm *sup;
    char cls_buf[SP_ACTOR_NAME_MAX];
    char mth_buf[SP_ACTOR_NAME_MAX];

    if (x->actors == NULL || x->actors->supervisor_vm == NULL) {
        sp_diag_set(x->diag, SP_ERR_UNSUPPORTED, x->line, x->col,
                    "actor_spawn hors feature Actor");
        return false;
    }
    if (!sp_value_as_string(x->args[0], &cls) ||
        !sp_value_as_string(x->args[1], &mth) || cls == NULL ||
        mth == NULL || cls->len >= sizeof(cls_buf) ||
        mth->len >= sizeof(mth_buf)) {
        sp_diag_set(x->diag, SP_ERR_TYPE, x->line, x->col,
                    "actor_spawn attend deux chaines (classe, methode)");
        return false;
    }
    memcpy(cls_buf, cls->bytes, cls->len);
    cls_buf[cls->len] = '\0';
    memcpy(mth_buf, mth->bytes, mth->len);
    mth_buf[mth->len] = '\0';
    sup = x->actors->supervisor_vm;
    a = sp_actor_spawn(x->actors, &sup->opts, sup->source_path, cls_buf,
                       mth_buf);
    if (a == NULL) {
        sp_diag_set(x->diag, SP_ERR_LIMIT, x->line, x->col,
                    "nombre max d'acteurs atteint (max %zu)",
                    SP_ACTOR_MAX);
        return false;
    }
    *x->out = sp_value_int((int64_t)a->id);
    return true;
}

/* actor_send(h, value) -> nil : deep-copy de value dans la mailbox de
 * l'acteur h (jamais de pointeur partagé entre arènes). */
static bool fn_actor_send(SpBuiltinCtx *x)
{
    int64_t h = 0;
    SpActor *target;
    SpValue copy;
    SpCopyStatus st;

    if (x->actors == NULL) {
        sp_diag_set(x->diag, SP_ERR_UNSUPPORTED, x->line, x->col,
                    "actor_send hors feature Actor");
        return false;
    }
    if (!sp_value_as_int(x->args[0], &h) || h <= 0) {
        sp_diag_set(x->diag, SP_ERR_TYPE, x->line, x->col,
                    "actor_send attend un handle d'acteur (entier > 0)");
        return false;
    }
    target = sp_registry_get(&x->actors->reg, (SpActorId)h);
    if (target == NULL || target->state != SP_ACTOR_RUNNING) {
        sp_diag_set(x->diag, SP_ERR_ACTOR_DEAD, x->line, x->col,
                    "acteur %lld termine ou inconnu", (long long)h);
        return false;
    }
    /* CP-57 phase 2 : deep-copy dans l'arène JEUNE de la cible. */
    st = sp_value_deep_copy(&target->young, x->args[1], 0, &copy);
    if (st == SP_COPY_OOM) {
        sp_diag_set(x->diag, SP_ERR_OUT_OF_MEMORY, x->line, x->col,
                    "budget d'arene de l'acteur epuise (copie du message)");
        return false;
    }
    if (st == SP_COPY_DEPTH) {
        sp_diag_set(x->diag, SP_ERR_LIMIT, x->line, x->col,
                    "profondeur max de copie de message atteinte (%zu)",
                    SP_COPY_DEPTH_MAX);
        return false;
    }
    if (st != SP_COPY_OK) {
        sp_diag_set(x->diag, SP_ERR_UNSUPPORTED, x->line, x->col,
                    "les objets/classes ne passent pas entre acteurs "
                    "(deep-copy uniquement)");
        return false;
    }
    if (!sp_mailbox_push(&target->mailbox, copy)) {
        sp_diag_set(x->diag, SP_ERR_MAILBOX_FULL, x->line, x->col,
                    "mailbox de l'acteur %lld pleine (max %zu)",
                    (long long)h, SP_MAILBOX_CAP);
        return false;
    }
    *x->out = sp_value_nil();
    return true;
}

/* actor_receive() -> message : dépile la mailbox de l'acteur courant. */
static bool fn_actor_receive(SpBuiltinCtx *x)
{
    if (x->current_actor == NULL) {
        sp_diag_set(x->diag, SP_ERR_UNSUPPORTED, x->line, x->col,
                    "actor_receive uniquement dans un acteur");
        return false;
    }
    if (!sp_mailbox_pop(&x->current_actor->mailbox, x->out)) {
        sp_diag_set(x->diag, SP_ERR_LIMIT, x->line, x->col,
                    "mailbox de l'acteur vide (receive bloquant)");
        return false;
    }
    /* CP-57 phase 2 : promotion du message de l'arène JEUNE vers
     * l'arène principale (vieille) de l'acteur — la valeur retournée
     * reste valide après le recyclage de l'arène jeune. Les scalaires
     * sont copiés par valeur (aucune allocation). */
    {
        SpValue promoted;
        SpCopyStatus st = sp_value_deep_copy(&x->current_actor->vm.arena,
                                             *x->out, 0, &promoted);
        if (st == SP_COPY_OOM) {
            sp_diag_set(x->diag, SP_ERR_OUT_OF_MEMORY, x->line, x->col,
                        "budget d'arene de l'acteur epuise (promotion "
                        "du message)");
            return false;
        }
        if (st != SP_COPY_OK) {
            sp_diag_set(x->diag, SP_ERR_UNSUPPORTED, x->line, x->col,
                        "message non copiable (interne)");
            return false;
        }
        *x->out = promoted;
    }
    return true;
}

/* CP-50 — actor_memory_used(handle) -> octets utilisés par l'arène
 * PRIVÉE de l'acteur (le pool partagé superviseur n'est pas compté,
 * DISCOVERY.md §24.6). Handle invalide -> SP_ERR_NAME. */
static bool fn_actor_memory_used(SpBuiltinCtx *x)
{
    int64_t h;
    SpActor *a;

    if (x->actors == NULL ||
        !sp_value_as_int(x->args[0], &h) || h < 0) {
        sp_diag_set(x->diag, SP_ERR_TYPE, x->line, x->col,
                    "actor_memory_used attend un handle d'acteur (entier)");
        return false;
    }
    a = sp_registry_get(&x->actors->reg, (SpActorId)h);
    if (a == NULL) {
        sp_diag_set(x->diag, SP_ERR_NAME, x->line, x->col,
                    "handle d'acteur inconnu : %lld", (long long)h);
        return false;
    }
    *x->out = sp_value_int((int64_t)sp_arena_used_bytes(&a->vm.arena));
    return true;
}

/* CP-57 phase 2 — actor_gc_cycles(handle) -> cycles GC de l'arène
 * jeune de l'acteur (recyclages effectués au tour scheduler). */
static bool fn_actor_gc_cycles(SpBuiltinCtx *x)
{
    int64_t h;
    SpActor *a;

    if (x->actors == NULL ||
        !sp_value_as_int(x->args[0], &h) || h < 0) {
        sp_diag_set(x->diag, SP_ERR_TYPE, x->line, x->col,
                    "actor_gc_cycles attend un handle d'acteur (entier)");
        return false;
    }
    a = sp_registry_get(&x->actors->reg, (SpActorId)h);
    if (a == NULL) {
        sp_diag_set(x->diag, SP_ERR_NAME, x->line, x->col,
                    "handle d'acteur inconnu : %lld", (long long)h);
        return false;
    }
    *x->out = sp_value_int((int64_t)a->gc_cycles);
    return true;
}

/* CP-57 phase 2 — actor_gc_freed_bytes(handle) -> octets recyclés au
 * total par les cycles GC de l'arène jeune de l'acteur. */
static bool fn_actor_gc_freed_bytes(SpBuiltinCtx *x)
{
    int64_t h;
    SpActor *a;

    if (x->actors == NULL ||
        !sp_value_as_int(x->args[0], &h) || h < 0) {
        sp_diag_set(x->diag, SP_ERR_TYPE, x->line, x->col,
                    "actor_gc_freed_bytes attend un handle d'acteur "
                    "(entier)");
        return false;
    }
    a = sp_registry_get(&x->actors->reg, (SpActorId)h);
    if (a == NULL) {
        sp_diag_set(x->diag, SP_ERR_NAME, x->line, x->col,
                    "handle d'acteur inconnu : %lld", (long long)h);
        return false;
    }
    *x->out = sp_value_int((int64_t)a->gc_freed_bytes);
    return true;
}

/* CP-54 (step 2) — acteur-processus : fork-per-actor façon GCOS 8.
 * actor_fork() -> pid (>0, parent) ou 0 (enfant) ; l'enfant partage le
 * code par COW et communique par socketpair (g_fork_fd). */
static int g_fork_parent_fd = -1;
static int g_fork_child_fd = -1;
/* CP-55 : table pid -> socketpair (supervision multi-workers). */
#define SP_FORK_MAX 64
static struct {
    pid_t pid;
    int fd;
} g_fork_tab[SP_FORK_MAX];

static int fork_tab_add(pid_t pid, int fd)
{
    size_t i;
    for (i = 0; i < SP_FORK_MAX; i++) {
        if (g_fork_tab[i].pid == 0) {
            g_fork_tab[i].pid = pid;
            g_fork_tab[i].fd = fd;
            return 0;
        }
    }
    return -1;
}

static int fork_tab_fd(pid_t pid)
{
    size_t i;
    for (i = 0; i < SP_FORK_MAX; i++) {
        if (g_fork_tab[i].pid == pid) {
            return g_fork_tab[i].fd;
        }
    }
    return -1;
}

/* ferme la socketpair du parent et retire le pid de la table (enfant mort). */
static void fork_tab_close_remove(pid_t pid)
{
    size_t i;
    for (i = 0; i < SP_FORK_MAX; i++) {
        if (g_fork_tab[i].pid == pid) {
            if (g_fork_tab[i].fd >= 0) {
                (void)close(g_fork_tab[i].fd);
            }
            g_fork_tab[i].pid = 0;
            g_fork_tab[i].fd = -1;
            return;
        }
    }
}

static bool fork_write_all(int fd, const void *buf, size_t len)
{
    const char *p = buf;
    while (len > 0) {
        ssize_t n = write(fd, p, len);
        if (n <= 0) {
            if (errno == EINTR) {
                continue;
            }
            return false;
        }
        p += n;
        len -= (size_t)n;
    }
    return true;
}

static bool fork_read_all(int fd, void *buf, size_t len)
{
    char *p = buf;
    while (len > 0) {
        ssize_t n = read(fd, p, len);
        if (n <= 0) {
            if (errno == EINTR) {
                continue;
            }
            return false;
        }
        p += n;
        len -= (size_t)n;
    }
    return true;
}

/* Sérialise une valeur (nil/int/string) : 1 octet de tag + payload. */
static bool fork_send_value(int fd, SpValue v, SpArena *a)
{
    char tag;
    if (v.tag == SP_VAL_NIL) {
        tag = 'N';
        return fork_write_all(fd, &tag, 1);
    }
    if (v.tag == SP_VAL_INT) {
        int64_t n = v.as.integer;
        tag = 'I';
        return fork_write_all(fd, &tag, 1) &&
               fork_write_all(fd, &n, sizeof(n));
    }
    if (v.tag == SP_VAL_STRING && v.as.string != NULL) {
        SpString *s = v.as.string;
        uint32_t len = (uint32_t)s->len;
        tag = 'S';
        return fork_write_all(fd, &tag, 1) &&
               fork_write_all(fd, &len, sizeof(len)) &&
               fork_write_all(fd, s->bytes, s->len);
    }
    (void)a;
    return false;
}

static bool fork_recv_value(int fd, SpArena *a, SpValue *out)
{
    char tag;
    if (!fork_read_all(fd, &tag, 1)) {
        return false;
    }
    if (tag == 'N') {
        *out = sp_value_nil();
        return true;
    }
    if (tag == 'I') {
        int64_t n;
        if (!fork_read_all(fd, &n, sizeof(n))) {
            return false;
        }
        *out = sp_value_int(n);
        return true;
    }
    if (tag == 'S') {
        uint32_t len;
        SpString *s = NULL;
        if (!fork_read_all(fd, &len, sizeof(len)) ||
            len > SP_MAX_STRING_BYTES) {
            return false;
        }
        /* lit directement dans l'arène via buffer temporaire */
        {
            char *buf = sp_arena_alloc(a, len == 0 ? 1 : len);
            if (buf == NULL) {
                return false;
            }
            if (len > 0 && !fork_read_all(fd, buf, len)) {
                return false;
            }
            if (!sp_string_from_bytes(a, buf, len, &s)) {
                return false;
            }
        }
        *out = sp_value_string(s);
        return true;
    }
    return false;
}

/* actor_fork() -> pid (parent) / 0 (enfant). */
static bool fn_actor_fork(SpBuiltinCtx *x)
{
    int sv[2];
    pid_t pid;

    if (socketpair(AF_UNIX, SOCK_STREAM, 0, sv) != 0) {
        sp_diag_set(x->diag, SP_ERR_IO, x->line, x->col,
                    "socketpair() a echoue : %s", strerror(errno));
        return false;
    }
    /* évite que l'enfant ne re-affiche le tampon stdout hérité */
    (void)fflush(stdout);
    (void)fflush(stderr);
    pid = fork();
    if (pid < 0) {
        sp_diag_set(x->diag, SP_ERR_IO, x->line, x->col,
                    "fork() a echoue : %s", strerror(errno));
        (void)close(sv[0]);
        (void)close(sv[1]);
        return false;
    }
    if (pid == 0) {
        /* enfant : fd dédié, le parent ferme sv[0] côté enfant.
         * Remet les handlers de signal au défaut : le parent enregistre
         * SIGTERM/SIGINT (shutdown) et SIGHUP (hot_restart) dès la 1re
         * visite du script — un enfant qui hérite ces handlers ne peut
         * pas être arrêté par un SIGTERM (il continue la sync jusqu'au bout).
         * L'enfant est un worker brut : il doit mourir sur SIGTERM/SIGINT. */
        (void)signal(SIGTERM, SIG_DFL);
        (void)signal(SIGINT, SIG_DFL);
        (void)signal(SIGHUP, SIG_DFL);
        (void)close(sv[0]);
        g_fork_child_fd = sv[1];
        *x->out = sp_value_int(0);
        return true;
    }
    (void)close(sv[1]);
    g_fork_parent_fd = sv[0];
    if (fork_tab_add(pid, sv[0]) != 0) {
        sp_diag_set(x->diag, SP_ERR_LIMIT, x->line, x->col,
                    "table fork pleine (max %d)", SP_FORK_MAX);
        return false;
    }
    *x->out = sp_value_int((int64_t)pid);
    return true;
}

/* actor_fork_send(pid, valeur) -> nil (parent -> enfant). */
static bool fn_actor_fork_send(SpBuiltinCtx *x)
{
    int64_t h;
    int fd;
    if (!sp_value_as_int(x->args[0], &h) || h <= 0) {
        sp_diag_set(x->diag, SP_ERR_TYPE, x->line, x->col,
                    "actor_fork_send attend un pid > 0 (parent uniquement)");
        return false;
    }
    fd = fork_tab_fd((pid_t)h);
    if (fd < 0) {
        fd = g_fork_parent_fd; /* repli mono-worker */
    }
    if (fd < 0 || !fork_send_value(fd, x->args[1], x->arena)) {
        sp_diag_set(x->diag, SP_ERR_IO, x->line, x->col,
                    "actor_fork_send : ecriture socketpair echouee");
        return false;
    }
    *x->out = sp_value_nil();
    return true;
}

/* actor_fork_receive() -> valeur (lit la socketpair, parent ou enfant). */
static bool fn_actor_fork_receive(SpBuiltinCtx *x)
{
    int fd = g_fork_child_fd >= 0 ? g_fork_child_fd : g_fork_parent_fd;
    if (fd < 0) {
        sp_diag_set(x->diag, SP_ERR_UNSUPPORTED, x->line, x->col,
                    "actor_fork_receive : aucun acteur fork actif");
        return false;
    }
    if (!fork_recv_value(fd, x->arena, x->out)) {
        sp_diag_set(x->diag, SP_ERR_IO, x->line, x->col,
                    "actor_fork_receive : lecture socketpair echouee (EOF ?)");
        return false;
    }
    return true;
}

/* CP-55 : actor_fork_recv(pid) -> valeur (parent : socketpair du worker). */
static bool fn_actor_fork_recv(SpBuiltinCtx *x)
{
    int64_t h;
    int fd;
    if (!sp_value_as_int(x->args[0], &h) || h <= 0) {
        sp_diag_set(x->diag, SP_ERR_TYPE, x->line, x->col,
                    "actor_fork_recv attend un pid > 0");
        return false;
    }
    fd = fork_tab_fd((pid_t)h);
    if (fd < 0) {
        sp_diag_set(x->diag, SP_ERR_NAME, x->line, x->col,
                    "pid inconnu : %lld", (long long)h);
        return false;
    }
    if (!fork_recv_value(fd, x->arena, x->out)) {
        sp_diag_set(x->diag, SP_ERR_IO, x->line, x->col,
                    "actor_fork_recv : lecture echouee (EOF ?)");
        return false;
    }
    return true;
}

/* actor_fork_reply(valeur) -> nil (enfant -> parent). */
static bool fn_actor_fork_reply(SpBuiltinCtx *x)
{
    if (g_fork_child_fd < 0) {
        sp_diag_set(x->diag, SP_ERR_UNSUPPORTED, x->line, x->col,
                    "actor_fork_reply : enfant fork uniquement");
        return false;
    }
    if (!fork_send_value(g_fork_child_fd, x->args[0], x->arena)) {
        sp_diag_set(x->diag, SP_ERR_IO, x->line, x->col,
                    "actor_fork_reply : ecriture echouee");
        return false;
    }
    *x->out = sp_value_nil();
    return true;
}

/* actor_fork_wait(pid) -> code de sortie (parent). */
static bool fn_actor_fork_wait(SpBuiltinCtx *x)
{
    int64_t h;
    int status = 0;
    if (!sp_value_as_int(x->args[0], &h) || h <= 0) {
        sp_diag_set(x->diag, SP_ERR_TYPE, x->line, x->col,
                    "actor_fork_wait attend un pid > 0");
        return false;
    }
    if (waitpid((pid_t)h, &status, 0) < 0) {
        sp_diag_set(x->diag, SP_ERR_IO, x->line, x->col,
                    "waitpid(%lld) a echoue : %s", (long long)h,
                    strerror(errno));
        return false;
    }
    fork_tab_close_remove((pid_t)h);
    *x->out = sp_value_int(WIFEXITED(status) ? WEXITSTATUS(status) : 128);
    return true;
}

/* CP-55 : actor_fork_check(pid) -> -1 si l'enfant tourne encore, sinon
 * son code de sortie (waitpid WNOHANG, non bloquant — pour la boucle de
 * supervision). */
static bool fn_actor_fork_check(SpBuiltinCtx *x)
{
    int64_t h;
    int status = 0;
    pid_t r;
    if (!sp_value_as_int(x->args[0], &h) || h <= 0) {
        sp_diag_set(x->diag, SP_ERR_TYPE, x->line, x->col,
                    "actor_fork_check attend un pid > 0");
        return false;
    }
    r = waitpid((pid_t)h, &status, WNOHANG);
    if (r == 0) {
        *x->out = sp_value_int(-1);
        return true;
    }
    if (r < 0) {
        *x->out = sp_value_int(-2); /* plus de tel enfant (déjà récolté) */
        return true;
    }
    fork_tab_close_remove((pid_t)h);
    *x->out = sp_value_int(WIFEXITED(status) ? WEXITSTATUS(status) : 128);
    return true;
}

/* CP-55 : actor_fork_kill(pid) -> nil : SIGTERM (arrêt gracieux, base
 * du hot restart). */
static bool fn_actor_fork_kill(SpBuiltinCtx *x)
{
    int64_t h;
    if (!sp_value_as_int(x->args[0], &h) || h <= 0) {
        sp_diag_set(x->diag, SP_ERR_TYPE, x->line, x->col,
                    "actor_fork_kill attend un pid > 0");
        return false;
    }
    if (kill((pid_t)h, SIGTERM) != 0) {
        sp_diag_set(x->diag, SP_ERR_IO, x->line, x->col,
                    "kill(%lld) a echoue : %s", (long long)h,
                    strerror(errno));
        return false;
    }
    *x->out = sp_value_nil();
    return true;
}

/* actor_fork_exit(code) -> ne retourne jamais (enfant). */
static bool fn_actor_fork_exit(SpBuiltinCtx *x)
{
    int64_t code = 0;
    if (!sp_value_as_int(x->args[0], &code)) {
        code = 0;
    }
    if (g_fork_child_fd >= 0) {
        (void)close(g_fork_child_fd);
    }
    fflush(stdout);
    fflush(stderr);
    _exit((int)(code & 0xff));
}

/* ---------------------------------------------------------------- */
/* Table unique                                                      */
/* ---------------------------------------------------------------- */

    /* CP-75 : arguments CLI du programme (args()). */
static int g_prog_argc = 0;
static char **g_prog_argv = NULL;

void sp_builtins_set_args(int argc, char **argv)
{
    g_prog_argc = argc;
    g_prog_argv = argv;
}

/* CP-75 : args() -> Array de String (arguments après le script). */
static bool fn_args(SpBuiltinCtx *x)
{
    SpArray *out = sp_array_new(x->arena);
    int i;

    if (out == NULL) {
        sp_diag_set(x->diag, SP_ERR_OUT_OF_MEMORY, x->line, x->col,
                    "budget d'arene epuise (args)");
        return false;
    }
    for (i = 0; i < g_prog_argc; i++) {
        SpString *s = NULL;

        if (!sp_string_from_bytes(x->arena, g_prog_argv[i],
                                  strlen(g_prog_argv[i]), &s) ||
            !sp_array_push(x->arena, out, sp_value_string(s))) {
            sp_diag_set(x->diag, SP_ERR_OUT_OF_MEMORY, x->line, x->col,
                        "budget d'arene epuise (args)");
            return false;
        }
    }
    *x->out = sp_value_array(out);
    return true;
}

/* CP-75 : list_dir(path) -> Array de String (noms, sans . et ..). */
static bool fn_list_dir(SpBuiltinCtx *x)
{
    SpString *path = NULL;
    char pbuf[4096];
    DIR *d;
    struct dirent *de;
    SpArray *out;

    if (!sp_value_as_string(x->args[0], &path) || path == NULL) {
        sp_diag_set(x->diag, SP_ERR_TYPE, x->line, x->col,
                    "list_dir attend une chaine (chemin)");
        return false;
    }
    if (path->len >= sizeof(pbuf)) {
        sp_diag_set(x->diag, SP_ERR_LIMIT, x->line, x->col,
                    "chemin trop long (list_dir)");
        return false;
    }
    memcpy(pbuf, path->bytes, path->len);
    pbuf[path->len] = '\0';
    d = opendir(pbuf);
    if (d == NULL) {
        sp_diag_set(x->diag, SP_ERR_IO, x->line, x->col,
                    "list_dir: dossier introuvable");
        return false;
    }
    out = sp_array_new(x->arena);
    if (out == NULL) {
        (void)closedir(d);
        sp_diag_set(x->diag, SP_ERR_OUT_OF_MEMORY, x->line, x->col,
                    "budget d'arene epuise (list_dir)");
        return false;
    }
    while ((de = readdir(d)) != NULL) {
        SpString *s = NULL;

        if (strcmp(de->d_name, ".") == 0 || strcmp(de->d_name, "..") == 0) {
            continue;
        }
        if (!sp_string_from_bytes(x->arena, de->d_name, strlen(de->d_name),
                                  &s) ||
            !sp_array_push(x->arena, out, sp_value_string(s))) {
            (void)closedir(d);
            sp_diag_set(x->diag, SP_ERR_OUT_OF_MEMORY, x->line, x->col,
                        "budget d'arene epuise (list_dir)");
            return false;
        }
    }
    (void)closedir(d);
    *x->out = sp_value_array(out);
    return true;
}

/* CP-75 : read_line() -> String sans '\n', ou nil à EOF (stdin). */
static bool fn_read_line(SpBuiltinCtx *x)
{
    char buf[4096];
    size_t n;
    SpString *s = NULL;

    if (fgets(buf, sizeof(buf), stdin) == NULL) {
        *x->out = sp_value_nil();
        return true;
    }
    n = strlen(buf);
    if (n > 0 && buf[n - 1] == '\n') {
        buf[n - 1] = '\0';
        n--;
    }
    if (!sp_string_from_bytes(x->arena, buf, n, &s)) {
        sp_diag_set(x->diag, SP_ERR_OUT_OF_MEMORY, x->line, x->col,
                    "budget d'arene epuise (read_line)");
        return false;
    }
    *x->out = sp_value_string(s);
    return true;
}

/* ---------------------------------------------------------------- */
/* CP-76 : builtins crypto vendored (DISCOVERY.md §44)               */
/* ---------------------------------------------------------------- */

static const char HEXD[] = "0123456789abcdef";

static bool hex_encode(SpArena *a, const uint8_t *in, size_t n, SpString **out)
{
    char *buf = sp_arena_alloc(a, n * 2 + 1);
    size_t i;

    if (buf == NULL) {
        return false;
    }
    for (i = 0; i < n; i++) {
        buf[i * 2] = HEXD[in[i] >> 4];
        buf[i * 2 + 1] = HEXD[in[i] & 0x0fu];
    }
    return sp_string_from_bytes(a, buf, n * 2, out);
}

static int hex_val(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

/* décode n*2 caractères hex -> n octets ; retour 0 = OK */
static int hex_decode(const char *in, size_t in_len, uint8_t *out, size_t n)
{
    size_t i;

    if (in_len != n * 2) {
        return -1;
    }
    for (i = 0; i < n; i++) {
        int hi = hex_val(in[i * 2]);
        int lo = hex_val(in[i * 2 + 1]);
        if (hi < 0 || lo < 0) {
            return -1;
        }
        out[i] = (uint8_t)((hi << 4) | lo);
    }
    return 0;
}

static bool arg_string(SpBuiltinCtx *x, size_t i, SpString **out)
{
    return sp_value_as_string(x->args[i], out);
}

/* sha256_hex(s) -> String 64 hex */
static bool fn_sha256_hex(SpBuiltinCtx *x)
{
    SpString *s = NULL;
    uint8_t d[32];

    if (!arg_string(x, 0, &s)) {
        sp_diag_set(x->diag, SP_ERR_TYPE, x->line, x->col,
                    "sha256_hex attend une String");
        return false;
    }
    sp_sha256((const uint8_t *)s->bytes, s->len, d);
    if (!hex_encode(x->arena, d, 32, &s)) {
        sp_diag_set(x->diag, SP_ERR_OUT_OF_MEMORY, x->line, x->col,
                    "budget d'arene epuise (sha256_hex)");
        return false;
    }
    *x->out = sp_value_string(s);
    return true;
}

/* pbkdf2_sha256_hex(pwd, salt, iterations, dklen) -> String hex */
static bool fn_pbkdf2_sha256_hex(SpBuiltinCtx *x)
{
    SpString *pwd = NULL, *salt = NULL;
    int64_t iter, dklen;
    uint8_t *dk = NULL;

    if (!arg_string(x, 0, &pwd) || !arg_string(x, 1, &salt) ||
        !sp_value_as_int(x->args[2], &iter) ||
        !sp_value_as_int(x->args[3], &dklen)) {
        sp_diag_set(x->diag, SP_ERR_TYPE, x->line, x->col,
                    "pbkdf2_sha256_hex attend (String, String, int, int)");
        return false;
    }
    if (iter < 1 || iter > 10000000 || dklen < 1 || dklen > 64) {
        sp_diag_set(x->diag, SP_ERR_LIMIT, x->line, x->col,
                    "pbkdf2_sha256_hex: 1 <= iterations <= 10000000, 1 <= dklen <= 64");
        return false;
    }
    dk = sp_arena_alloc(x->arena, (size_t)dklen);
    if (dk == NULL) {
        sp_diag_set(x->diag, SP_ERR_OUT_OF_MEMORY, x->line, x->col,
                    "budget d'arene epuise (pbkdf2)");
        return false;
    }
    sp_pbkdf2_hmac_sha256((const uint8_t *)pwd->bytes, pwd->len,
                         (const uint8_t *)salt->bytes, salt->len,
                         (uint32_t)iter, dk, (size_t)dklen);
    {
        SpString *hex = NULL;
        if (!hex_encode(x->arena, dk, (size_t)dklen, &hex)) {
            sp_diag_set(x->diag, SP_ERR_OUT_OF_MEMORY, x->line, x->col,
                        "budget d'arene epuise (pbkdf2 hex)");
            return false;
        }
        *x->out = sp_value_string(hex);
    }
    return true;
}

#define SP_PBKDF2_ITER_DEFAULT 600000
#define SP_PBKDF2_SALT_LEN 16
#define SP_PBKDF2_DK_LEN 32

/* hash_password(pwd) -> "pbkdf2$<iter>$<salt_hex>$<dk_hex>" */
static bool fn_hash_password(SpBuiltinCtx *x)
{
    SpString *pwd = NULL, *out = NULL;
    uint8_t salt[SP_PBKDF2_SALT_LEN];
    uint8_t dk[SP_PBKDF2_DK_LEN];
    SpString *salt_hex = NULL, *dk_hex = NULL;
    char hdr[32];
    int hdr_len;

    if (!arg_string(x, 0, &pwd)) {
        sp_diag_set(x->diag, SP_ERR_TYPE, x->line, x->col,
                    "hash_password attend une String");
        return false;
    }
    if (sp_csprng_bytes(salt, sizeof(salt)) != 0) {
        sp_diag_set(x->diag, SP_ERR_IO, x->line, x->col,
                    "CSPRNG indisponible (hash_password)");
        return false;
    }
    sp_pbkdf2_hmac_sha256((const uint8_t *)pwd->bytes, pwd->len,
                         salt, sizeof(salt), SP_PBKDF2_ITER_DEFAULT,
                         dk, sizeof(dk));
    if (!hex_encode(x->arena, salt, sizeof(salt), &salt_hex) ||
        !hex_encode(x->arena, dk, sizeof(dk), &dk_hex)) {
        sp_diag_set(x->diag, SP_ERR_OUT_OF_MEMORY, x->line, x->col,
                    "budget d'arene epuise (hash_password)");
        return false;
    }
    hdr_len = snprintf(hdr, sizeof(hdr), "pbkdf2$%d$", SP_PBKDF2_ITER_DEFAULT);
    if (hdr_len <= 0 || !sp_string_from_bytes(x->arena, hdr, (size_t)hdr_len, &out)) {
        sp_diag_set(x->diag, SP_ERR_OUT_OF_MEMORY, x->line, x->col,
                    "budget d'arene epuise (hash_password)");
        return false;
    }
    if (!sp_string_append(x->arena, out, salt_hex->bytes, salt_hex->len) ||
        !sp_string_append(x->arena, out, "$", 1) ||
        !sp_string_append(x->arena, out, dk_hex->bytes, dk_hex->len)) {
        sp_diag_set(x->diag, SP_ERR_OUT_OF_MEMORY, x->line, x->col,
                    "budget d'arene epuise (hash_password)");
        return false;
    }
    *x->out = sp_value_string(out);
    return true;
}

/* verify_password(pwd, stored) -> bool ; comparaison en temps constant */
static bool fn_verify_password(SpBuiltinCtx *x)
{
    SpString *pwd = NULL, *stored = NULL;
    const char *p;
    size_t n, pos = 0;
    long iter;
    uint8_t salt[64], dk[64];
    size_t salt_len, dk_len;
    uint8_t calc[64];
    uint8_t diff = 0;
    unsigned i;

    if (!arg_string(x, 0, &pwd) || !arg_string(x, 1, &stored)) {
        sp_diag_set(x->diag, SP_ERR_TYPE, x->line, x->col,
                    "verify_password attend (String, String)");
        return false;
    }
    p = stored->bytes;
    n = stored->len;
    if (n < 8 || memcmp(p, "pbkdf2$", 7) != 0) {
        *x->out = sp_value_bool(false);
        return true;
    }
    pos = 7;
    {
        size_t start = pos;
        iter = 0;
        while (pos < n && p[pos] >= '0' && p[pos] <= '9') {
            iter = iter * 10 + (p[pos] - '0');
            pos++;
        }
        if (pos == start || pos >= n || p[pos] != '$') {
            *x->out = sp_value_bool(false);
            return true;
        }
        pos++;
    }
    if (iter < 1 || iter > 10000000) {
        *x->out = sp_value_bool(false);
        return true;
    }
    {
        size_t start = pos;
        while (pos < n && p[pos] != '$') {
            pos++;
        }
        salt_len = (pos - start) / 2;
        if (pos >= n || salt_len == 0 || salt_len > sizeof(salt) ||
            hex_decode(p + start, pos - start, salt, salt_len) != 0) {
            *x->out = sp_value_bool(false);
            return true;
        }
        pos++;
    }
    dk_len = n - pos;
    if (dk_len == 0 || dk_len > sizeof(dk) * 2 || dk_len % 2 != 0 ||
        hex_decode(p + pos, dk_len, dk, dk_len / 2) != 0) {
        *x->out = sp_value_bool(false);
        return true;
    }
    sp_pbkdf2_hmac_sha256((const uint8_t *)pwd->bytes, pwd->len,
                         salt, salt_len, (uint32_t)iter, calc, dk_len / 2);
    for (i = 0; i < dk_len / 2; i++) {
        diff |= (uint8_t)(calc[i] ^ dk[i]);
    }
    *x->out = sp_value_bool(diff == 0);
    return true;
}

/* aes256gcm_encrypt(key_hex, plaintext) -> "v1:<nonce_hex>:<ct+tag_hex>" */
static bool fn_aes256gcm_encrypt(SpBuiltinCtx *x)
{
    SpString *key = NULL, *pt = NULL, *out = NULL;
    uint8_t k[32], nonce[12];
    uint8_t *ct = NULL;
    SpString *nonce_hex = NULL, *body_hex = NULL;

    if (!arg_string(x, 0, &key) || !arg_string(x, 1, &pt)) {
        sp_diag_set(x->diag, SP_ERR_TYPE, x->line, x->col,
                    "aes256gcm_encrypt attend (key_hex, plaintext)");
        return false;
    }
    if (hex_decode(key->bytes, key->len, k, 32) != 0) {
        sp_diag_set(x->diag, SP_ERR_LIMIT, x->line, x->col,
                    "aes256gcm_encrypt: cle = 64 caracteres hex (32 octets)");
        return false;
    }
    if (sp_csprng_bytes(nonce, sizeof(nonce)) != 0) {
        sp_diag_set(x->diag, SP_ERR_IO, x->line, x->col,
                    "CSPRNG indisponible (aes256gcm_encrypt)");
        return false;
    }
    ct = sp_arena_alloc(x->arena, pt->len + 16);
    if (ct == NULL) {
        sp_diag_set(x->diag, SP_ERR_OUT_OF_MEMORY, x->line, x->col,
                    "budget d'arene epuise (aes256gcm_encrypt)");
        return false;
    }
    sp_aes256gcm_encrypt(k, nonce, (const uint8_t *)pt->bytes, pt->len,
                         ct, ct + pt->len);
    if (!hex_encode(x->arena, nonce, 12, &nonce_hex) ||
        !hex_encode(x->arena, ct, pt->len + 16, &body_hex) ||
        !sp_string_from_bytes(x->arena, "v1:", 3, &out)) {
        sp_diag_set(x->diag, SP_ERR_OUT_OF_MEMORY, x->line, x->col,
                    "budget d'arene epuise (aes256gcm_encrypt)");
        return false;
    }
    if (!sp_string_append(x->arena, out, nonce_hex->bytes, nonce_hex->len) ||
        !sp_string_append(x->arena, out, ":", 1) ||
        !sp_string_append(x->arena, out, body_hex->bytes, body_hex->len)) {
        sp_diag_set(x->diag, SP_ERR_OUT_OF_MEMORY, x->line, x->col,
                    "budget d'arene epuise (aes256gcm_encrypt)");
        return false;
    }
    *x->out = sp_value_string(out);
    return true;
}

/* aes256gcm_decrypt(key_hex, blob) -> String ou nil (tag invalide) */
static bool fn_aes256gcm_decrypt(SpBuiltinCtx *x)
{
    SpString *key = NULL, *blob = NULL;
    uint8_t k[32], nonce[12];
    const char *p;
    size_t n, pos, colon;
    uint8_t *body = NULL, *pt = NULL;
    size_t body_len;

    if (!arg_string(x, 0, &key) || !arg_string(x, 1, &blob)) {
        sp_diag_set(x->diag, SP_ERR_TYPE, x->line, x->col,
                    "aes256gcm_decrypt attend (key_hex, blob)");
        return false;
    }
    if (hex_decode(key->bytes, key->len, k, 32) != 0) {
        sp_diag_set(x->diag, SP_ERR_LIMIT, x->line, x->col,
                    "aes256gcm_decrypt: cle = 64 caracteres hex (32 octets)");
        return false;
    }
    p = blob->bytes;
    n = blob->len;
    if (n < 3 + 24 + 1 + 32 || memcmp(p, "v1:", 3) != 0) {
        *x->out = sp_value_nil();
        return true;
    }
    pos = 3;
    colon = pos;
    while (colon < n && p[colon] != ':') {
        colon++;
    }
    if (colon >= n || colon - pos != 24 ||
        hex_decode(p + pos, 24, nonce, 12) != 0) {
        *x->out = sp_value_nil();
        return true;
    }
    pos = colon + 1;
    body_len = (n - pos) / 2;
    if (body_len < 16 || (n - pos) % 2 != 0) {
        *x->out = sp_value_nil();
        return true;
    }
    body = sp_arena_alloc(x->arena, body_len);
    pt = sp_arena_alloc(x->arena, body_len - 16);
    if (body == NULL || pt == NULL) {
        sp_diag_set(x->diag, SP_ERR_OUT_OF_MEMORY, x->line, x->col,
                    "budget d'arene epuise (aes256gcm_decrypt)");
        return false;
    }
    if (hex_decode(p + pos, n - pos, body, body_len) != 0) {
        *x->out = sp_value_nil();
        return true;
    }
    if (sp_aes256gcm_decrypt(k, nonce, body, body_len - 16, body + body_len - 16,
                             pt) != 0) {
        *x->out = sp_value_nil();
        return true;
    }
    {
        SpString *s = NULL;
        if (!sp_string_from_bytes(x->arena, (const char *)pt, body_len - 16, &s)) {
            sp_diag_set(x->diag, SP_ERR_OUT_OF_MEMORY, x->line, x->col,
                        "budget d'arene epuise (aes256gcm_decrypt)");
            return false;
        }
        *x->out = sp_value_string(s);
    }
    return true;
}

/* random_bytes_hex(n) -> String 2n hex ; 1 <= n <= 1024 */
static bool fn_random_bytes_hex(SpBuiltinCtx *x)
{
    int64_t n;
    uint8_t *buf = NULL;

    if (!sp_value_as_int(x->args[0], &n) || n < 1 || n > 1024) {
        sp_diag_set(x->diag, SP_ERR_LIMIT, x->line, x->col,
                    "random_bytes_hex attend 1 <= n <= 1024");
        return false;
    }
    buf = sp_arena_alloc(x->arena, (size_t)n);
    if (buf == NULL || sp_csprng_bytes(buf, (size_t)n) != 0) {
        sp_diag_set(x->diag, SP_ERR_IO, x->line, x->col,
                    "CSPRNG indisponible (random_bytes_hex)");
        return false;
    }
    {
        SpString *s = NULL;
        if (!hex_encode(x->arena, buf, (size_t)n, &s)) {
            sp_diag_set(x->diag, SP_ERR_OUT_OF_MEMORY, x->line, x->col,
                        "budget d'arene epuise (random_bytes_hex)");
            return false;
        }
        *x->out = sp_value_string(s);
    }
    return true;
}

static const SpBuiltinInfo k_builtins[] = {
    /* sans récepteur (CP-08) */
    { "puts",  4, SP_RECV_NONE,   0, SIZE_MAX, fn_puts,  NULL },
    { "print", 5, SP_RECV_NONE,   0, SIZE_MAX, fn_print, NULL },
    /* CP-25 : p = alias de puts (pour écrire { |i| p(i) },
     * DISCOVERY.md §16.2 point 7) */
    { "p",     1, SP_RECV_NONE,   0, SIZE_MAX, fn_puts,  NULL },
    /* CP-25 : horloge monotone en ms — benchmark uniquement */
    { "clock_ms", 8, SP_RECV_NONE, 0, 0, fn_clock_ms, NULL },
    /* CP-45 : read_file(path) -> contenu brut (fichiers statiques www) */
    { "read_file", 9, SP_RECV_NONE, 1, 1, fn_read_file, NULL },
/* CP-74 : require "path" — chargement de fichier (require-once) */
    { "require",   7, SP_RECV_NONE, 1, 1, fn_require,   NULL },
    /* CP-75 : CLI — args du programme, listage dossier, lecture stdin */
    { "args",      4, SP_RECV_NONE, 0, 0, fn_args,      NULL },
    { "list_dir",  8, SP_RECV_NONE, 1, 1, fn_list_dir,  NULL },
    { "read_line", 9, SP_RECV_NONE, 0, 0, fn_read_line, NULL },
    /* CP-76 : crypto vendored (DISCOVERY.md §44) */
    { "sha256_hex", 10, SP_RECV_NONE, 1, 1, fn_sha256_hex, NULL },
    { "pbkdf2_sha256_hex", 17, SP_RECV_NONE, 4, 4, fn_pbkdf2_sha256_hex, NULL },
    { "hash_password", 13, SP_RECV_NONE, 1, 1, fn_hash_password, NULL },
    { "verify_password", 15, SP_RECV_NONE, 2, 2, fn_verify_password, NULL },
    { "aes256gcm_encrypt", 17, SP_RECV_NONE, 2, 2, fn_aes256gcm_encrypt, NULL },
    { "aes256gcm_decrypt", 17, SP_RECV_NONE, 2, 2, fn_aes256gcm_decrypt, NULL },
    { "random_bytes_hex", 16, SP_RECV_NONE, 1, 1, fn_random_bytes_hex, NULL },
    /* CP-59 : écriture binaire (persistance, DISCOVERY.md §29) */
    { "write_file",  10, SP_RECV_NONE, 2, 2, fn_write_file,  NULL },
    { "append_file", 11, SP_RECV_NONE, 2, 2, fn_append_file, NULL },
    /* CP-60 : conversion Float (IEEE 754 binary64) */
    { "float", 5, SP_RECV_NONE, 1, 1, fn_float, NULL },
    /* CP-62 : Graph natif C (Graph.new / Graph.load via sentinelle -2) */
    { "Graph", 5, SP_RECV_NONE, 0, 0, fn_graph_new, NULL },
    { "load", 4, SP_RECV_NONE, 1, 1, fn_graph_load, NULL },
    { "open", 4, SP_RECV_NONE, 1, 1, fn_graph_open, NULL }, /* CP-66 */
    /* CP-62 : méthodes de graphe (récepteur SP_VAL_GRAPH) */
    { "add_node",   8, SP_RECV_GRAPH, 2, 2, fn_g_add_node,   NULL },
    { "add_edge",   8, SP_RECV_GRAPH, 4, 4, fn_g_add_edge,   NULL },
    { "node",       4, SP_RECV_GRAPH, 1, 1, fn_g_node,       NULL },
    { "neighbors",  9, SP_RECV_GRAPH, 1, 1, fn_g_neighbors,  NULL },
    { "edges_from",10, SP_RECV_GRAPH, 1, 1, fn_g_edges_from, NULL },
    { "bfs",        3, SP_RECV_GRAPH, 2, 2, fn_g_bfs,        NULL },
    { "size",       4, SP_RECV_GRAPH, 0, 0, fn_g_size,       NULL },
    { "save",       4, SP_RECV_GRAPH, 1, 1, fn_g_save,       NULL },
    /* CP-65 : vocabulaire GQ (DISCOVERY.md §35) */
    { "find",       4, SP_RECV_GRAPH, 1, 1, fn_g_find,      NULL },
    { "count",      5, SP_RECV_GRAPH, 0, 1, fn_g_count,     NULL },
    { "labels",     6, SP_RECV_GRAPH, 0, 0, fn_g_labels,    NULL },
    { "edge_types",10, SP_RECV_GRAPH, 0, 0, fn_g_edge_types,NULL },
    { "go",         2, SP_RECV_GRAPH, 2, 2, fn_g_go,        NULL },
    { "go_back",    7, SP_RECV_GRAPH, 2, 2, fn_g_go_back,   NULL },
    { "set",        3, SP_RECV_GRAPH, 3, 3, fn_g_set,       NULL },
    { "drop",       4, SP_RECV_GRAPH, 1, 1, fn_g_drop,      NULL },
    { "link",       4, SP_RECV_GRAPH, 3, 3, fn_g_link,      NULL },
    { "checkpoint",10, SP_RECV_GRAPH, 0, 0, fn_g_checkpoint,NULL },
    /* CP-71 : historique .ghist (Ruckblick, DISCOVERY.md §38) */
    { "commit",    6, SP_RECV_GRAPH, 3, 3, fn_g_commit,    NULL },
    { "history",   7, SP_RECV_GRAPH, 0, 0, fn_g_history,   NULL },
    { "diff",      4, SP_RECV_GRAPH, 2, 2, fn_g_diff,      NULL },
    { "watermark", 9, SP_RECV_GRAPH, 0, 0, fn_g_watermark, NULL },
    /* CP-63 : MasgPack (pseudo-classe sentinelle -3) */
    { "pack",   4, SP_RECV_NONE, 1, 1, fn_mp_pack,   NULL },
    { "unpack", 6, SP_RECV_NONE, 1, 1, fn_mp_unpack, NULL },

    /* CP-64 : Property (pseudo-classe sentinelle -4 ; le constructeur
     * sans récepteur sert au mode bytecode) */
    { "Property", 8, SP_RECV_NONE, 1, 1, fn_property_new, NULL },
    { "update",  6, SP_RECV_NONE, 1, 1, fn_property_update, NULL },
    /* Méthodes d'instance Property */
    { "fetch",     5, SP_RECV_PROPERTY, 1, 1, fn_prop_fetch,  NULL },
    { "has_key",   7, SP_RECV_PROPERTY, 1, 1, fn_prop_key,    NULL },
    { "delete",    6, SP_RECV_PROPERTY, 1, 1, fn_prop_delete, NULL },
    { "keys",      4, SP_RECV_PROPERTY, 0, 0, fn_prop_keys,   NULL },
    { "size",      4, SP_RECV_PROPERTY, 0, 0, fn_prop_size,   NULL },
    { "save",      4, SP_RECV_PROPERTY, 0, 0, fn_prop_save,   NULL },

    /* CP-30 : to_s (conversion chaîne, ex. Content-Length) */
    { "to_s", 4, SP_RECV_NONE, 1, 1, fn_to_s, NULL },

    /* CP-30 : réseau réel (sockets TCP POSIX, docs/grammar.md §10) */
    { "tcp_listen",  10, SP_RECV_NONE, 1, 1, fn_tcp_listen,  NULL },
    { "tcp_connect", 11, SP_RECV_NONE, 2, 2, fn_tcp_connect, NULL },
    { "tcp_accept",  10, SP_RECV_NONE, 1, 1, fn_tcp_accept,  NULL },
    { "tcp_read",    8,  SP_RECV_NONE, 2, 2, fn_tcp_read,    NULL },
    { "tcp_write",   9,  SP_RECV_NONE, 2, 2, fn_tcp_write,   NULL },
    { "tcp_close",   9,  SP_RECV_NONE, 1, 1, fn_tcp_close,   NULL },
    /* CP-82 : TLS optionnel (stubs sans NINA78_TLS=1). tcp_read/write/
     * close/poll sont transparents apres upgrade. */
    { "tls_available", 13, SP_RECV_NONE, 0, 0, fn_tls_available, NULL },
    { "tls_server_new", 14, SP_RECV_NONE, 2, 2, fn_tls_server_new, NULL },
    { "tls_accept", 10, SP_RECV_NONE, 2, 2, fn_tls_accept, NULL },
    { "tls_connect", 11, SP_RECV_NONE, 3, 3, fn_tls_connect, NULL },
    { "tls_starttls", 12, SP_RECV_NONE, 3, 3, fn_tls_starttls, NULL },
    { "tls_is_active", 13, SP_RECV_NONE, 1, 1, fn_tls_is_active, NULL },
    { "tls_last_error", 14, SP_RECV_NONE, 0, 0, fn_tls_last_error, NULL },
    { "tls_read",   8,  SP_RECV_NONE, 2, 2, fn_tcp_read,    NULL },
    { "tls_write",  9,  SP_RECV_NONE, 2, 2, fn_tcp_write,   NULL },
    { "tls_close",  9,  SP_RECV_NONE, 1, 1, fn_tcp_close,   NULL },
    { "tcp_peer_addr", 13, SP_RECV_NONE, 1, 1, fn_tcp_peer_addr, NULL },
    { "shutdown",      8,  SP_RECV_NONE, 0, 0, fn_shutdown,      NULL },
    { "time_now",      8,  SP_RECV_NONE, 0, 0, fn_time_now,      NULL },
    { "sleep_ms",      8,  SP_RECV_NONE, 1, 1, fn_sleep_ms,      NULL },
    { "file_lock",     9,  SP_RECV_NONE, 1, 1, fn_file_lock,     NULL },
    { "file_unlock",  11,  SP_RECV_NONE, 1, 1, fn_file_unlock,   NULL },
    { "hot_restart",   11, SP_RECV_NONE, 0, 0, fn_hot_restart,   NULL },
    { "token_compare", 13, SP_RECV_NONE, 2, 2, fn_token_compare, NULL },
    { "parse_tokens", 12, SP_RECV_NONE, 1, 1, fn_parse_tokens, NULL },
    { "parse_imap_tokens", 17, SP_RECV_NONE, 1, 1, fn_parse_imap_tokens, NULL },
    { "to_upper", 8, SP_RECV_NONE, 1, 1, fn_to_upper, NULL },
    { "ord", 3, SP_RECV_NONE, 1, 1, fn_ord, NULL },
    { "char_by_code", 12, SP_RECV_NONE, 1, 1, fn_char_by_code, NULL },
    { "base64_decode", 13, SP_RECV_NONE, 1, 1, fn_base64_decode, NULL },
    { "json_parse",     10, SP_RECV_NONE, 1, 1, fn_json_parse,      NULL },
    { "json_stringify", 14, SP_RECV_NONE, 1, 1, fn_json_stringify,  NULL },
    { "str_replace",    11, SP_RECV_NONE, 3, 3, fn_str_replace,     NULL },
    { "str_index_of",   12, SP_RECV_NONE, 2, 2, fn_str_index_of,    NULL },
    { "str_join",        8, SP_RECV_NONE, 2, 2, fn_str_join,        NULL },
    { "str_trim",        8, SP_RECV_NONE, 1, 1, fn_str_trim,        NULL },
    { "str_starts_with", 15, SP_RECV_NONE, 2, 2, fn_str_starts_with, NULL },
    { "str_ends_with",   13, SP_RECV_NONE, 2, 2, fn_str_ends_with,  NULL },
    { "str_css_balanced", 16, SP_RECV_NONE, 1, 1, fn_str_css_balanced, NULL },
    { "str_js_balanced",  15, SP_RECV_NONE, 1, 1, fn_str_js_balanced,  NULL },
    { "atomic_write_file", 17, SP_RECV_NONE, 2, 3, fn_atomic_write_file, NULL },
    { "mkdir",            5, SP_RECV_NONE, 1, 2, fn_mkdir,           NULL },
    { "remove",           6, SP_RECV_NONE, 1, 1, fn_remove,          NULL },
    { "rename",           6, SP_RECV_NONE, 2, 2, fn_rename,          NULL },
    { "realpath",         8, SP_RECV_NONE, 1, 1, fn_realpath,        NULL },
    { "read_file_optional", 18, SP_RECV_NONE, 1, 1, fn_read_file_optional, NULL },
    { "http_read_request", 17, SP_RECV_NONE, 4, 4, fn_http_read_request, NULL },
    { "http_request", 12, SP_RECV_NONE, 5, 5, fn_http_request, NULL },
    { "base64_encode", 13, SP_RECV_NONE, 1, 1, fn_base64_encode, NULL },
    { "url_decode",    10, SP_RECV_NONE, 1, 1, fn_url_decode,    NULL },
    { "url_encode",    10, SP_RECV_NONE, 1, 1, fn_url_encode,    NULL },
    { "exit",          4,  SP_RECV_NONE, 0, 1, fn_exit,          NULL },
    { "env",           3,  SP_RECV_NONE, 1, 1, fn_env,           NULL },
    /* CP-46 : poll lecture (boucle accept non bloquante) */
    { "tcp_poll",    8,  SP_RECV_NONE, 2, 2, fn_tcp_poll,    NULL },
    /* CP-30 : drain du scheduler depuis le script (serveur acteur par
     * connexion) */
    { "actor_drain", 11, SP_RECV_NONE, 0, 0, fn_actor_drain, NULL },

    /* Actor (CP-20, docs/grammar.md §8) */
    { "actor_spawn",   11, SP_RECV_NONE, 2, 2, fn_actor_spawn,   NULL },
    { "actor_send",    10, SP_RECV_NONE, 2, 2, fn_actor_send,    NULL },
    { "actor_receive", 13, SP_RECV_NONE, 0, 0, fn_actor_receive, NULL },
    /* CP-50 : métrique mémoire de l'arène privée d'un acteur */
    { "actor_memory_used", 17, SP_RECV_NONE, 1, 1, fn_actor_memory_used, NULL },
    { "actor_gc_cycles", 15, SP_RECV_NONE, 1, 1, fn_actor_gc_cycles, NULL },
    { "actor_gc_freed_bytes", 20, SP_RECV_NONE, 1, 1, fn_actor_gc_freed_bytes, NULL },
    /* CP-54 (step 2) : acteur-processus fork-per-actor (PoC) */
    { "actor_fork",         10, SP_RECV_NONE, 0, 0, fn_actor_fork,        NULL },
    { "actor_fork_send",    15, SP_RECV_NONE, 2, 2, fn_actor_fork_send,   NULL },
    { "actor_fork_receive", 18, SP_RECV_NONE, 0, 0, fn_actor_fork_receive, NULL },
    { "actor_fork_recv",    15, SP_RECV_NONE, 1, 1, fn_actor_fork_recv,    NULL },
    { "actor_fork_reply",   16, SP_RECV_NONE, 1, 1, fn_actor_fork_reply,  NULL },
    { "actor_fork_wait",    15, SP_RECV_NONE, 1, 1, fn_actor_fork_wait,   NULL },
    { "actor_fork_check",   16, SP_RECV_NONE, 1, 1, fn_actor_fork_check,  NULL },
    { "actor_fork_kill",    15, SP_RECV_NONE, 1, 1, fn_actor_fork_kill,   NULL },
    { "actor_fork_exit",    15, SP_RECV_NONE, 1, 1, fn_actor_fork_exit,   NULL },

    /* String (CP-10) */
    { "length", 6, SP_RECV_STRING, 0, 0, fn_length, NULL },
    { "size",   4, SP_RECV_STRING, 0, 0, fn_length, NULL },
    /* CP-31 : String#split(sep) -> Array (docs/regal_spec.md) */
    { "split",  5, SP_RECV_STRING, 1, 1, fn_split,   NULL },
    /* CP-75 : CLI — String#to_i, path_kind */
    { "to_i",   4, SP_RECV_STRING, 0, 0, fn_str_to_i, NULL },
    { "[]",     2, SP_RECV_STRING, 1, 1, fn_str_index, NULL }, /* CP-76 */
    { "path_kind", 9, SP_RECV_NONE, 1, 1, fn_path_kind, NULL },
    { "value_type", 10, SP_RECV_NONE, 1, 1, fn_value_type, NULL },
    { "html_escape", 11, SP_RECV_STRING, 0, 0, fn_html_escape, NULL },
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
     * (les noms [] / []= ne sont pas des identifiants). */
    /* CP-26 : Array#each avec bloc = un acteur spawned par élément
     * (DISCOVERY.md §16.2 point 5) ; sans bloc -> SP_ERR_UNSUPPORTED
     * (fn_each). */
    { "each",   4, SP_RECV_ARRAY, 0, 0, fn_each, NULL },
    { "swap_with", 9, SP_RECV_ARRAY, 1, 1, fn_array_swap_with, NULL }, /* CP-77 */

    /* Hash (CP-49, DISCOVERY.md §23) */
    { "length",  6, SP_RECV_HASH, 0, 0, fn_length, NULL },
    { "size",    4, SP_RECV_HASH, 0, 0, fn_length, NULL },
    { "has_key", 7, SP_RECV_HASH, 1, 1, fn_hash_has_key, NULL },
    { "keys",    4, SP_RECV_HASH, 0, 0, fn_hash_keys, NULL },
    { "values",  6, SP_RECV_HASH, 0, 0, fn_hash_values, NULL },
    { "each",    4, SP_RECV_HASH, 0, 0, fn_hash_each, NULL },

    /* Native fixed-length byte buffer (Bytes.new via sentinelle -6). */
    { "Bytes", 5, SP_RECV_NONE, 1, 1, fn_bytes_new, NULL },
    { "length", 6, SP_RECV_BYTES, 0, 0, fn_bytes_size, NULL },
    { "size", 4, SP_RECV_BYTES, 0, 0, fn_bytes_size, NULL },
    /* Hosted GFX adapter: bindings to exactly seven NINA_GFX_* calls. */
    { "gfx_open", 8, SP_RECV_NONE, 5, 5, fn_gfx_open, NULL },
    { "gfx_present", 11, SP_RECV_NONE, 11, 11, fn_gfx_present, NULL },
    { "gfx_poll", 8, SP_RECV_NONE, 1, 1, fn_gfx_poll, NULL },
    { "gfx_now_ns", 10, SP_RECV_NONE, 1, 1, fn_gfx_now_ns, NULL },
    { "gfx_sleep_ns", 12, SP_RECV_NONE, 2, 2, fn_gfx_sleep_ns, NULL },
    { "gfx_close", 9, SP_RECV_NONE, 1, 1, fn_gfx_close, NULL },
    { "gfx_error", 9, SP_RECV_NONE, 0, 0, fn_gfx_error, NULL },
    /* NeXS31 native surface operations (src/surface.h; RV32 kernels on
     * target). Same semantics as the original NINA loops. */
    { "surface_fill_rgba", 17, SP_RECV_NONE, 12, 12, fn_surface_fill_rgba, NULL },
    { "surface_rect_rgba", 17, SP_RECV_NONE, 12, 12, fn_surface_rect_rgba, NULL },
    { "surface_fill_rgb565", 19, SP_RECV_NONE, 12, 12, fn_surface_fill_rgb565, NULL },
    { "surface_text_rgba", 17, SP_RECV_NONE, 17, 17, fn_surface_text_rgba, NULL },
    { "surface_text_rgb565", 19, SP_RECV_NONE, 17, 17, fn_surface_text_rgb565, NULL },
    { "surface_text_cells_rgba", 23, SP_RECV_NONE, 14, 14, fn_surface_text_cells_rgba, NULL },
    { "surface_text_cells_rgb565", 25, SP_RECV_NONE, 14, 14, fn_surface_text_cells_rgb565, NULL },
    { "surface_blit_rgba", 17, SP_RECV_NONE, 14, 14, fn_surface_blit_rgba, NULL },
    { "surface_blit_rgb565", 19, SP_RECV_NONE, 14, 14, fn_surface_blit_rgb565, NULL },
    { "surface_raster_poly", 19, SP_RECV_NONE, 9, 9, fn_surface_raster_poly, NULL },
    /* Host Mach-shaped port/message adapter (src/mach.h). */
    { "mach_port_allocate", 18, SP_RECV_NONE, 0, 0, fn_mach_port_allocate, NULL },
    { "mach_port_destroy", 17, SP_RECV_NONE, 1, 1, fn_mach_port_destroy, NULL },
    { "mach_port_deallocate", 20, SP_RECV_NONE, 1, 1, fn_mach_port_deallocate, NULL },
    { "mach_port_bootstrap_register", 28, SP_RECV_NONE, 2, 2, fn_mach_bootstrap_register, NULL },
    { "mach_port_bootstrap_lookup", 26, SP_RECV_NONE, 1, 1, fn_mach_bootstrap_lookup, NULL },
    { "mach_msg_send", 13, SP_RECV_NONE, 2, 2, fn_mach_msg_send, NULL },
    { "mach_msg_receive", 16, SP_RECV_NONE, 1, 1, fn_mach_msg_receive, NULL },
    { "mach_msg_pending", 16, SP_RECV_NONE, 1, 1, fn_mach_msg_pending, NULL },
    /* CP-78 : Vector (DISCOVERY.md §46 Option A) — Vector.new via
     * pseudo-classe sentinelle -5 (récepteur nil). */
    { "Vector", 6, SP_RECV_NONE, 1, 1, fn_vector_new, NULL },
    { "size",   4, SP_RECV_VECTOR, 0, 0, fn_vector_size, NULL },
    { "length", 6, SP_RECV_VECTOR, 0, 0, fn_vector_size, NULL },
    { "add",   3, SP_RECV_VECTOR, 1, 1, fn_vector_add, NULL },
    { "sub",   3, SP_RECV_VECTOR, 1, 1, fn_vector_sub, NULL },
    { "scale", 5, SP_RECV_VECTOR, 1, 1, fn_vector_scale, NULL },
    { "dot",    3, SP_RECV_VECTOR, 1, 1, fn_vector_dot, NULL },
    { "sum",    3, SP_RECV_VECTOR, 0, 0, fn_vector_sum, NULL },
    { "map_square", 10, SP_RECV_VECTOR, 0, 0, fn_vector_map_square, NULL },
    { "fill",  4, SP_RECV_VECTOR, 1, 1, fn_vector_fill, NULL },
    { "swap_with", 9, SP_RECV_VECTOR, 1, 1, fn_vector_swap_with, NULL },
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
    } else if (recv.tag == SP_VAL_HASH) { /* CP-49 */
        want = SP_RECV_HASH;
    } else if (recv.tag == SP_VAL_GRAPH) { /* CP-62 */
        want = SP_RECV_GRAPH;
    } else if (recv.tag == SP_VAL_PROPERTY) { /* CP-64 */
        want = SP_RECV_PROPERTY;
    } else if (recv.tag == SP_VAL_VECTOR) { /* CP-78 */
        want = SP_RECV_VECTOR;
    } else if (recv.tag == SP_VAL_BYTES) {
        want = SP_RECV_BYTES;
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
                                    SpValue *out, bool *ok,
                                    SpActorSystem *actors,
                                    SpActor *current_actor,
                                    const SpAst *ast, SpNodeId block)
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
    x.actors = actors;           /* CP-20 */
    x.current_actor = current_actor;
    x.ast = ast;                 /* CP-25/26 */
    x.block = block;             /* CP-25/26 */
    *ok = b->fn(&x);
    return SP_BUILTIN_DONE;
}
