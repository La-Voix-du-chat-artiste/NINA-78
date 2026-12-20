/* aot.c — CP-79 : AOT C partiel des « hot methods » (DISCOVERY §48).
 *
 *  1. helpers runtime appelés par le C généré (index, length, push...)
 *     — C pur, dispatch par tag sans lookup de nom ;
 *  2. sp_aot_emit() : walk de l'AST résolu -> fonctions C pour les
 *     méthodes eligibles + table k_aot[].
 */
#include "aot.h"

#include <inttypes.h>
#include <stdatomic.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "hash.h"
#include "lexer.h"
#include "object.h"
#include "vector.h"

/* ==================== 1. Helpers runtime ============================== */

SpValue sp_aot_index(SpValue recv, SpValue idx)
{
    SpValue out = sp_value_nil();
    SpArray *arr = NULL;
    int64_t i = 0;

    if (sp_value_as_array(recv, &arr) && sp_value_as_int(idx, &i)) {
        if (sp_array_get(recv.as.array, i, &out) != SP_INDEX_OK) {
            out = sp_value_nil();
        }
        return out;
    }
    if (recv.tag == SP_VAL_STRING && sp_value_as_int(idx, &i)) {
        SpString *s = recv.as.string;

        if (i < 0 || (size_t)i >= s->len) {
            return sp_value_nil();
        }
        /* MVP : index String -> octet en entier (pas d'allocation). */
        return sp_value_int((int64_t)(uint8_t)s->bytes[i]);
    }
    if (recv.tag == SP_VAL_VECTOR && sp_value_as_int(idx, &i)) {
        double d = 0.0;

        if (sp_vector_get(recv.as.vector, i, &d) == SP_INDEX_OK) {
            return sp_value_float(d);
        }
        return sp_value_nil();
    }
    return sp_value_nil();
}

void sp_aot_index_set(SpArena *a, SpValue recv, SpValue idx, SpValue v)
{
    SpArray *arr = NULL;
    int64_t i = 0;

    if (sp_value_as_array(recv, &arr) && sp_value_as_int(idx, &i)) {
        SpIndexStatus st = SP_INDEX_OK;

        (void)sp_array_set_extend(a, recv.as.array, i, v, &st);
        return;
    }
    if (recv.tag == SP_VAL_VECTOR && sp_value_as_int(idx, &i)) {
        (void)sp_vector_set(recv.as.vector, i, sp_aot_as_double(v));
    }
}

int64_t sp_aot_as_int(SpValue v)
{
    int64_t i = 0;

    if (sp_value_as_int(v, &i)) {
        return i;
    }
    if (v.tag == SP_VAL_FLOAT) {
        return (int64_t)v.as.floating;
    }
    if (v.tag == SP_VAL_DECIMAL) {
        return v.as.decimal / 1000000000LL;
    }
    return 0;
}

double sp_aot_as_double(SpValue v)
{
    if (v.tag == SP_VAL_FLOAT) {
        return v.as.floating;
    }
    if (v.tag == SP_VAL_INT) {
        return (double)v.as.integer;
    }
    if (v.tag == SP_VAL_DECIMAL) {
        return (double)v.as.decimal / 1000000000.0;
    }
    return 0.0;
}

int64_t sp_aot_length(SpValue recv)
{
    if (recv.tag == SP_VAL_STRING) {
        return (int64_t)recv.as.string->len;
    }
    if (recv.tag == SP_VAL_ARRAY) {
        return (int64_t)sp_array_length(recv.as.array);
    }
    if (recv.tag == SP_VAL_VECTOR) {
        return (int64_t)recv.as.vector->len;
    }
    if (recv.tag == SP_VAL_HASH) {
        return (int64_t)sp_hash_length(recv.as.hash);
    }
    return 0;
}

SpValue sp_aot_push(SpArena *a, SpValue recv, SpValue v)
{
    if (recv.tag == SP_VAL_ARRAY) {
        (void)sp_array_push(a, recv.as.array, v);
    }
    return recv;
}

SpValue sp_aot_pop(SpValue recv)
{
    SpValue out = sp_value_nil();

    if (recv.tag == SP_VAL_ARRAY) {
        (void)sp_array_pop(recv.as.array, &out);
    }
    return out;
}

SpValue sp_aot_swap_with(SpValue recv, SpValue other)
{
    if (recv.tag == SP_VAL_ARRAY && other.tag == SP_VAL_ARRAY) {
        SpArray *a = recv.as.array, *b = other.as.array;
        size_t tl = a->len, tc = a->capacity;
        SpValue *ti = a->items;

        a->len = b->len; a->capacity = b->capacity; a->items = b->items;
        b->len = tl; b->capacity = tc; b->items = ti;
    } else if (recv.tag == SP_VAL_VECTOR && other.tag == SP_VAL_VECTOR) {
        SpVector *a = recv.as.vector, *b = other.as.vector;
        size_t tl = a->len;
        double *td = a->data;

        a->len = b->len; a->data = b->data;
        b->len = tl; b->data = td;
    }
    return recv;
}

int sp_aot_eq(SpValue a, SpValue b)
{
    return sp_value_equal(a, b) ? 1 : 0;
}

int sp_aot_truthy(SpValue v)
{
    return sp_value_truthy(v) ? 1 : 0;
}

SpValue sp_aot_str(SpArena *a, const char *bytes, size_t len)
{
    SpString *s = NULL;

    if (!sp_string_from_bytes(a, bytes, len, &s)) {
        return sp_value_nil();
    }
    return sp_value_string(s);
}

SpValue sp_aot_array_lit(SpArena *a, const SpValue *items, size_t n)
{
    SpArray *arr = sp_array_new(a);
    size_t i;

    if (arr == NULL) {
        return sp_value_nil();
    }
    for (i = 0; i < n; i++) {
        if (!sp_array_push(a, arr, items[i])) {
            break;
        }
    }
    return sp_value_array(arr);
}

/* puts MVP : to_s minimal pour les tags courants + saut de ligne. */
SpValue sp_aot_puts(SpArena *a, SpValue v)
{
    char buf[64];

    switch (v.tag) {
    case SP_VAL_NIL:
        fputs("\n", stdout);
        break;
    case SP_VAL_BOOL:
        fputs(v.as.boolean ? "true\n" : "false\n", stdout);
        break;
    case SP_VAL_INT:
        snprintf(buf, sizeof(buf), "%" PRId64 "\n", v.as.integer);
        fputs(buf, stdout);
        break;
    case SP_VAL_FLOAT:
        snprintf(buf, sizeof(buf), "%.17g\n", v.as.floating);
        fputs(buf, stdout);
        break;
    case SP_VAL_STRING:
        fwrite(v.as.string->bytes, 1, v.as.string->len, stdout);
        fputc('\n', stdout);
        break;
    default:
        fputs("#<valeur>\n", stdout);
        break;
    }
    (void)a;
    return sp_value_nil();
}

/* ==================== 2. Registre ====================================== */

static const SpAotMethod *g_aot = NULL;
static size_t g_aot_n = 0;
static _Atomic bool g_graphics_values_present = false;

void sp_aot_note_graphics_value(void)
{
    atomic_store_explicit(&g_graphics_values_present, true,
                          memory_order_release);
}

bool sp_aot_graphics_values_present(void)
{
    return atomic_load_explicit(&g_graphics_values_present,
                                memory_order_acquire);
}

void sp_aot_register(const SpAotMethod *table, size_t count)
{
    g_aot = table;
    g_aot_n = count;
}

SpAotFn sp_aot_find(const char *cls, const char *method)
{
    size_t i;

    for (i = 0; i < g_aot_n; i++) {
        if (strcmp(g_aot[i].cls, cls) == 0 &&
            strcmp(g_aot[i].method, method) == 0) {
            return g_aot[i].fn;
        }
    }
    return NULL;
}

#define SP_AOT_FALLBACK_DEPTH ((size_t)32)

static bool value_requires_fallback(SpValue v, size_t depth)
{
    size_t i;

    if (v.tag == SP_VAL_BYTES || v.tag == SP_VAL_GFX_SESSION) {
        return true;
    }
    if (v.tag == SP_VAL_ARRAY) {
        if (depth >= SP_AOT_FALLBACK_DEPTH || v.as.array == NULL ||
            (v.as.array->len > 0 && v.as.array->items == NULL)) {
            return true;
        }
        for (i = 0; i < v.as.array->len; i++) {
            if (value_requires_fallback(v.as.array->items[i], depth + 1)) {
                return true;
            }
        }
    } else if (v.tag == SP_VAL_HASH) {
        SpHashNode *node;

        if (depth >= SP_AOT_FALLBACK_DEPTH || v.as.hash == NULL) {
            return true;
        }
        for (node = v.as.hash->head; node != NULL; node = node->order_next) {
            if (value_requires_fallback(node->value, depth + 1)) {
                return true;
            }
        }
    }
    return false;
}

bool sp_aot_call_requires_fallback(SpValue self, const SpValue *args,
                                   size_t argc)
{
    size_t i;

    if (sp_aot_graphics_values_present() ||
        value_requires_fallback(self, 0) || (args == NULL && argc > 0)) {
        return true;
    }
    for (i = 0; i < argc; i++) {
        if (value_requires_fallback(args[i], 0)) {
            return true;
        }
    }
    return false;
}

/* ==================== 3. Émetteur C ================================= */

typedef struct {
    SpArena *a;
    char *buf;
    size_t len, cap;
    bool oom;
} EB;

static void eb_put(EB *e, const char *fmt, ...)
{
    va_list ap;
    int n;

    if (e->oom) {
        return;
    }
    va_start(ap, fmt);
    n = vsnprintf(NULL, 0, fmt, ap);
    va_end(ap);
    if (n < 0) {
        e->oom = true;
        return;
    }
    if (e->len + (size_t)n + 1 > e->cap) {
        size_t nc = e->cap == 0 ? 4096 : e->cap;
        char *nb;

        while (nc < e->len + (size_t)n + 1) {
            nc *= 2;
        }
        nb = sp_arena_alloc(e->a, nc);
        if (nb == NULL) {
            e->oom = true;
            return;
        }
        if (e->buf != NULL) {
            memcpy(nb, e->buf, e->len);
        }
        e->buf = nb;
        e->cap = nc;
    }
    va_start(ap, fmt);
    vsnprintf(e->buf + e->len, e->cap - e->len, fmt, ap);
    va_end(ap);
    e->len += (size_t)n;
}

typedef enum { LT_INT, LT_DBL, LT_VAL, LT_UNK } LT;

typedef struct {
    const SpAst *ast;
    const SpProgram *prog;
    EB *e;
    LT *ltypes;        /* par slot */
    size_t nslots;
    bool has_while;
    char (*ok_names)[64]; /* méthodes eligibles de la classe courante */
    size_t ok_count;
    const char *cls_name;
} Ctx;

static SpAstNode *N(Ctx *c, SpNodeId id)
{
    return sp_ast_get((SpAst *)c->ast, id);
}

static LT expr_type(Ctx *c, SpNodeId id)
{
    SpAstNode *n = N(c, id);

    if (n == NULL) {
        return LT_VAL;
    }
    switch (n->kind) {
    case SP_NODE_INT_LIT:
        return LT_INT;
    case SP_NODE_FLOAT_LIT:
    case SP_NODE_DEC_LIT:
        return LT_DBL;
    case SP_NODE_NAME:
        if ((n->op == (uint32_t)SP_RSLT_LOCAL ||
             n->op == (uint32_t)SP_RSLT_PARAM) &&
            (size_t)n->ival < c->nslots) {
            LT t = c->ltypes[n->ival];

            return t == LT_UNK ? LT_VAL : t;
        }
        return LT_VAL;
    case SP_NODE_UNARY:
        return expr_type(c, n->first_child);
    case SP_NODE_METHOD_CALL:
        if ((n->text_len == 6 && memcmp(n->text, "length", 6) == 0) ||
            (n->text_len == 4 && memcmp(n->text, "size", 4) == 0)) {
            return LT_INT;
        }
        return LT_VAL;
    case SP_NODE_BINARY: {
        LT a = expr_type(c, n->first_child);
        SpNodeId b = N(c, n->first_child)->next_sibling;
        LT bt = expr_type(c, b);

        if (a == LT_VAL || bt == LT_VAL) {
            return LT_VAL;
        }
        if (a == LT_DBL || bt == LT_DBL) {
            return LT_DBL;
        }
        return LT_INT;
    }
    default:
        return LT_VAL;
    }
}

/* Passe d'éligibilité : false si construction non compilable. */
static bool check_node(Ctx *c, SpNodeId id)
{
    SpAstNode *n = N(c, id);
    SpNodeId k;

    if (n == NULL) {
        return false;
    }
    switch (n->kind) {
    case SP_NODE_BLOCK:
    case SP_NODE_METHOD_DEF: /* corps = enfants (hors PARAM/CONTRACT) */
    case SP_NODE_EXPR_STMT:
    case SP_NODE_IF:
    case SP_NODE_ASSIGN:
    case SP_NODE_OP_ASSIGN:
    case SP_NODE_RETURN:
    case SP_NODE_BREAK:
    case SP_NODE_INT_LIT:
    case SP_NODE_FLOAT_LIT:
    case SP_NODE_DEC_LIT:
    case SP_NODE_STR_LIT:
    case SP_NODE_NIL_LIT:
    case SP_NODE_TRUE_LIT:
    case SP_NODE_FALSE_LIT:
    case SP_NODE_SELF:
    case SP_NODE_UNARY:
    case SP_NODE_BINARY:
    case SP_NODE_INDEX:
    case SP_NODE_ARRAY_LIT:
        break;
    case SP_NODE_WHILE:
        c->has_while = true;
        break;
    case SP_NODE_PARAM:
        return true; /* en-tête de méthode : on saute */
    case SP_NODE_NAME:
        if (n->op != (uint32_t)SP_RSLT_LOCAL &&
            n->op != (uint32_t)SP_RSLT_PARAM) {
            return false;
        }
        return true;
    case SP_NODE_CALL:
        if (n->text_len == 4 && memcmp(n->text, "puts", 4) == 0) {
            return true;
        }
        return false;
    case SP_NODE_METHOD_CALL: {
        const char *m = n->text;
        size_t ml = n->text_len;
        SpAstNode *recv = N(c, n->first_child);

        if (n->block != SP_NODE_INVALID) {
            return false;
        }
        if (recv != NULL && recv->kind == SP_NODE_SELF) {
            size_t i;

            for (i = 0; i < c->ok_count; i++) {
                if (strlen(c->ok_names[i]) == ml &&
                    memcmp(c->ok_names[i], m, ml) == 0) {
                    return true;
                }
            }
            return false;
        }
        if (ml == 6 && memcmp(m, "length", 6) == 0) return true;
        if (ml == 4 && memcmp(m, "size", 4) == 0) return true;
        if (ml == 4 && memcmp(m, "push", 4) == 0) return true;
        if (ml == 3 && memcmp(m, "pop", 3) == 0) return true;
        if (ml == 9 && memcmp(m, "swap_with", 9) == 0) return true;
        return false;
    }
    default:
        return false; /* contrat, bloc, hash, acteur, ivar, class_ref... */
    }
    for (k = n->first_child; k != SP_NODE_INVALID; k = N(c, k)->next_sibling) {
        if (!check_node(c, k)) {
            return false;
        }
    }
    return true;
}

typedef struct {
    char *code;
    LT t;
} EX;

/* Construit une EX à partir d'un format à 1 ou 2 opérandes string. */
static EX ex_mk(SpArena *a, LT t, const char *fmt, const char *x,
                const char *y)
{
    EX r;
    size_t cap = strlen(fmt) + (x != NULL ? strlen(x) : 0) +
                 (y != NULL ? strlen(y) : 0) + 8;
    char *b = sp_arena_alloc(a, cap);

    r.code = "sp_value_nil()";
    r.t = LT_VAL;
    if (b == NULL) {
        return r;
    }
    if (y != NULL) {
        snprintf(b, cap, fmt, x, y);
    } else if (x != NULL) {
        snprintf(b, cap, fmt, x);
    } else {
        snprintf(b, cap, "%s", fmt);
    }
    r.code = b;
    r.t = t;
    return r;
}

/* Variante à 3 opérandes string. */
static EX ex_mk3(SpArena *a, LT t, const char *fmt, const char *x,
                 const char *y, const char *z)
{
    EX r;
    size_t cap = strlen(fmt) + strlen(x) + strlen(y) + strlen(z) + 8;
    char *b = sp_arena_alloc(a, cap);

    r.code = "sp_value_nil()";
    r.t = LT_VAL;
    if (b == NULL) {
        return r;
    }
    snprintf(b, cap, fmt, x, y, z);
    r.code = b;
    r.t = t;
    return r;
}

/* Enveloppe une EX scalaire en SpValue si nécessaire. */
static EX ex_as_value(Ctx *c, EX x)
{
    if (x.t == LT_VAL) {
        return x;
    }
    if (x.t == LT_INT) {
        return ex_mk(c->e->a, LT_VAL, "sp_value_int(%s)", x.code, NULL);
    }
    return ex_mk(c->e->a, LT_VAL, "sp_value_float(%s)", x.code, NULL);
}

static EX ex_emit(Ctx *c, SpNodeId id)
{
    SpAstNode *n = N(c, id);
    SpArena *a = c->e->a;
    EX r;

    r.code = "sp_value_nil()";
    r.t = LT_VAL;
    if (n == NULL) {
        return r;
    }
    switch (n->kind) {
    case SP_NODE_INT_LIT: {
        char tmp[32];

        snprintf(tmp, sizeof(tmp), "%" PRId64, n->ival);
        return ex_mk(a, LT_INT, "%s", tmp, NULL);
    }
    case SP_NODE_FLOAT_LIT: {
        char tmp[48];

        snprintf(tmp, sizeof(tmp), "%.17g", n->fval);
        return ex_mk(a, LT_DBL, "%s", tmp, NULL);
    }
    case SP_NODE_DEC_LIT: {
        char tmp[48];

        snprintf(tmp, sizeof(tmp), "%.17g", (double)n->ival / 1000000000.0);
        return ex_mk(a, LT_DBL, "%s", tmp, NULL);
    }
    case SP_NODE_STR_LIT: {
        size_t i, cap = n->text_len * 4 + 32, o = 0;
        char *b = sp_arena_alloc(a, cap);

        if (b == NULL) {
            return r;
        }
        o += (size_t)snprintf(b + o, cap - o, "sp_aot_str(arena, \"");
        for (i = 0; i < n->text_len; i++) {
            uint8_t ch = (uint8_t)n->text[i];

            if (ch == '"' || ch == '\\') {
                o += (size_t)snprintf(b + o, cap - o, "\\%c", ch);
            } else if (ch == '\n') {
                o += (size_t)snprintf(b + o, cap - o, "\\n");
            } else if (ch < 32) {
                o += (size_t)snprintf(b + o, cap - o, "\\x%02x", ch);
            } else {
                o += (size_t)snprintf(b + o, cap - o, "%c", ch);
            }
        }
        snprintf(b + o, cap - o, "\", %u)", n->text_len);
        r.code = b;
        return r;
    }
    case SP_NODE_NIL_LIT:
        r.code = "sp_value_nil()";
        return r;
    case SP_NODE_TRUE_LIT:
        r.code = "sp_value_bool(true)";
        return r;
    case SP_NODE_FALSE_LIT:
        r.code = "sp_value_bool(false)";
        return r;
    case SP_NODE_SELF:
        r.code = "self";
        return r;
    case SP_NODE_NAME: {
        char tmp[16];

        snprintf(tmp, sizeof(tmp), "s%u", (unsigned)n->ival);
        return ex_mk(a, expr_type(c, id), "%s", tmp, NULL);
    }
    case SP_NODE_UNARY: {
        EX x = ex_emit(c, n->first_child);

        if (n->op == (uint32_t)SP_TOK_MINUS) {
            if (x.t == LT_INT) {
                return ex_mk(a, LT_INT, "(-%s)", x.code, NULL);
            }
            return ex_mk(a, LT_VAL, "sp_value_int(-sp_aot_as_int(%s))",
                         x.code, NULL);
        }
        return ex_mk(a, LT_VAL, "sp_value_bool(!sp_aot_truthy(%s))", x.code,
                     NULL);
    }
    case SP_NODE_BINARY: {
        EX x = ex_emit(c, n->first_child);
        SpNodeId bid = n->first_child;
        EX y = ex_emit(c, N(c, bid)->next_sibling);
        const char *op = NULL;
        bool is_cmp = false;
        LT t = (x.t == LT_VAL || y.t == LT_VAL)
                   ? LT_VAL
                   : (x.t == LT_DBL || y.t == LT_DBL) ? LT_DBL : LT_INT;

        switch (n->op) {
        case SP_TOK_PLUS: op = "+"; break;
        case SP_TOK_MINUS: op = "-"; break;
        case SP_TOK_STAR: op = "*"; break;
        case SP_TOK_SLASH: op = "/"; break;
        case SP_TOK_PERCENT: op = "%"; break;
        case SP_TOK_LT: op = "<"; is_cmp = true; break;
        case SP_TOK_LE: op = "<="; is_cmp = true; break;
        case SP_TOK_GT: op = ">"; is_cmp = true; break;
        case SP_TOK_GE: op = ">="; is_cmp = true; break;
        default: break;
        }
        if (op != NULL) {
            if (t != LT_VAL) {
                return ex_mk3(a, is_cmp ? LT_INT : t, "(%s %s %s)", x.code,
                               op, y.code);
            }
            if (is_cmp) {
                /* comparaison avec opérande SpValue : coercion int */
                EX xi = x.t == LT_VAL
                             ? ex_mk(a, LT_INT, "sp_aot_as_int(%s)", x.code,
                                     NULL)
                             : x;
                EX yi = y.t == LT_VAL
                             ? ex_mk(a, LT_INT, "sp_aot_as_int(%s)", y.code,
                                     NULL)
                             : y;

                return ex_mk3(a, LT_INT, "(%s %s %s)", xi.code, op, yi.code);
            }
            /* arith mixte : on coerce le côté SpValue */
            if (x.t == LT_VAL && y.t == LT_INT) {
                EX xi = ex_mk(a, LT_INT, "sp_aot_as_int(%s)", x.code, NULL);

                return ex_mk3(a, LT_INT, "(%s %s %s)", xi.code, op, y.code);
            }
            if (x.t == LT_INT && y.t == LT_VAL) {
                EX yi = ex_mk(a, LT_INT, "sp_aot_as_int(%s)", y.code, NULL);

                return ex_mk3(a, LT_INT, "(%s %s %s)", x.code, op, yi.code);
            }
            if (x.t == LT_VAL && y.t == LT_DBL) {
                EX xi = ex_mk(a, LT_DBL, "sp_aot_as_double(%s)", x.code,
                              NULL);

                return ex_mk3(a, LT_DBL, "(%s %s %s)", xi.code, op, y.code);
            }
            if (x.t == LT_DBL && y.t == LT_VAL) {
                EX yi = ex_mk(a, LT_DBL, "sp_aot_as_double(%s)", y.code,
                              NULL);

                return ex_mk3(a, LT_DBL, "(%s %s %s)", x.code, op, yi.code);
            }
            if (x.t == LT_VAL && y.t == LT_VAL) {
                EX xi = ex_mk(a, LT_INT, "sp_aot_as_int(%s)", x.code, NULL);
                EX yi = ex_mk(a, LT_INT, "sp_aot_as_int(%s)", y.code, NULL);

                return ex_mk3(a, LT_INT, "(%s %s %s)", xi.code, op, yi.code);
            }
            return r;
        }
        if (n->op == (uint32_t)SP_TOK_EQ) {
            if (t != LT_VAL) {
                return ex_mk3(a, LT_INT, "(%s %s %s)", x.code, "==", y.code);
            }
            return ex_mk(a, LT_INT, "(sp_aot_eq(%s, %s) != 0)", x.code,
                         y.code);
        }
        if (n->op == (uint32_t)SP_TOK_NEQ) {
            if (t != LT_VAL) {
                return ex_mk3(a, LT_INT, "(%s %s %s)", x.code, "!=", y.code);
            }
            return ex_mk(a, LT_INT, "(sp_aot_eq(%s, %s) == 0)", x.code,
                         y.code);
        }
        if (n->op == (uint32_t)SP_TOK_AND_AND) {
            return ex_mk(a, LT_INT, "(sp_aot_truthy(%s) && sp_aot_truthy(%s))",
                         x.code, y.code);
        }
        if (n->op == (uint32_t)SP_TOK_OR_OR) {
            return ex_mk(a, LT_INT, "(sp_aot_truthy(%s) || sp_aot_truthy(%s))",
                         x.code, y.code);
        }
        return r;
    }
    case SP_NODE_INDEX: {
        EX recv = ex_emit(c, n->first_child);
        SpNodeId iid = n->first_child;
        EX idx = ex_as_value(c, ex_emit(c, N(c, iid)->next_sibling));

        return ex_mk(a, LT_VAL, "sp_aot_index(%s, %s)", recv.code,
                     idx.code);
    }
    case SP_NODE_ARRAY_LIT: {
        size_t count = 0, cap = 256, o = 0;
        char *items = sp_arena_alloc(a, cap);
        SpNodeId k;

        if (items == NULL) {
            return r;
        }
        o += (size_t)snprintf(items + o, cap - o, "(SpValue[]{");
        for (k = n->first_child; k != SP_NODE_INVALID;
             k = N(c, k)->next_sibling) {
            EX e2 = ex_as_value(c, ex_emit(c, k));

            if (o + strlen(e2.code) + 8 >= cap) {
                char *nb;

                cap *= 2;
                nb = sp_arena_alloc(a, cap);
                if (nb == NULL) {
                    return r;
                }
                memcpy(nb, items, o);
                items = nb;
            }
            o += (size_t)snprintf(items + o, cap - o, "%s%s",
                                   count ? "," : "", e2.code);
            count++;
        }
        snprintf(items + o, cap - o, "})");
        {
            size_t cap2 = strlen(items) + 48;
            char *b = sp_arena_alloc(a, cap2);

            if (b == NULL) {
                return r;
            }
            if (count == 0) {
                snprintf(b, cap2, "sp_aot_array_lit(arena, NULL, 0)");
            } else {
                snprintf(b, cap2, "sp_aot_array_lit(arena, %s, %zu)", items,
                         count);
            }
            r.code = b;
            return r;
        }
    }
    case SP_NODE_CALL: {
        if (n->text_len == 4 && memcmp(n->text, "puts", 4) == 0) {
            EX x = ex_as_value(c, ex_emit(c, n->first_child));

            return ex_mk(a, LT_VAL, "sp_aot_puts(arena, %s)", x.code, NULL);
        }
        return r;
    }
    case SP_NODE_METHOD_CALL: {
        SpAstNode *recv = N(c, n->first_child);
        const char *m = n->text;
        size_t ml = n->text_len;
        EX rc = ex_emit(c, n->first_child);
        SpNodeId k;
        size_t argc = 0;
        char args[1024];
        size_t ao = 0;

        args[0] = '\0';
        for (k = recv == NULL ? SP_NODE_INVALID : recv->next_sibling;
             k != SP_NODE_INVALID; k = N(c, k)->next_sibling) {
            EX e2 = ex_as_value(c, ex_emit(c, k));

            ao += (size_t)snprintf(args + ao, sizeof(args) - ao, "%s%s",
                                   argc ? ", " : "", e2.code);
            argc++;
        }
        if (recv != NULL && recv->kind == SP_NODE_SELF) {
            char fmt[160];

            snprintf(fmt, sizeof(fmt),
                     "sp_aot_%%s_%%.*s(arena, self, (SpValue[]){%%s}, %%zu)");
            {
                size_t cap = strlen(c->cls_name) + ml + ao + 64;
                char *b = sp_arena_alloc(a, cap);

                if (b == NULL) {
                    return r;
                }
                snprintf(b, cap, fmt, c->cls_name, (int)ml, m, args, argc);
                r.code = b;
                return r;
            }
        }
        if (ml == 6 && memcmp(m, "length", 6) == 0) {
            EX w = ex_mk(a, LT_INT, "sp_aot_length(%s)", rc.code, NULL);

            return w;
        }
        if (ml == 4 && memcmp(m, "size", 4) == 0) {
            return ex_mk(a, LT_INT, "sp_aot_length(%s)", rc.code, NULL);
        }
        if (ml == 4 && memcmp(m, "push", 4) == 0) {
            return ex_mk(a, LT_VAL, "sp_aot_push(arena, %s, %s)", rc.code,
                         args);
        }
        if (ml == 3 && memcmp(m, "pop", 3) == 0) {
            return ex_mk(a, LT_VAL, "sp_aot_pop(%s)", rc.code, NULL);
        }
        if (ml == 9 && memcmp(m, "swap_with", 9) == 0) {
            return ex_mk(a, LT_VAL, "sp_aot_swap_with(%s, %s)", rc.code,
                         args);
        }
        return r;
    }
    default:
        return r;
    }
}

/* Émet une condition C (contexte booléen). */
static void emit_cond(Ctx *c, SpNodeId id)
{
    EX e = ex_emit(c, id);

    if (e.t == LT_VAL) {
        eb_put(c->e, "sp_aot_truthy(%s)", e.code);
    } else {
        eb_put(c->e, "(%s != 0)", e.code);
    }
}

static void emit_stmt(Ctx *c, SpNodeId id);

static void emit_block(Ctx *c, SpNodeId block)
{
    SpAstNode *b = N(c, block);
    SpNodeId k;

    for (k = b->first_child; k != SP_NODE_INVALID; k = N(c, k)->next_sibling) {
        SpAstNode *kn = N(c, k);

        if (kn->kind == SP_NODE_PARAM || kn->kind == SP_NODE_CONTRACT) {
            continue;
        }
        emit_stmt(c, k);
    }
}

static void emit_stmt(Ctx *c, SpNodeId id)
{
    SpAstNode *n = N(c, id);
    EB *e = c->e;

    if (n == NULL) {
        return;
    }
    switch (n->kind) {
    case SP_NODE_BLOCK:
        emit_block(c, id);
        return;
    case SP_NODE_EXPR_STMT: {
        SpAstNode *ch = N(c, n->first_child);

        if (ch != NULL && (ch->kind == SP_NODE_ASSIGN ||
                            ch->kind == SP_NODE_OP_ASSIGN)) {
            emit_stmt(c, n->first_child);
        } else {
            EX x = ex_emit(c, n->first_child);

            eb_put(e, "%s;\n", x.code);
        }
        return;
    }
    case SP_NODE_ASSIGN: {
        SpAstNode *t = N(c, n->first_child);
        SpNodeId vid = n->first_child;
        EX v = ex_emit(c, N(c, vid)->next_sibling);

        if (t != NULL && t->kind == SP_NODE_NAME &&
            (t->op == (uint32_t)SP_RSLT_LOCAL ||
             t->op == (uint32_t)SP_RSLT_PARAM)) {
            LT want = c->ltypes[t->ival];

            if (want == LT_VAL && v.t != LT_VAL) {
                EX vv = ex_as_value(c, v);

                eb_put(e, "s%u = %s;\n", (unsigned)t->ival, vv.code);
            } else if (want == LT_INT && v.t != LT_INT) {
                eb_put(e, "s%u = sp_aot_as_int(%s);\n", (unsigned)t->ival,
                       v.code);
            } else if (want == LT_DBL && v.t == LT_INT) {
                eb_put(e, "s%u = (double)(%s);\n", (unsigned)t->ival, v.code);
            } else if (want == LT_DBL && v.t != LT_DBL) {
                eb_put(e, "s%u = sp_aot_as_double(%s);\n", (unsigned)t->ival,
                       v.code);
            } else {
                eb_put(e, "s%u = %s;\n", (unsigned)t->ival, v.code);
            }
            return;
        }
        if (t != NULL && t->kind == SP_NODE_INDEX) {
            EX recv = ex_emit(c, t->first_child);
            EX idx = ex_as_value(c, ex_emit(c, N(c, t->first_child)->next_sibling));
            EX vv = ex_as_value(c, v);

            eb_put(e, "sp_aot_index_set(arena, %s, %s, %s);\n", recv.code,
                   idx.code, vv.code);
            return;
        }
        return;
    }
    case SP_NODE_OP_ASSIGN: {
        SpAstNode *t = N(c, n->first_child);
        SpNodeId vid = n->first_child;
        EX v = ex_emit(c, N(c, vid)->next_sibling);

        if (t != NULL && t->kind == SP_NODE_NAME) {
            eb_put(e, "s%u %s= %s;\n", (unsigned)t->ival,
                   n->op == (uint32_t)SP_TOK_PLUS_ASSIGN ? "+" : "-",
                   v.code);
        }
        return;
    }
    case SP_NODE_IF: {
        SpNodeId k = n->first_child;
        SpNodeId then_id = N(c, k)->next_sibling;
        SpNodeId else_id = N(c, then_id)->next_sibling;

        eb_put(e, "if (");
        emit_cond(c, k);
        eb_put(e, ") {\n");
        emit_stmt(c, then_id);
        if (else_id != SP_NODE_INVALID) {
            eb_put(e, "} else {\n");
            emit_stmt(c, else_id);
        }
        eb_put(e, "}\n");
        return;
    }
    case SP_NODE_WHILE: {
        SpNodeId k = n->first_child;

        eb_put(e, "while (");
        emit_cond(c, k);
        eb_put(e, ") {\n");
        emit_stmt(c, N(c, k)->next_sibling);
        eb_put(e, "}\n");
        return;
    }
    case SP_NODE_RETURN: {
        if (n->first_child != SP_NODE_INVALID) {
            EX v = ex_emit(c, n->first_child);

            if (v.t == LT_INT) {
                eb_put(e, "return sp_value_int(%s);\n", v.code);
            } else if (v.t == LT_DBL) {
                eb_put(e, "return sp_value_float(%s);\n", v.code);
            } else {
                eb_put(e, "return %s;\n", v.code);
            }
        } else {
            eb_put(e, "return sp_value_nil();\n");
        }
        return;
    }
    case SP_NODE_BREAK:
        eb_put(e, "break;\n");
        return;
    default:
        return;
    }
}

/* Union des types de slots sur les affectations (2 passes). */
static void infer_pass(Ctx *c, SpNodeId id)
{
    SpAstNode *n = N(c, id);
    SpNodeId k;

    if (n == NULL) {
        return;
    }
    if (n->kind == SP_NODE_PARAM || n->kind == SP_NODE_CONTRACT) {
        return;
    }
    if (n->kind == SP_NODE_ASSIGN) {
        SpAstNode *t = N(c, n->first_child);
        SpNodeId vid = n->first_child;

        if (t != NULL && t->kind == SP_NODE_NAME &&
            (t->op == (uint32_t)SP_RSLT_LOCAL ||
             t->op == (uint32_t)SP_RSLT_PARAM)) {
            LT vt = expr_type(c, N(c, vid)->next_sibling);
            LT cur = c->ltypes[t->ival];

            if (cur == LT_UNK) {
                c->ltypes[t->ival] = vt;
            } else if (cur == LT_VAL || vt == LT_VAL) {
                c->ltypes[t->ival] = LT_VAL;
            } else if (cur == LT_DBL || vt == LT_DBL) {
                c->ltypes[t->ival] = LT_DBL;
            } else {
                c->ltypes[t->ival] = LT_INT;
            }
        }
    }
    for (k = n->first_child; k != SP_NODE_INVALID; k = N(c, k)->next_sibling) {
        infer_pass(c, k);
    }
}

static const char *c_ident(const char *name, size_t len, char *buf,
                           size_t cap)
{
    size_t i, o = 0;

    for (i = 0; i < len && o + 1 < cap; i++) {
        char ch = name[i];

        buf[o++] = (ch == '_' || (ch >= 'a' && ch <= 'z') ||
                    (ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9'))
                       ? ch
                       : '_';
    }
    buf[o] = '\0';
    return buf;
}

typedef struct {
    char cls[64];
    char method[64];
    char fn[160];
} AotEntry;

bool sp_aot_emit(SpArena *arena, const SpAst *ast, SpNodeId prog_node,
                 const SpProgram *prog, bool hot_only, char **out_c,
                 size_t *out_len)
{
    EB e;
    SpAstNode *pn = sp_ast_get((SpAst *)ast, prog_node);
    SpNodeId ci;
    AotEntry *entries = NULL;
    size_t nent = 0, capent = 0;

    memset(&e, 0, sizeof(e));
    e.a = arena;
    eb_put(&e,
           "/* Genere par `NINA-78 compile --aot` (CP-79) — ne pas editer. */\n"
           "#include \"aot.h\"\n\n");

    for (ci = pn->first_child; ci != SP_NODE_INVALID;
         ci = sp_ast_get((SpAst *)ast, ci)->next_sibling) {
        SpAstNode *cn = sp_ast_get((SpAst *)ast, ci);
        SpNodeId mi;
        char cls_buf[64];
        const char *cls_raw;
        size_t cls_len;
        int32_t cls_idx = -1;
        char (*ok_names)[64] = NULL;
        size_t ok_count = 0, ok_cap = 0;
        size_t i;

        if (cn->kind != SP_NODE_CLASS_DEF) {
            continue;
        }
        if (!sp_intern_name(&prog->names, (uint32_t)cn->ival, &cls_raw,
                            &cls_len)) {
            cls_raw = cn->text;
            cls_len = cn->text_len;
        }
        c_ident(cls_raw, cls_len, cls_buf, sizeof(cls_buf));
        for (i = 0; i < prog->class_count; i++) {
            const char *nb;
            size_t nl;

            if (sp_intern_name(&prog->names, prog->classes[i].name, &nb,
                               &nl) &&
                nl == cls_len && memcmp(nb, cls_raw, nl) == 0) {
                cls_idx = (int32_t)i;
                break;
            }
        }
        if (cls_idx < 0) {
            continue;
        }

        /* passe 1 : éligibilité */
        for (mi = cn->first_child; mi != SP_NODE_INVALID;
             mi = sp_ast_get((SpAst *)ast, mi)->next_sibling) {
            SpAstNode *mn = sp_ast_get((SpAst *)ast, mi);
            Ctx c;
            SpNodeId body = SP_NODE_INVALID;
            const SpMethodInfo *minfo = NULL;

            if (mn->kind != SP_NODE_METHOD_DEF) {
                continue;
            }
            for (i = prog->classes[cls_idx].method_first;
                 i < prog->classes[cls_idx].method_first +
                         prog->classes[cls_idx].method_count;
                 i++) {
                if (prog->methods[i].node == mi) {
                    minfo = &prog->methods[i];
                    break;
                }
            }
            if (minfo == NULL) {
                continue;
            }
            body = mi; /* le corps = enfants de METHOD_DEF (hors PARAM) */
            memset(&c, 0, sizeof(c));
            c.ast = ast;
            c.prog = prog;
            c.e = &e;
            c.nslots = minfo->param_count + minfo->local_count;
            c.ltypes = sp_arena_alloc_array(arena, c.nslots, sizeof(LT));
            if (c.ltypes == NULL) {
                e.oom = true;
                goto done;
            }
            for (i = 0; i < c.nslots; i++) {
                c.ltypes[i] = LT_UNK;
            }
            infer_pass(&c, body);
            infer_pass(&c, body);
            c.ok_names = ok_names;
            c.ok_count = ok_count;
            c.cls_name = cls_buf;
            if (!check_node(&c, body)) {
                continue;
            }
            if (hot_only && !c.has_while) {
                continue;
            }
            if (ok_count == ok_cap) {
                size_t nc = ok_cap == 0 ? 8 : ok_cap * 2;
                char (*nb)[64] = sp_arena_alloc(arena, nc * 64);

                if (nb == NULL) {
                    e.oom = true;
                    goto done;
                }
                if (ok_names != NULL) {
                    memcpy(nb, ok_names, ok_cap * 64);
                }
                ok_names = nb;
                ok_cap = nc;
            }
            snprintf(ok_names[ok_count], 64, "%.*s", (int)mn->text_len,
                     mn->text);
            ok_count++;
        }

        /* passe 2 : émission */
        for (mi = cn->first_child; mi != SP_NODE_INVALID;
             mi = sp_ast_get((SpAst *)ast, mi)->next_sibling) {
            SpAstNode *mn = sp_ast_get((SpAst *)ast, mi);
            Ctx c;
            SpNodeId body = SP_NODE_INVALID;
            const SpMethodInfo *minfo = NULL;
            char mident[64];
            bool ok = false;

            if (mn->kind != SP_NODE_METHOD_DEF) {
                continue;
            }
            for (i = prog->classes[cls_idx].method_first;
                 i < prog->classes[cls_idx].method_first +
                         prog->classes[cls_idx].method_count;
                 i++) {
                if (prog->methods[i].node == mi) {
                    minfo = &prog->methods[i];
                    break;
                }
            }
            if (minfo == NULL) {
                continue;
            }
            for (i = 0; i < ok_count; i++) {
                if (strlen(ok_names[i]) == mn->text_len &&
                    memcmp(ok_names[i], mn->text, mn->text_len) == 0) {
                    ok = true;
                    break;
                }
            }
            if (!ok) {
                continue;
            }
            body = mi;
            c_ident(mn->text, mn->text_len, mident, sizeof(mident));

            memset(&c, 0, sizeof(c));
            c.ast = ast;
            c.prog = prog;
            c.e = &e;
            c.nslots = minfo->param_count + minfo->local_count;
            c.ok_names = ok_names;
            c.ok_count = ok_count;
            c.cls_name = cls_buf;
            c.ltypes = sp_arena_alloc_array(arena, c.nslots, sizeof(LT));
            if (c.ltypes == NULL) {
                e.oom = true;
                goto done;
            }
            for (i = 0; i < c.nslots; i++) {
                c.ltypes[i] = LT_UNK;
            }
            infer_pass(&c, body);
            infer_pass(&c, body);

            eb_put(&e,
                   "static SpValue sp_aot_%s_%s(SpArena *arena, SpValue self, const SpValue *args, size_t argc)\n{\n",
                   cls_buf, mident);
            for (i = 0; i < c.nslots; i++) {
                if (c.ltypes[i] == LT_INT) {
                    eb_put(&e, "    int64_t s%zu = 0;\n", i);
                } else if (c.ltypes[i] == LT_DBL) {
                    eb_put(&e, "    double s%zu = 0.0;\n", i);
                } else {
                    eb_put(&e, "    SpValue s%zu = sp_value_nil();\n", i);
                }
            }
            eb_put(&e, "    (void)argc;\n");
            for (i = 0; i < minfo->param_count; i++) {
                if (c.ltypes[i] == LT_INT) {
                    eb_put(&e, "    s%zu = sp_aot_as_int(args[%zu]);\n", i, i);
                } else if (c.ltypes[i] == LT_DBL) {
                    eb_put(&e, "    s%zu = sp_aot_as_double(args[%zu]);\n", i,
                           i);
                } else {
                    eb_put(&e, "    s%zu = args[%zu];\n", i, i);
                }
            }
            emit_block(&c, body);
            eb_put(&e, "    return sp_value_nil();\n}\n\n");

            if (nent == capent) {
                size_t nc = capent == 0 ? 8 : capent * 2;
                AotEntry *nb = sp_arena_alloc(arena, nc * sizeof(AotEntry));

                if (nb == NULL) {
                    e.oom = true;
                    goto done;
                }
                if (entries != NULL) {
                    memcpy(nb, entries, capent * sizeof(AotEntry));
                }
                entries = nb;
                capent = nc;
            }
            snprintf(entries[nent].cls, 64, "%s", cls_buf);
            snprintf(entries[nent].method, 64, "%.*s", (int)mn->text_len,
                     mn->text);
            snprintf(entries[nent].fn, 160, "sp_aot_%s_%s", cls_buf, mident);
            nent++;
        }
    }

done:
    if (e.oom) {
        return false;
    }
    eb_put(&e, "static const SpAotMethod k_aot[] = {\n");
    {
        size_t i;

        for (i = 0; i < nent; i++) {
            eb_put(&e, "    { \"%s\", \"%s\", %s },\n", entries[i].cls,
                   entries[i].method, entries[i].fn);
        }
    }
    eb_put(&e,
           "};\n"
           "const SpAotMethod *sp_aot_k_table(void) { return k_aot; }\n"
           "size_t sp_aot_k_count(void) { return %zu; }\n",
           nent);
    if (e.buf != NULL) {
        e.buf[e.len] = '\0';
    }
    *out_c = e.buf;
    *out_len = e.len;
    return true;
}
