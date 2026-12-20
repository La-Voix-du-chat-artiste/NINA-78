/* bcvm.c — CP-39 : VM bytecode stack-machine (BYTECODE_CODING_PLAN.md).
 *
 * Un seul moteur d'exécution (bc_exec) interprète le code plat : la
 * pile de valeurs, les frames (sp_frame), le dispatch méthodes/builtin
 * réutilisent object/builtins/checked. Hors périmètre CP-37 (LIM-047) :
 * opcodes acteurs (OP_ACTOR_*) -> SP_ERR_UNSUPPORTED.
 */
#include <math.h>
#include <stdarg.h>
#include <string.h>

#include "bcvm.h"
#include "actor.h"
#include "builtins.h"
#include "checked.h"
#include "config.h"
#include "decimal.h"
#include "eval.h" /* CP-74 : sp_eval_set_prog_context */
#include "hash.h"
#include "env.h"
#include "object.h"
#include "property.h"
#include "vector.h"
#include "bytes.h"
#include "value.h"

typedef struct {
    SpArena *arena;
    SpDiag *diag;
    SpBytecode *bc;
    SpProgram *prog;
    SpEvalLimits limits;
    size_t steps;
    size_t call_depth;
    SpClass **klasses;   /* indexés comme prog->classes */
    SpObject *principal;
    SpFrame *frame;
    SpValue *stack;
    size_t sp;
    size_t stack_cap;
    SpActorSystem *actors;   /* CP-43 */
    SpActor *current_actor;  /* CP-43 */
} Bc;

/* CP-43 : contexte bytecode global pour le scheduler acteurs. */
static const SpBytecode *g_bc = NULL;
static const SpProgram *g_bc_prog = NULL;

void sp_bc_attach(const SpBytecode *bc, const SpProgram *prog)
{
    g_bc = bc;
    g_bc_prog = prog;
}

bool sp_bc_attached(void)
{
    return g_bc != NULL;
}

const SpBytecode *sp_bc_current(void)
{
    return g_bc;
}

const SpProgram *sp_bc_prog_current(void)
{
    return g_bc_prog;
}

uint32_t sp_bc_block_param_count(const SpBytecode *bc, uint32_t pc)
{
    size_t i;

    for (i = 0; i < bc->block_count; i++) {
        if (bc->block_pcs[i] == pc) {
            return bc->block_params[i];
        }
    }
    return 1;
}

uint32_t sp_bc_block_local_count(const SpBytecode *bc, uint32_t pc)
{
    size_t i;

    for (i = 0; i < bc->block_count; i++) {
        if (bc->block_pcs[i] == pc) {
            return bc->block_locals[i];
        }
    }
    return 0;
}

static void bc_fail(Bc *b, SpErrorCode code, uint32_t line, uint32_t col,
                    const char *fmt, ...)
    __attribute__((format(printf, 5, 6)));

static void bc_fail(Bc *b, SpErrorCode code, uint32_t line, uint32_t col,
                    const char *fmt, ...)
{
    va_list ap;

    va_start(ap, fmt);
    sp_diag_set_v(b->diag, code, line, col, fmt, ap);
    va_end(ap);
}

static const char *bc_sym(Bc *b, uint32_t sym)
{
    const char *bytes;
    size_t len;

    if (!sp_intern_name(&b->prog->names, sym, &bytes, &len)) {
        return "?";
    }
    return bytes;
}

static bool bc_push(Bc *b, SpValue v)
{
    if (b->sp == b->stack_cap) {
        size_t ncap = b->stack_cap == 0 ? 256 : b->stack_cap * 2;
        SpValue *ns = sp_arena_alloc(b->arena, ncap * sizeof(SpValue));

        if (ns == NULL) {
            bc_fail(b, SP_ERR_OUT_OF_MEMORY, 0, 0,
                    "budget d'arene epuise (pile bytecode)");
            return false;
        }
        if (b->sp > 0) {
            memcpy(ns, b->stack, b->sp * sizeof(SpValue));
        }
        b->stack = ns;
        b->stack_cap = ncap;
    }
    b->stack[b->sp++] = v;
    return true;
}

static bool bc_pop(Bc *b, SpValue *out)
{
    if (b->sp == 0) {
        bc_fail(b, SP_ERR_INTERNAL, 0, 0, "pile bytecode vide");
        return false;
    }
    *out = b->stack[--b->sp];
    return true;
}

static bool bc_step(Bc *b)
{
    if (b->limits.max_steps > 0 && b->steps >= b->limits.max_steps) {
        bc_fail(b, SP_ERR_LIMIT, 0, 0,
                "limite de pas d'evaluation atteinte (%zu)",
                b->limits.max_steps);
        return false;
    }
    b->steps++;
    return true;
}

static uint32_t bc_line(Bc *b, size_t pc)
{
    if (pc < b->bc->dbg_len) {
        return b->bc->lines[pc];
    }
    return 0;
}

static bool bc_arith(Bc *b, size_t pc, uint32_t op, SpValue a, SpValue c,
                     SpValue *out)
{
    int64_t x, y, r = 0;
    SpArithStatus st;

    if (op == OP_ADD && (a.tag == SP_VAL_STRING || c.tag == SP_VAL_STRING)) {
        SpString *s1, *s2, *res;
        char *buf;

        if (a.tag != SP_VAL_STRING || c.tag != SP_VAL_STRING) {
            bc_fail(b, SP_ERR_TYPE, bc_line(b, pc), 0,
                    "String + attend une chaîne");
            return false;
        }
        s1 = a.as.string;
        s2 = c.as.string;
        buf = sp_arena_alloc(b->arena, s1->len + s2->len + 1);
        if (buf == NULL) {
            bc_fail(b, SP_ERR_OUT_OF_MEMORY, 0, 0, "arene (concat)");
            return false;
        }
        memcpy(buf, s1->bytes, s1->len);
        memcpy(buf + s1->len, s2->bytes, s2->len);
        if (!sp_string_from_bytes(b->arena, buf, s1->len + s2->len, &res)) {
            bc_fail(b, SP_ERR_OUT_OF_MEMORY, 0, 0, "arene (concat)");
            return false;
        }
        *out = sp_value_string(res);
        return true;
    }
    /* CP-60 : arithmétique float si un opérande est float (promotion
     * en double ; division par zéro -> inf/nan, jamais d'erreur). */
    if (a.tag == SP_VAL_FLOAT || c.tag == SP_VAL_FLOAT) {
        double fa, fb, fr = 0.0;

        if (a.tag == SP_VAL_FLOAT) {
            fa = a.as.floating;
        } else if (a.tag == SP_VAL_INT) {
            fa = (double)a.as.integer;
        } else if (a.tag == SP_VAL_DECIMAL) {
            fa = (double)a.as.decimal / (double)SP_DEC_SCALE;
        } else {
            bc_fail(b, SP_ERR_TYPE, bc_line(b, pc), 0,
                    "nombre attendu pour cette operation");
            return false;
        }
        if (c.tag == SP_VAL_FLOAT) {
            fb = c.as.floating;
        } else if (c.tag == SP_VAL_INT) {
            fb = (double)c.as.integer;
        } else if (c.tag == SP_VAL_DECIMAL) {
            fb = (double)c.as.decimal / (double)SP_DEC_SCALE;
        } else {
            bc_fail(b, SP_ERR_TYPE, bc_line(b, pc), 0,
                    "nombre attendu pour cette operation");
            return false;
        }
        switch (op) {
        case OP_ADD: fr = fa + fb; break;
        case OP_SUB: fr = fa - fb; break;
        case OP_MUL: fr = fa * fb; break;
        case OP_DIV: fr = fa / fb; break;
        case OP_MOD: fr = fmod(fa, fb); break;
        default:
            bc_fail(b, SP_ERR_INTERNAL, 0, 0, "op arithmétique inconnu");
            return false;
        }
        *out = sp_value_float(fr);
        return true;
    }
    /* CP-48 : arithmétique décimale fixe si un opérande est décimal. */
    if (a.tag == SP_VAL_DECIMAL || c.tag == SP_VAL_DECIMAL) {
        int64_t da, db;
        SpDecStatus dst;

        if (a.tag == SP_VAL_DECIMAL) {
            da = a.as.decimal;
        } else if (sp_value_as_int(a, &x) &&
                   sp_dec_from_int(x, &da) == SP_DEC_OK) {
            /* promu */
        } else {
            bc_fail(b, SP_ERR_TYPE, bc_line(b, pc), 0,
                    "nombre attendu pour cette operation");
            return false;
        }
        if (c.tag == SP_VAL_DECIMAL) {
            db = c.as.decimal;
        } else if (sp_value_as_int(c, &y) &&
                   sp_dec_from_int(y, &db) == SP_DEC_OK) {
            /* promu */
        } else {
            bc_fail(b, SP_ERR_TYPE, bc_line(b, pc), 0,
                    "nombre attendu pour cette operation");
            return false;
        }
        switch (op) {
        case OP_ADD: dst = sp_dec_add(da, db, &r); break;
        case OP_SUB: dst = sp_dec_sub(da, db, &r); break;
        case OP_MUL: dst = sp_dec_mul(da, db, &r); break;
        case OP_DIV: dst = sp_dec_div(da, db, &r); break;
        case OP_MOD: dst = sp_dec_mod(da, db, &r); break;
        default:
            bc_fail(b, SP_ERR_INTERNAL, 0, 0, "op arithmétique inconnu");
            return false;
        }
        if (dst == SP_DEC_DIV_ZERO) {
            bc_fail(b, SP_ERR_DIVIDE_BY_ZERO, bc_line(b, pc), 0,
                    "division ou modulo par zero");
            return false;
        }
        if (dst != SP_DEC_OK) {
            bc_fail(b, SP_ERR_INTEGER_OVERFLOW, bc_line(b, pc), 0,
                    "debordement arithmétique (decimal)");
            return false;
        }
        *out = sp_value_decimal(r);
        return true;
    }
    if (!sp_value_as_int(a, &x) || !sp_value_as_int(c, &y)) {
        bc_fail(b, SP_ERR_TYPE, bc_line(b, pc), 0,
                "entier attendu pour cette operation");
        return false;
    }
    switch (op) {
    case OP_ADD: st = sp_checked_add_i64(x, y, &r); break;
    case OP_SUB: st = sp_checked_sub_i64(x, y, &r); break;
    case OP_MUL: st = sp_checked_mul_i64(x, y, &r); break;
    case OP_DIV: st = sp_checked_div_i64(x, y, &r); break;
    case OP_MOD: st = sp_checked_mod_i64(x, y, &r); break;
    default:
        bc_fail(b, SP_ERR_INTERNAL, 0, 0, "op arithmétique inconnu");
        return false;
    }
    if (st == SP_ARITH_DIV_ZERO) {
        bc_fail(b, SP_ERR_DIVIDE_BY_ZERO, bc_line(b, pc), 0,
                "division ou modulo par zero");
        return false;
    }
    if (st != SP_ARITH_OK) {
        bc_fail(b, SP_ERR_INTEGER_OVERFLOW, bc_line(b, pc), 0,
                "debordement arithmétique (int64)");
        return false;
    }
    *out = sp_value_int(r);
    return true;
}

static bool bc_cmp(Bc *b, size_t pc, uint32_t op, SpValue a, SpValue c,
                   SpValue *out)
{
    if (op == OP_EQ) {
        *out = sp_value_bool(sp_value_equal(a, c));
        return true;
    }
    if (op == OP_NE) {
        *out = sp_value_bool(!sp_value_equal(a, c));
        return true;
    }
    if (a.tag == SP_VAL_INT && c.tag == SP_VAL_INT) {
        int64_t x = a.as.integer, y = c.as.integer;
        bool r;

        switch (op) {
        case OP_LT: r = x < y; break;
        case OP_LE: r = x <= y; break;
        case OP_GT: r = x > y; break;
        case OP_GE: r = x >= y; break;
        default:
            bc_fail(b, SP_ERR_INTERNAL, 0, 0, "op comparaison inconnu");
            return false;
        }
        *out = sp_value_bool(r);
        return true;
    }
    /* CP-60 : comparaison de floats (promotion en double). */
    if (a.tag == SP_VAL_FLOAT || c.tag == SP_VAL_FLOAT) {
        double x, y;
        bool r;

        if (a.tag == SP_VAL_FLOAT) {
            x = a.as.floating;
        } else if (a.tag == SP_VAL_INT) {
            x = (double)a.as.integer;
        } else if (a.tag == SP_VAL_DECIMAL) {
            x = (double)a.as.decimal / (double)SP_DEC_SCALE;
        } else {
            goto bc_cmp_unsupported;
        }
        if (c.tag == SP_VAL_FLOAT) {
            y = c.as.floating;
        } else if (c.tag == SP_VAL_INT) {
            y = (double)c.as.integer;
        } else if (c.tag == SP_VAL_DECIMAL) {
            y = (double)c.as.decimal / (double)SP_DEC_SCALE;
        } else {
            goto bc_cmp_unsupported;
        }
        switch (op) {
        case OP_LT: r = x < y; break;
        case OP_LE: r = x <= y; break;
        case OP_GT: r = x > y; break;
        case OP_GE: r = x >= y; break;
        default:
            bc_fail(b, SP_ERR_INTERNAL, 0, 0, "op comparaison inconnu");
            return false;
        }
        *out = sp_value_bool(r);
        return true;
    }
    /* CP-48 : comparaison de décimaux (int promu, comparaison __int128
     * pour éviter tout débordement de la promotion). */
    if (a.tag == SP_VAL_DECIMAL || c.tag == SP_VAL_DECIMAL) {
        __int128 x, y;
        bool r;

        if (a.tag == SP_VAL_DECIMAL) {
            x = (__int128)a.as.decimal;
        } else if (a.tag == SP_VAL_INT) {
            x = (__int128)a.as.integer * SP_DEC_SCALE;
        } else {
            goto bc_cmp_unsupported;
        }
        if (c.tag == SP_VAL_DECIMAL) {
            y = (__int128)c.as.decimal;
        } else if (c.tag == SP_VAL_INT) {
            y = (__int128)c.as.integer * SP_DEC_SCALE;
        } else {
            goto bc_cmp_unsupported;
        }
        switch (op) {
        case OP_LT: r = x < y; break;
        case OP_LE: r = x <= y; break;
        case OP_GT: r = x > y; break;
        case OP_GE: r = x >= y; break;
        default:
            bc_fail(b, SP_ERR_INTERNAL, 0, 0, "op comparaison inconnu");
            return false;
        }
        *out = sp_value_bool(r);
        return true;
    }
    goto bc_cmp_unsupported;
bc_cmp_unsupported:
    bc_fail(b, SP_ERR_TYPE, bc_line(b, pc), 0,
            "comparaison non supportée pour ces types");
    return false;
}

static bool bc_exec(Bc *b, size_t start_pc, bool stop_at_return,
                    SpValue *ret);

/* Appel de méthode utilisateur : frame dédié + exécution du corps. */
static bool bc_call_method(Bc *b, size_t method_idx, SpObject *self,
                           SpValue *args, size_t argc, SpValue *out,
                           uint32_t line)
{
    const SpMethodInfo *mi = &b->prog->methods[method_idx];
    uint32_t body_pc = b->bc->method_pc[method_idx];
    SpFrame *saved = b->frame;
    size_t saved_depth = b->call_depth;
    SpFrame *frame = NULL;
    SpValue v = sp_value_nil();
    bool ok;

    if (argc != mi->param_count) {
        bc_fail(b, SP_ERR_ARITY, line, 0,
                "mauvaise arite pour '%s' : %zu argument(s) attendu(s), "
                "%zu fourni(s)", bc_sym(b, mi->name), mi->param_count, argc);
        return false;
    }
    if (b->call_depth >= b->limits.max_call_depth) {
        bc_fail(b, SP_ERR_LIMIT, line, 0,
                "profondeur d'appel depassee (limite %zu)",
                b->limits.max_call_depth);
        return false;
    }
    if (!sp_frame_new(b->arena, saved, self,
                      mi->param_count + mi->local_count, &frame)) {
        bc_fail(b, SP_ERR_OUT_OF_MEMORY, 0, 0, "arene (frame methode)");
        return false;
    }
    {
        size_t i;

        for (i = 0; i < argc; i++) {
            if (!sp_frame_set(frame, i, args[i])) {
                bc_fail(b, SP_ERR_INTERNAL, 0, 0, "slot de parametre invalide");
                return false;
            }
        }
    }
    b->frame = frame;
    b->call_depth = saved_depth + 1;
    ok = bc_exec(b, body_pc, true, &v);
    b->frame = saved;
    b->call_depth = saved_depth;
    if (!ok) {
        return false;
    }
    *out = v;
    return true;
}

/* Dispatch d'un appel sur récepteur objet : méthode utilisateur le long
 * de la chaîne d'héritage, sinon builtin sans récepteur, sinon erreur. */
static bool bc_dispatch_object(Bc *b, size_t pc, SpObject *self,
                               uint32_t sym, SpValue *args, size_t argc,
                               SpValue *out)
{
    int32_t ci = -1;
    size_t k;

    for (k = 0; k < b->prog->class_count; k++) {
        if (b->klasses[k] == self->klass) {
            ci = (int32_t)k;
            break;
        }
    }
    if (ci >= 0) {
        int32_t def_class = -1;
        int32_t mi = sp_resolve_find_method(b->prog, ci, sym, &def_class);

        if (mi >= 0) {
            return bc_call_method(b, (size_t)mi, self, args, argc, out,
                                  bc_line(b, pc));
        }
    }
    {
        SpBuiltinStatus st;
        bool ok = false;

        st = sp_builtin_dispatch(b->arena, b->diag, bc_sym(b, sym),
                                 strlen(bc_sym(b, sym)), false,
                                 sp_value_nil(), args, argc, bc_line(b, pc),
                                 0, out, &ok, b->actors, b->current_actor,
                                 NULL, SP_NODE_INVALID);
        if (st == SP_BUILTIN_NONE) {
            bc_fail(b, SP_ERR_NAME, bc_line(b, pc), 0,
                    "methode '%s' inconnue pour cet objet", bc_sym(b, sym));
            return false;
        }
        return st == SP_BUILTIN_ARITY ? false : ok;
    }
}

static bool bc_send(Bc *b, size_t pc, uint32_t sym, uint32_t argc,
                    bool with_block)
{
    SpValue recv;
    SpValue blk = sp_value_nil();
    SpValue *args = NULL;
    SpValue out = sp_value_nil();
    size_t i;

    if (with_block && !bc_pop(b, &blk)) {
        return false;
    }
    if (b->sp < argc + 1) {
        bc_fail(b, SP_ERR_INTERNAL, 0, 0, "pile insuffisante (send)");
        return false;
    }
    if (argc > 0) {
        args = sp_arena_alloc(b->arena, argc * sizeof(SpValue));
        if (args == NULL) {
            bc_fail(b, SP_ERR_OUT_OF_MEMORY, 0, 0, "arene (args send)");
            return false;
        }
    }
    for (i = 0; i < argc; i++) {
        args[i] = b->stack[b->sp - argc + i];
    }
    b->sp -= argc;
    if (!bc_pop(b, &recv)) {
        return false;
    }

    if (recv.tag == SP_VAL_OBJECT) {
        SpObject *obj = recv.as.object;

        if (with_block) {
            bc_fail(b, SP_ERR_UNSUPPORTED, bc_line(b, pc), 0,
                    "bloc attaché non supporté en bytecode (LIM-047)");
            return false;
        }
        if (!bc_dispatch_object(b, pc, obj, sym, args, argc, &out)) {
            return false;
        }
        return bc_push(b, out);
    }
    if (recv.tag == SP_VAL_NIL) {
        /* CP-62 : récepteur nil = appel builtin sans récepteur
         * (Graph.new / Graph.load compilés avec PUSH_NIL). */
        SpBuiltinStatus st;
        bool ok = false;

        st = sp_builtin_dispatch(b->arena, b->diag, bc_sym(b, sym),
                                 strlen(bc_sym(b, sym)), false, recv, args,
                                 argc, bc_line(b, pc), 0, &out, &ok,
                                 b->actors, b->current_actor, NULL,
                                 SP_NODE_INVALID);
        if (st == SP_BUILTIN_NONE) {
            bc_fail(b, SP_ERR_NAME, bc_line(b, pc), 0,
                    "methode '%s' inconnue", bc_sym(b, sym));
            return false;
        }
        if (st == SP_BUILTIN_ARITY) {
            return false;
        }
        return ok && bc_push(b, out);
    }
    if (recv.tag == SP_VAL_ARRAY || recv.tag == SP_VAL_STRING ||
        recv.tag == SP_VAL_HASH || recv.tag == SP_VAL_GRAPH || /* CP-49/62 */
        recv.tag == SP_VAL_PROPERTY || /* CP-64 */
        recv.tag == SP_VAL_VECTOR || /* CP-78 */
        recv.tag == SP_VAL_BYTES) {
        SpBuiltinStatus st;
        bool ok = false;
        /* CP-43 : en bytecode, le bloc attaché est passé comme pc */
        uint32_t blk_pc = SP_NODE_INVALID;

        if (with_block) {
            SpBlock *bp = NULL;
            uint32_t each_sym;
            const char *eb;
            size_t el;

            if (!sp_intern(&b->prog->names,
                           b->prog->lit_arena_ready ? b->prog->lit_arena
                                                    : b->arena,
                           "each", 4, &each_sym) ||
                !sp_intern_name(&b->prog->names, each_sym, &eb, &el) ||
                sym != each_sym) {
                bc_fail(b, SP_ERR_UNSUPPORTED, bc_line(b, pc), 0,
                        "bloc attaché supporté uniquement sur Array#each "
                        "ou Hash#each");
                return false;
            }
            if (recv.tag != SP_VAL_ARRAY && recv.tag != SP_VAL_HASH) {
                bc_fail(b, SP_ERR_UNSUPPORTED, bc_line(b, pc), 0,
                        "bloc attaché supporté uniquement sur Array#each "
                        "ou Hash#each");
                return false;
            }
            if (!sp_value_as_block(blk, &bp)) {
                bc_fail(b, SP_ERR_TYPE, bc_line(b, pc), 0,
                        "bloc attendu");
                return false;
            }
            blk_pc = bp->node; /* pc du corps en mode bytecode */
        }
        st = sp_builtin_dispatch(b->arena, b->diag, bc_sym(b, sym),
                                 strlen(bc_sym(b, sym)), true, recv, args,
                                 argc, bc_line(b, pc), 0, &out, &ok,
                                 b->actors, b->current_actor, NULL, blk_pc);
        if (st == SP_BUILTIN_NONE) {
            bc_fail(b, SP_ERR_NAME, bc_line(b, pc), 0,
                    "methode '%s' inconnue pour ce type", bc_sym(b, sym));
            return false;
        }
        if (st == SP_BUILTIN_ARITY) {
            return false;
        }
        return ok && bc_push(b, out);
    }
    if (recv.tag == SP_VAL_BLOCK) {
        /* Block#call : exécute le corps du bloc en bytecode */
        SpBlock *blk_v = recv.as.block;
        uint32_t body_pc;
        uint32_t pcount = sp_bc_block_param_count(b->bc, blk_v->node);
        uint32_t lcount = sp_bc_block_local_count(b->bc, blk_v->node);
        SpFrame *saved = b->frame;
        SpFrame *frame = NULL;
        SpValue v = sp_value_nil();
        bool ok;

        if (argc != pcount) {
            bc_fail(b, SP_ERR_ARITY, bc_line(b, pc), 0,
                    "mauvaise arite pour Block#call : %u argument(s) "
                    "attendu(s), %u fourni(s)", pcount, (unsigned)argc);
            return false;
        }
        /* le SpBlock porte le pc du corps (posé par OP_BLOCK_LIT) */
        body_pc = blk_v->node;
        if (!sp_frame_new(b->arena, saved,
                          saved != NULL ? saved->self : b->principal,
                          pcount + lcount, &frame)) {
            bc_fail(b, SP_ERR_OUT_OF_MEMORY, 0, 0, "arene (frame bloc)");
            return false;
        }
        for (i = 0; i < argc; i++) {
            if (!sp_frame_set(frame, i, args[i])) {
                return false;
            }
        }
        b->frame = frame;
        ok = bc_exec(b, body_pc, true, &v);
        b->frame = saved;
        if (!ok) {
            return false;
        }
        return bc_push(b, v);
    }
    bc_fail(b, SP_ERR_NAME, bc_line(b, pc), 0,
            "methode '%s' inconnue pour ce type", bc_sym(b, sym));
    return false;
}

/* Exécute depuis start_pc jusqu'à OP_HALT (stop_at_return=false) ou
 * OP_RETURN (stop_at_return=true, valeur dans *ret). */
static bool bc_exec(Bc *b, size_t start_pc, bool stop_at_return,
                    SpValue *ret)
{
    size_t pc = start_pc;

#ifdef __GNUC__
    /* CP-67 : dispatch computed-goto (DISCOVERY §37 étape 1). */
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wgnu-label-as-value"
#pragma clang diagnostic ignored "-Wgnu-statement-expression"
    static void *const dispatch[OP_KIND_COUNT] = {
        [OP_PUSH_INT] = &&L_OP_PUSH_INT,
        [OP_PUSH_STR] = &&L_OP_PUSH_STR,
        [OP_PUSH_NIL] = &&L_OP_PUSH_NIL,
        [OP_PUSH_TRUE] = &&L_OP_PUSH_TRUE,
        [OP_PUSH_FALSE] = &&L_OP_PUSH_FALSE,
        [OP_PUSH_SELF] = &&L_OP_PUSH_SELF,
        [OP_LOAD_LOCAL] = &&L_OP_LOAD_LOCAL,
        [OP_STORE_LOCAL] = &&L_OP_STORE_LOCAL,
        [OP_LOAD_IVAR] = &&L_OP_LOAD_IVAR,
        [OP_STORE_IVAR] = &&L_OP_STORE_IVAR,
        [OP_ADD] = &&L_OP_ADD,
        [OP_SUB] = &&L_OP_SUB,
        [OP_MUL] = &&L_OP_MUL,
        [OP_DIV] = &&L_OP_DIV,
        [OP_MOD] = &&L_OP_MOD,
        [OP_LT] = &&L_OP_LT,
        [OP_LE] = &&L_OP_LE,
        [OP_GT] = &&L_OP_GT,
        [OP_GE] = &&L_OP_GE,
        [OP_EQ] = &&L_OP_EQ,
        [OP_NE] = &&L_OP_NE,
        [OP_NEG] = &&L_OP_NEG,
        [OP_NOT] = &&L_OP_NOT,
        [OP_JMP] = &&L_OP_JMP,
        [OP_JMP_IF_FALSE] = &&L_OP_JMP_IF_FALSE,
        [OP_JMP_IF_TRUE] = &&L_OP_JMP_IF_TRUE,
        [OP_RETURN] = &&L_OP_RETURN,
        [OP_BREAK] = &&L_OP_BREAK,
        [OP_NEXT] = &&L_OP_NEXT,
        [OP_POP] = &&L_OP_POP,
        [OP_DUP] = &&L_OP_DUP,
        [OP_DUP2] = &&L_OP_DUP2,
        [OP_INDEX_SET] = &&L_OP_INDEX_SET,
        [OP_NEW] = &&L_OP_NEW,
        [OP_SEND] = &&L_OP_SEND,
        [OP_SEND_BLOCK] = &&L_OP_SEND_BLOCK,
        [OP_INDEX] = &&L_OP_INDEX,
        [OP_ARRAY_LIT] = &&L_OP_ARRAY_LIT,
        [OP_BLOCK_LIT] = &&L_OP_BLOCK_LIT,
        [OP_DEF_CLASS] = &&L_OP_DEF_CLASS,
        [OP_DEF_METHOD] = &&L_OP_DEF_METHOD,
        [OP_ACTOR_SPAWN] = &&L_OP_ACTOR_SPAWN,
        [OP_ACTOR_SEND] = &&L_OP_ACTOR_SEND,
        [OP_ACTOR_RECEIVE] = &&L_OP_ACTOR_RECEIVE,
        [OP_ACTOR_DRAIN] = &&L_OP_ACTOR_DRAIN,
        [OP_HALT] = &&L_OP_HALT,
        [OP_PUSH_DEC] = &&L_OP_PUSH_DEC,
        [OP_HASH_LIT] = &&L_OP_HASH_LIT,
        [OP_PUSH_FLOAT] = &&L_OP_PUSH_FLOAT,
        [OP_ADD_I64] = &&L_OP_ADD_I64, [OP_SUB_I64] = &&L_OP_SUB_I64,
        [OP_MUL_I64] = &&L_OP_MUL_I64, [OP_LT_I64] = &&L_OP_LT_I64,
        [OP_LE_I64] = &&L_OP_LE_I64, [OP_GT_I64] = &&L_OP_GT_I64,
        [OP_GE_I64] = &&L_OP_GE_I64, [OP_EQ_I64] = &&L_OP_EQ_I64,
        [OP_ADD_F64] = &&L_OP_ADD_F64, [OP_SUB_F64] = &&L_OP_SUB_F64,
        [OP_MUL_F64] = &&L_OP_MUL_F64,
    };
#pragma clang diagnostic pop
#define OP_CASE(x) L_##x:
#else
#define OP_CASE(x) case x:
#endif
    for (;;) {
        uint32_t op;
        uint32_t a1, a2;

        if (!bc_step(b)) {
            return false;
        }
        if (pc >= b->bc->code_len) {
            bc_fail(b, SP_ERR_INTERNAL, 0, 0, "pc hors code (bytecode)");
            return false;
        }
        op = b->bc->code[pc];
#ifdef __GNUC__
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wgnu-label-as-value"
        if (op >= OP_KIND_COUNT) goto L_OP_DEFAULT;
        goto *dispatch[op];
#pragma clang diagnostic pop
#else
        switch (op) {
#endif
        OP_CASE(OP_HALT)
            if (stop_at_return) {
                bc_fail(b, SP_ERR_INTERNAL, 0, 0,
                        "HALT dans un corps de méthode");
                return false;
            }
            return true;
        OP_CASE(OP_RETURN)
            if (!stop_at_return) {
                return true;
            }
            return bc_pop(b, ret);
        OP_CASE(OP_PUSH_INT)
            if (pc + 2 >= b->bc->code_len) {
                bc_fail(b, SP_ERR_INTERNAL, 0, 0, "PUSH_INT tronqué");
                return false;
            }
            {
                uint64_t v = (uint64_t)b->bc->code[pc + 1] |
                             ((uint64_t)b->bc->code[pc + 2] << 32);

                if (!bc_push(b, sp_value_int((int64_t)v))) {
                    return false;
                }
                pc += 3;
            }
            continue;
        OP_CASE(OP_PUSH_DEC) /* CP-48 */
            if (pc + 2 >= b->bc->code_len) {
                bc_fail(b, SP_ERR_INTERNAL, 0, 0, "PUSH_DEC tronqué");
                return false;
            }
            {
                uint64_t v = (uint64_t)b->bc->code[pc + 1] |
                             ((uint64_t)b->bc->code[pc + 2] << 32);

                if (!bc_push(b, sp_value_decimal((int64_t)v))) {
                    return false;
                }
                pc += 3;
            }
            continue;
        OP_CASE(OP_PUSH_FLOAT) { /* CP-60 */
            uint64_t bits;
            double d;

            if (pc + 2 >= b->bc->code_len) {
                bc_fail(b, SP_ERR_INTERNAL, 0, 0, "PUSH_FLOAT tronqué");
                return false;
            }
            bits = (uint64_t)b->bc->code[pc + 1] |
                   ((uint64_t)b->bc->code[pc + 2] << 32);
            memcpy(&d, &bits, sizeof(d));
            if (!bc_push(b, sp_value_float(d))) {
                return false;
            }
            pc += 3;
            continue;
        }
        OP_CASE(OP_PUSH_STR)
            a1 = b->bc->code[pc + 1];
            {
                uint32_t sym = b->bc->str_const[a1];
                const char *bytes;
                size_t len;
                SpString *s;

                if (!sp_intern_name(&b->prog->names, sym, &bytes, &len) ||
                    !sp_string_from_bytes(b->arena, bytes, len, &s)) {
                    bc_fail(b, SP_ERR_INTERNAL, 0, 0, "const chaîne illisible");
                    return false;
                }
                if (!bc_push(b, sp_value_string(s))) {
                    return false;
                }
                pc += 2;
            }
            continue;
        OP_CASE(OP_PUSH_NIL)
            if (!bc_push(b, sp_value_nil())) return false;
            pc += 1;
            continue;
        OP_CASE(OP_PUSH_TRUE)
            if (!bc_push(b, sp_value_bool(true))) return false;
            pc += 1;
            continue;
        OP_CASE(OP_PUSH_FALSE)
            if (!bc_push(b, sp_value_bool(false))) return false;
            pc += 1;
            continue;
        OP_CASE(OP_PUSH_SELF) {
            SpValue self = sp_value_nil();

            if (b->frame != NULL) {
                self = sp_value_object(b->frame->self);
            } else if (b->principal != NULL) {
                self = sp_value_object(b->principal);
            }
            if (!bc_push(b, self)) return false;
            pc += 1;
            continue;
        }
        OP_CASE(OP_LOAD_LOCAL)
            a1 = b->bc->code[pc + 1];
            {
                SpValue v;

                if (!sp_frame_get(b->frame, a1, &v)) {
                    bc_fail(b, SP_ERR_INTERNAL, bc_line(b, pc), 0,
                            "slot local invalide");
                    return false;
                }
                if (!bc_push(b, v)) return false;
                pc += 2;
            }
            continue;
        OP_CASE(OP_STORE_LOCAL)
            a1 = b->bc->code[pc + 1];
            {
                SpValue v;

                if (!bc_pop(b, &v) ||
                    !sp_frame_set(b->frame, a1, v)) {
                    bc_fail(b, SP_ERR_INTERNAL, bc_line(b, pc), 0,
                            "slot local invalide");
                    return false;
                }
                pc += 2;
            }
            continue;
        OP_CASE(OP_LOAD_IVAR)
            a1 = b->bc->code[pc + 1];
            {
                SpObject *self = b->frame != NULL ? b->frame->self
                                                  : b->principal;
                SpValue v;

                if (self == NULL ||
                    !sp_object_get_ivar(self, a1, &v)) {
                    bc_fail(b, SP_ERR_INTERNAL, bc_line(b, pc), 0,
                            "ivar illisible");
                    return false;
                }
                if (!bc_push(b, v)) return false;
                pc += 2;
            }
            continue;
        OP_CASE(OP_STORE_IVAR)
            a1 = b->bc->code[pc + 1];
            {
                SpObject *self = b->frame != NULL ? b->frame->self
                                                  : b->principal;
                SpValue v;

                if (!bc_pop(b, &v) || self == NULL ||
                    !sp_object_set_ivar(b->arena, self, a1, v)) {
                    bc_fail(b, SP_ERR_INTERNAL, bc_line(b, pc), 0,
                            "ivar inécrivable");
                    return false;
                }
                pc += 2;
            }
            continue;
        OP_CASE(OP_ADD) OP_CASE(OP_SUB) OP_CASE(OP_MUL) OP_CASE(OP_DIV) OP_CASE(OP_MOD) {
            SpValue x, y, r;

            if (!bc_pop(b, &y) || !bc_pop(b, &x) ||
                !bc_arith(b, pc, op, x, y, &r) || !bc_push(b, r)) {
                return false;
            }
            pc += 1;
            continue;
        }
        OP_CASE(OP_LT) OP_CASE(OP_LE) OP_CASE(OP_GT) OP_CASE(OP_GE)
        OP_CASE(OP_EQ) OP_CASE(OP_NE) {
            SpValue x, y, r;

            if (!bc_pop(b, &y) || !bc_pop(b, &x) ||
                !bc_cmp(b, pc, op, x, y, &r) || !bc_push(b, r)) {
                return false;
            }
            pc += 1;
            continue;
        }
        /* CP-80 : opcodes spécialisés --infer. Chemin rapide si les tags
         * correspondent à l'inférence, sinon fallback générique (même
         * sémantique, y compris SP_ERR_TYPE/DIV_ZERO). */
        OP_CASE(OP_ADD_I64) OP_CASE(OP_SUB_I64) OP_CASE(OP_MUL_I64) {
            SpValue x, y, r;
            uint32_t gen = op == OP_ADD_I64 ? OP_ADD
                           : op == OP_SUB_I64 ? OP_SUB : OP_MUL;

            if (!bc_pop(b, &y) || !bc_pop(b, &x)) {
                return false;
            }
            if (x.tag == SP_VAL_INT && y.tag == SP_VAL_INT) {
                int64_t rr = 0;
                SpArithStatus st = op == OP_ADD_I64
                                       ? sp_checked_add_i64(x.as.integer,
                                                            y.as.integer, &rr)
                                       : op == OP_SUB_I64
                                             ? sp_checked_sub_i64(x.as.integer,
                                                                y.as.integer,
                                                                &rr)
                                             : sp_checked_mul_i64(x.as.integer,
                                                                  y.as.integer,
                                                                  &rr);

                if (st != SP_ARITH_OK) {
                    bc_fail(b, st == SP_ARITH_DIV_ZERO
                                  ? SP_ERR_DIVIDE_BY_ZERO
                                  : SP_ERR_INTEGER_OVERFLOW,
                            bc_line(b, pc), 0, "overflow entier");
                    return false;
                }
                r = sp_value_int(rr);
            } else if (!bc_arith(b, pc, gen, x, y, &r)) {
                return false;
            }
            if (!bc_push(b, r)) {
                return false;
            }
            pc += 1;
            continue;
        }
        OP_CASE(OP_LT_I64) OP_CASE(OP_LE_I64) OP_CASE(OP_GT_I64)
        OP_CASE(OP_GE_I64) OP_CASE(OP_EQ_I64) {
            SpValue x, y, r;
            uint32_t gen = op == OP_LT_I64 ? OP_LT
                           : op == OP_LE_I64 ? OP_LE
                           : op == OP_GT_I64 ? OP_GT
                           : op == OP_GE_I64 ? OP_GE : OP_EQ;

            if (!bc_pop(b, &y) || !bc_pop(b, &x)) {
                return false;
            }
            if (x.tag == SP_VAL_INT && y.tag == SP_VAL_INT) {
                int64_t a = x.as.integer, c = y.as.integer;
                bool res = op == OP_LT_I64 ? a < c
                           : op == OP_LE_I64 ? a <= c
                           : op == OP_GT_I64 ? a > c
                           : op == OP_GE_I64 ? a >= c : a == c;

                r = sp_value_bool(res);
            } else if (!bc_cmp(b, pc, gen, x, y, &r)) {
                return false;
            }
            if (!bc_push(b, r)) {
                return false;
            }
            pc += 1;
            continue;
        }
        OP_CASE(OP_ADD_F64) OP_CASE(OP_SUB_F64) OP_CASE(OP_MUL_F64) {
            SpValue x, y, r;
            uint32_t gen = op == OP_ADD_F64 ? OP_ADD
                           : op == OP_SUB_F64 ? OP_SUB : OP_MUL;

            if (!bc_pop(b, &y) || !bc_pop(b, &x)) {
                return false;
            }
            if (x.tag == SP_VAL_FLOAT && y.tag == SP_VAL_FLOAT) {
                double a = x.as.floating, c = y.as.floating;

                r = sp_value_float(op == OP_ADD_F64 ? a + c
                                     : op == OP_SUB_F64 ? a - c : a * c);
            } else if (!bc_arith(b, pc, gen, x, y, &r)) {
                return false;
            }
            if (!bc_push(b, r)) {
                return false;
            }
            pc += 1;
            continue;
        }
        OP_CASE(OP_NEG) {
            SpValue x;
            int64_t v, r = 0;

            if (!bc_pop(b, &x)) {
                return false;
            }
            if (x.tag == SP_VAL_FLOAT) { /* CP-60 */
                if (!bc_push(b, sp_value_float(-x.as.floating))) {
                    return false;
                }
                pc += 1;
                continue;
            }
            if (x.tag == SP_VAL_DECIMAL) { /* CP-48 */
                if (sp_dec_neg(x.as.decimal, &r) != SP_DEC_OK) {
                    bc_fail(b, SP_ERR_INTEGER_OVERFLOW, bc_line(b, pc), 0,
                            "debordement arithmétique (decimal)");
                    return false;
                }
                if (!bc_push(b, sp_value_decimal(r))) {
                    return false;
                }
                pc += 1;
                continue;
            }
            if (!sp_value_as_int(x, &v)) {
                bc_fail(b, SP_ERR_TYPE, bc_line(b, pc), 0,
                        "entier attendu (négation)");
                return false;
            }
            if (sp_checked_neg_i64(v, &r) != SP_ARITH_OK) {
                bc_fail(b, SP_ERR_INTEGER_OVERFLOW, bc_line(b, pc), 0,
                        "debordement arithmétique (int64)");
                return false;
            }
            if (!bc_push(b, sp_value_int(r))) {
                return false;
            }
            pc += 1;
            continue;
        }
        OP_CASE(OP_NOT) {
            SpValue x;

            if (!bc_pop(b, &x) ||
                !bc_push(b, sp_value_bool(!sp_value_truthy(x)))) {
                return false;
            }
            pc += 1;
            continue;
        }
        OP_CASE(OP_JMP) {
            int64_t d = (int32_t)b->bc->code[pc + 1];

            pc = (size_t)((int64_t)pc + 2 + d);
            continue;
        }
        OP_CASE(OP_JMP_IF_FALSE)
            a1 = b->bc->code[pc + 1];
            {
                SpValue v;

                if (!bc_pop(b, &v)) return false;
                if (!sp_value_truthy(v)) {
                    pc = (size_t)((int64_t)pc + 2 + (int32_t)a1);
                } else {
                    pc += 2;
                }
            }
            continue;
        OP_CASE(OP_JMP_IF_TRUE)
            a1 = b->bc->code[pc + 1];
            {
                SpValue v;

                if (!bc_pop(b, &v)) return false;
                if (sp_value_truthy(v)) {
                    pc = (size_t)((int64_t)pc + 2 + (int32_t)a1);
                } else {
                    pc += 2;
                }
            }
            continue;
        OP_CASE(OP_POP) {
            SpValue v;

            if (!bc_pop(b, &v)) return false;
            pc += 1;
            continue;
        }
        OP_CASE(OP_DUP) {
            if (b->sp == 0) {
                bc_fail(b, SP_ERR_INTERNAL, 0, 0, "DUP sur pile vide");
                return false;
            }
            if (!bc_push(b, b->stack[b->sp - 1])) {
                return false;
            }
            pc += 1;
            continue;
        }
        OP_CASE(OP_DUP2) {
            if (b->sp < 2) {
                bc_fail(b, SP_ERR_INTERNAL, 0, 0, "DUP2 sur pile insuffisante");
                return false;
            }
            if (!bc_push(b, b->stack[b->sp - 2]) ||
                !bc_push(b, b->stack[b->sp - 2])) {
                return false;
            }
            pc += 1;
            continue;
        }
        OP_CASE(OP_BREAK)
        OP_CASE(OP_NEXT) {
            int64_t d = (int32_t)b->bc->code[pc + 1];

            pc = (size_t)((int64_t)pc + 2 + d);
            continue;
        }
        OP_CASE(OP_INDEX) {
            SpValue idx, recv, r;
            size_t norm;

            if (!bc_pop(b, &idx) || !bc_pop(b, &recv)) {
                return false;
            }
            if (recv.tag == SP_VAL_ARRAY) {
                if (idx.tag != SP_VAL_INT ||
                    sp_array_normalize_index(sp_array_length(recv.as.array),
                                             idx.as.integer, &norm) !=
                        SP_INDEX_OK ||
                    sp_array_get(recv.as.array, (int64_t)norm, &r) != SP_INDEX_OK) {
                    r = sp_value_nil(); /* lecture hors bornes -> nil (Ruby) */
                }
            } else if (recv.tag == SP_VAL_HASH) { /* CP-49 */
                SpString *ks = NULL;

                if (idx.tag != SP_VAL_STRING ||
                    !sp_value_as_string(idx, &ks)) {
                    bc_fail(b, SP_ERR_TYPE, bc_line(b, pc), 0,
                            "cle de hash : String attendue (MVP)");
                    return false;
                }
                if (!sp_hash_get(recv.as.hash, ks, &r)) {
                    r = sp_value_nil();
                }
            } else if (recv.tag == SP_VAL_PROPERTY) { /* CP-64 */
                SpString *ks = NULL;

                if (idx.tag != SP_VAL_STRING ||
                    !sp_value_as_string(idx, &ks)) {
                    bc_fail(b, SP_ERR_TYPE, bc_line(b, pc), 0,
                            "cle de Property : String attendue");
                    return false;
                }
                if (!sp_hash_get(recv.as.property->data, ks, &r)) {
                    r = sp_value_nil();
                }
            } else if (recv.tag == SP_VAL_VECTOR) { /* CP-78 : v[i] inline */
                SpVector *vec = NULL;
                double d;

                if (idx.tag != SP_VAL_INT ||
                    !sp_value_as_vector(recv, &vec) || vec == NULL) {
                    bc_fail(b, SP_ERR_TYPE, bc_line(b, pc), 0,
                            "Vector#[] attend un entier");
                    return false;
                }
                if (sp_vector_get(vec, idx.as.integer, &d) != SP_INDEX_OK) {
                    r = sp_value_nil();
                } else {
                    r = sp_value_float(d);
                }
            } else if (recv.tag == SP_VAL_BYTES) {
                SpBytes *bytes = NULL;
                uint8_t byte = 0;

                if (idx.tag != SP_VAL_INT ||
                    !sp_value_as_bytes(recv, &bytes) || bytes == NULL) {
                    bc_fail(b, SP_ERR_TYPE, bc_line(b, pc), 0,
                            "Bytes#[] attend un entier");
                    return false;
                }
                if (sp_bytes_get(bytes, idx.as.integer, &byte) != SP_INDEX_OK) {
                    r = sp_value_nil();
                } else {
                    r = sp_value_int((int64_t)byte);
                }
            } else if (recv.tag == SP_VAL_STRING) { /* CP-76/77 : String#[] inline (pas de builtin dispatch) */
                SpString *s = NULL;

                if (idx.tag != SP_VAL_INT ||
                    !sp_value_as_string(recv, &s) || s == NULL) {
                    bc_fail(b, SP_ERR_TYPE, bc_line(b, pc), 0,
                            "String#[] attend un entier");
                    return false;
                }
                if (idx.as.integer < 0 ||
                    (size_t)idx.as.integer >= s->len) {
                    r = sp_value_nil();
                } else {
                    SpString *out = NULL;

                    if (!sp_string_from_bytes(b->arena,
                                              s->bytes + idx.as.integer, 1,
                                              &out)) {
                        bc_fail(b, SP_ERR_OUT_OF_MEMORY, bc_line(b, pc), 0,
                                "arene saturee (String#[])");
                        return false;
                    }
                    r = sp_value_string(out);
                }
            } else {
                bc_fail(b, SP_ERR_UNSUPPORTED, bc_line(b, pc), 0,
                        "index non supporté pour ce type");
                return false;
            }
            if (!bc_push(b, r)) return false;
            pc += 1;
            continue;
        }
        OP_CASE(OP_INDEX_SET) {
            SpValue val, idx, recv;

            if (!bc_pop(b, &val) || !bc_pop(b, &idx) || !bc_pop(b, &recv)) {
                return false;
            }
            if (recv.tag == SP_VAL_HASH) { /* CP-49 */
                SpString *ks = NULL;

                if (idx.tag != SP_VAL_STRING ||
                    !sp_value_as_string(idx, &ks)) {
                    bc_fail(b, SP_ERR_TYPE, bc_line(b, pc), 0,
                            "cle de hash : String attendue (MVP)");
                    return false;
                }
                if (!sp_hash_set(b->arena, recv.as.hash, ks, val)) {
                    bc_fail(b, SP_ERR_OUT_OF_MEMORY, bc_line(b, pc), 0,
                            "arene saturee (hash)");
                    return false;
                }
            } else if (recv.tag == SP_VAL_PROPERTY) { /* CP-64 : set + save auto */
                SpString *ks = NULL;
                SpPropStatus ps;

                if (idx.tag != SP_VAL_STRING ||
                    !sp_value_as_string(idx, &ks)) {
                    bc_fail(b, SP_ERR_TYPE, bc_line(b, pc), 0,
                            "cle de Property : String attendue");
                    return false;
                }
                if (!sp_hash_set(b->arena, recv.as.property->data, ks,
                                 val)) {
                    bc_fail(b, SP_ERR_OUT_OF_MEMORY, bc_line(b, pc), 0,
                            "arene saturee (Property)");
                    return false;
                }
                ps = sp_property_save(b->arena, recv.as.property);
                if (ps != SP_PROP_OK) {
                    bc_fail(b, ps == SP_PROP_IO ? SP_ERR_IO
                                : ps == SP_PROP_UNSUPPORTED
                                    ? SP_ERR_UNSUPPORTED
                                : ps == SP_PROP_LIMIT ? SP_ERR_LIMIT
                                                      : SP_ERR_OUT_OF_MEMORY,
                            bc_line(b, pc), 0,
                            "Property: echec du save automatique");
                    return false;
                }
            } else if (recv.tag == SP_VAL_VECTOR) { /* CP-78 : taille fixe */
                SpVector *vec = NULL;
                double d;

                if (idx.tag != SP_VAL_INT ||
                    !sp_value_as_vector(recv, &vec) || vec == NULL) {
                    bc_fail(b, SP_ERR_TYPE, bc_line(b, pc), 0,
                            "Vector#[]= attend un entier");
                    return false;
                }
                if (val.tag == SP_VAL_FLOAT) {
                    d = val.as.floating;
                } else if (val.tag == SP_VAL_INT) {
                    d = (double)val.as.integer;
                } else if (val.tag == SP_VAL_DECIMAL) { /* CP-48 */
                    d = (double)val.as.decimal / (double)SP_DEC_SCALE;
                } else {
                    bc_fail(b, SP_ERR_TYPE, bc_line(b, pc), 0,
                            "Vector#[]= attend un Float, Decimal ou Integer");
                    return false;
                }
                if (sp_vector_set(vec, idx.as.integer, d) != SP_INDEX_OK) {
                    bc_fail(b, SP_ERR_INDEX, bc_line(b, pc), 0,
                            "index hors bornes (Vector taille %zu)", vec->len);
                    return false;
                }
            } else if (recv.tag == SP_VAL_BYTES) {
                SpBytes *bytes = NULL;

                if (idx.tag != SP_VAL_INT || val.tag != SP_VAL_INT ||
                    !sp_value_as_bytes(recv, &bytes) || bytes == NULL) {
                    bc_fail(b, SP_ERR_TYPE, bc_line(b, pc), 0,
                            "Bytes#[]= attend un entier et un octet");
                    return false;
                }
                if (val.as.integer < 0 || val.as.integer > 255) {
                    bc_fail(b, SP_ERR_TYPE, bc_line(b, pc), 0,
                            "Bytes#[]= attend un entier entre 0 et 255");
                    return false;
                }
                if (sp_bytes_set(bytes, idx.as.integer,
                                 (uint8_t)val.as.integer) != SP_INDEX_OK) {
                    bc_fail(b, SP_ERR_INDEX, bc_line(b, pc), 0,
                            "index hors bornes (Bytes taille %zu)",
                            sp_bytes_length(bytes));
                    return false;
                }
            } else if (recv.tag != SP_VAL_ARRAY || idx.tag != SP_VAL_INT) {
                bc_fail(b, SP_ERR_INDEX, bc_line(b, pc), 0,
                        "index hors bornes");
                return false;
            } else {
                SpIndexStatus st;

                (void)sp_array_set_extend(b->arena, recv.as.array,
                                          idx.as.integer, val, &st);
                if (st != SP_INDEX_OK) {
                    bc_fail(b, SP_ERR_INDEX, bc_line(b, pc), 0,
                            "index hors bornes");
                    return false;
                }
            }
            if (!bc_push(b, val)) return false;
            pc += 1;
            continue;
        }
        OP_CASE(OP_ARRAY_LIT)
            a1 = b->bc->code[pc + 1];
            {
                SpArray *arr = sp_array_new(b->arena);
                size_t i;

                if (arr == NULL) {
                    bc_fail(b, SP_ERR_OUT_OF_MEMORY, 0, 0, "arene (array)");
                    return false;
                }
                if (b->sp < a1) {
                    bc_fail(b, SP_ERR_INTERNAL, 0, 0, "pile insuffisante");
                    return false;
                }
                for (i = 0; i < a1; i++) {
                    if (!sp_array_push(b->arena, arr,
                                       b->stack[b->sp - a1 + i])) {
                        bc_fail(b, SP_ERR_OUT_OF_MEMORY, 0, 0,
                                "arene (array lit)");
                        return false;
                    }
                }
                b->sp -= a1;
                if (!bc_push(b, sp_value_array(arr))) return false;
                pc += 2;
            }
            continue;
        OP_CASE(OP_HASH_LIT) /* CP-49 : a1 paires (2*a1 valeurs sur la pile) */
            a1 = b->bc->code[pc + 1];
            {
                SpHash *h = sp_hash_new(b->arena);
                size_t i;

                if (h == NULL) {
                    bc_fail(b, SP_ERR_OUT_OF_MEMORY, 0, 0, "arene (hash)");
                    return false;
                }
                if (b->sp < 2 * a1) {
                    bc_fail(b, SP_ERR_INTERNAL, 0, 0, "pile insuffisante");
                    return false;
                }
                for (i = 0; i < a1; i++) {
                    SpValue k = b->stack[b->sp - 2 * a1 + 2 * i];
                    SpValue v = b->stack[b->sp - 2 * a1 + 2 * i + 1];
                    SpString *ks = NULL;

                    if (k.tag != SP_VAL_STRING ||
                        !sp_value_as_string(k, &ks)) {
                        bc_fail(b, SP_ERR_TYPE, bc_line(b, pc), 0,
                                "cle de hash : String attendue (MVP)");
                        return false;
                    }
                    if (!sp_hash_set(b->arena, h, ks, v)) {
                        bc_fail(b, SP_ERR_OUT_OF_MEMORY, 0, 0,
                                "arene (hash lit)");
                        return false;
                    }
                }
                b->sp -= 2 * a1;
                if (!bc_push(b, sp_value_hash(h))) return false;
                pc += 2;
            }
            continue;
        OP_CASE(OP_BLOCK_LIT)
            a1 = b->bc->code[pc + 1];
            {
                SpBlock *blk = sp_arena_alloc(b->arena, sizeof(SpBlock));

                if (blk == NULL) {
                    bc_fail(b, SP_ERR_OUT_OF_MEMORY, 0, 0, "arene (bloc)");
                    return false;
                }
                blk->node = a1; /* pc du corps (réinterprété en bytecode) */
                if (!bc_push(b, sp_value_block(blk))) return false;
                pc += 2;
            }
            continue;
        OP_CASE(OP_NEW)
            a1 = b->bc->code[pc + 1];
            a2 = b->bc->code[pc + 2];
            {
                SpObject *obj;
                SpValue *args = NULL;
                size_t i;

                if (a1 >= b->prog->class_count) {
                    bc_fail(b, SP_ERR_INTERNAL, 0, 0, "classe inconnue (new)");
                    return false;
                }
                obj = sp_object_new(b->arena, b->klasses[a1]);
                if (obj == NULL) {
                    bc_fail(b, SP_ERR_OUT_OF_MEMORY, 0, 0, "arene (new)");
                    return false;
                }
                if (a2 > 0) {
                    args = sp_arena_alloc(b->arena, a2 * sizeof(SpValue));
                    if (args == NULL) {
                        bc_fail(b, SP_ERR_OUT_OF_MEMORY, 0, 0, "arene (new)");
                        return false;
                    }
                }
                if (b->sp < a2) {
                    bc_fail(b, SP_ERR_INTERNAL, 0, 0, "pile insuffisante (new)");
                    return false;
                }
                for (i = 0; i < a2; i++) {
                    args[i] = b->stack[b->sp - a2 + i];
                }
                b->sp -= a2;
                {
                    uint32_t init_sym;
                    int32_t m;
                    int32_t def_class = -1;

                    if (!sp_intern(&b->prog->names,
                                   b->prog->lit_arena_ready
                                       ? b->prog->lit_arena
                                       : b->arena,
                                   "initialize", 10, &init_sym)) {
                        bc_fail(b, SP_ERR_OUT_OF_MEMORY, 0, 0, "arene (new)");
                        return false;
                    }
                    m = sp_resolve_find_method(b->prog, (int32_t)a1,
                                               init_sym, &def_class);
                    if (m >= 0) {
                        SpValue ignored;

                        if (!bc_call_method(b, (size_t)m, obj, args, a2,
                                            &ignored, bc_line(b, pc))) {
                            return false;
                        }
                    }
                }
                if (!bc_push(b, sp_value_object(obj))) return false;
                pc += 3;
            }
            continue;
        OP_CASE(OP_SEND)
            a1 = b->bc->code[pc + 1];
            a2 = b->bc->code[pc + 2];
            if (!bc_send(b, pc, a1, a2, false)) return false;
            pc += 3;
            continue;
        OP_CASE(OP_SEND_BLOCK)
            a1 = b->bc->code[pc + 1];
            a2 = b->bc->code[pc + 2];
            if (!bc_send(b, pc, a1, a2, true)) return false;
            pc += 3;
            continue;
        OP_CASE(OP_DEF_CLASS)
            a1 = b->bc->code[pc + 1];
            a2 = b->bc->code[pc + 2];
            {
                SpClass *sup = (a2 == 0xFFFFFFFFu) ? NULL : b->klasses[a2];

                if (a1 >= b->prog->class_count) {
                    bc_fail(b, SP_ERR_INTERNAL, 0, 0, "classe inconnue (def)");
                    return false;
                }
                if (b->klasses[a1] == NULL) {
                    b->klasses[a1] = sp_class_new(
                        b->arena, b->prog->classes[a1].name, sup);
                }
                if (b->klasses[a1] == NULL) {
                    bc_fail(b, SP_ERR_OUT_OF_MEMORY, 0, 0, "arene (def class)");
                    return false;
                }
                pc += 3;
            }
            continue;
        OP_CASE(OP_DEF_METHOD)
            /* enregistré statiquement via method_pc : rien à faire */
            pc += 6;
            continue;
        OP_CASE(OP_ACTOR_SPAWN) OP_CASE(OP_ACTOR_SEND)
        OP_CASE(OP_ACTOR_RECEIVE) OP_CASE(OP_ACTOR_DRAIN) {
            /* CP-43 : délègue aux builtins acteur (comme l'AST) */
            static const char *names[] = { "actor_spawn", "actor_send",
                                           "actor_receive", "actor_drain" };
            uint32_t which = op - OP_ACTOR_SPAWN;
            SpValue out = sp_value_nil();
            bool ok = false;
            SpBuiltinStatus st;
            SpValue sargs[2];
            size_t sargc = 0;

            if (op == OP_ACTOR_SPAWN) {
                /* opérandes : deux symboles (classe, méthode) -> chaînes */
                uint32_t cs = b->bc->code[pc + 1];
                uint32_t ms = b->bc->code[pc + 2];
                const char *cb, *mb;
                size_t cl, ml;

                if (!sp_intern_name(&b->prog->names, cs, &cb, &cl) ||
                    !sp_intern_name(&b->prog->names, ms, &mb, &ml) ||
                    !sp_string_from_bytes(b->arena, cb, cl, &sargs[0].as.string) ||
                    !sp_string_from_bytes(b->arena, mb, ml, &sargs[1].as.string)) {
                    bc_fail(b, SP_ERR_INTERNAL, 0, 0, "actor_spawn (bc)");
                    return false;
                }
                sargs[0] = sp_value_string(sargs[0].as.string);
                sargs[1] = sp_value_string(sargs[1].as.string);
                sargc = 2;
                pc += 3;
            } else if (op == OP_ACTOR_SEND) {
                if (!bc_pop(b, &sargs[0])) {
                    return false;
                }
                sargc = 1;
                pc += 2;
            } else {
                pc += 1;
            }
            st = sp_builtin_dispatch(b->arena, b->diag, names[which],
                                     strlen(names[which]), false,
                                     sp_value_nil(), sargs, sargc,
                                     bc_line(b, pc), 0, &out, &ok,
                                     b->actors, b->current_actor, NULL,
                                     SP_NODE_INVALID);
            if (st != SP_BUILTIN_DONE || !ok) {
                return false;
            }
            if (op != OP_ACTOR_RECEIVE && op != OP_ACTOR_DRAIN) {
                if (!bc_push(b, out)) {
                    return false;
                }
            } else if (op == OP_ACTOR_RECEIVE) {
                if (!bc_push(b, out)) {
                    return false;
                }
            }
            continue;
        }
#ifdef __GNUC__
        L_OP_DEFAULT:
#else
        default:
#endif
            bc_fail(b, SP_ERR_INTERNAL, bc_line(b, pc), 0,
                    "opcode inconnu %u", op);
            return false;
#ifndef __GNUC__
        }
#endif
    }
}

bool sp_bc_run_ex(SpArena *arena, SpDiag *diag, SpBytecode *bc,
                  SpProgram *prog, const SpEvalLimits *limits,
                  SpActorSystem *actors)
{
    Bc b;
    SpEvalLimits def;
    SpFrame *root = NULL;
    SpClass *obj_class = NULL;
    uint32_t obj_sym;
    bool ok;

    if (limits == NULL) {
        def.max_steps = SP_DEFAULT_MAX_STEPS;
        def.max_call_depth = SP_DEFAULT_MAX_CALL_DEPTH;
        def.contracts_disabled = false;
        limits = &def;
    }
    memset(&b, 0, sizeof(b));
    b.arena = arena;
    b.diag = diag;
    b.bc = bc;
    b.prog = prog;
    b.limits = *limits;
    b.actors = actors; /* CP-43 */
    sp_bc_attach(bc, prog);

    b.klasses = sp_arena_alloc(arena,
                               prog->class_count * sizeof(SpClass *));
    if (b.klasses == NULL && prog->class_count > 0) {
        sp_diag_set(diag, SP_ERR_OUT_OF_MEMORY, 0, 0, "arene (klasses)");
        return false;
    }
    /* Class metadata is static, just as in the AST evaluator. Required
     * files are emitted after the main statements, so waiting for
     * OP_DEF_CLASS would leave OP_NEW with NULL class slots. */
    {
        size_t k;

        for (k = 0; k < prog->class_count; k++) {
            int32_t sup = prog->classes[k].super;
            SpClass *parent = NULL;

            if (sup >= 0) {
                if ((size_t)sup >= k) {
                    sp_diag_set(diag, SP_ERR_INTERNAL, 0, 0,
                                "ordre de classes incoherent (bytecode)");
                    return false;
                }
                parent = b.klasses[sup];
            }
            b.klasses[k] = sp_class_new(arena, prog->classes[k].name, parent);
            if (b.klasses[k] == NULL) {
                sp_diag_set(diag, SP_ERR_OUT_OF_MEMORY, 0, 0,
                            "arene (classes bytecode)");
                return false;
            }
        }
    }
    sp_eval_set_prog_context(prog, &b.klasses); /* CP-74 : require */
    /* classe racine Object + objet principal */
    if (!sp_intern(&prog->names, arena, "Object", 6, &obj_sym)) {
        sp_diag_set(diag, SP_ERR_OUT_OF_MEMORY, 0, 0, "arene (Object)");
        return false;
    }
    obj_class = sp_class_new(arena, obj_sym, NULL);
    if (obj_class == NULL) {
        sp_diag_set(diag, SP_ERR_OUT_OF_MEMORY, 0, 0, "arene (Object)");
        return false;
    }
    b.principal = sp_object_new(arena, obj_class);
    if (b.principal == NULL) {
        sp_diag_set(diag, SP_ERR_OUT_OF_MEMORY, 0, 0, "arene (principal)");
        return false;
    }
    if (!sp_frame_new(arena, NULL, b.principal, prog->top_local_count,
                      &root)) {
        sp_diag_set(diag, SP_ERR_OUT_OF_MEMORY, 0, 0, "arene (frame racine)");
        return false;
    }
    b.frame = root;

    ok = bc_exec(&b, 0, false, NULL);
    return ok;
}

bool sp_bc_run(SpArena *arena, SpDiag *diag, SpBytecode *bc,
               SpProgram *prog, const SpEvalLimits *limits)
{
    return sp_bc_run_ex(arena, diag, bc, prog, limits, NULL);
}

/* CP-43 : retrouve l'index de classe par nom. */
static int32_t bc_class_by_name(const SpProgram *prog, const char *name)
{
    size_t i;

    for (i = 0; i < prog->class_count; i++) {
        const char *b;
        size_t l;

        if (sp_intern_name(&prog->names, prog->classes[i].name, &b, &l) &&
            l == strlen(name) && memcmp(b, name, l) == 0) {
            return (int32_t)i;
        }
    }
    return -1;
}

/* CP-43 : exécute la méthode d'instance d'un acteur en bytecode. */
bool sp_bc_run_actor(SpArena *arena, SpDiag *diag, const SpBytecode *bc,
                     const SpProgram *prog, const SpEvalLimits *limits,
                     const char *class_name, const char *method_name,
                     SpActorSystem *sys, SpActor *actor)
{
    Bc b;
    int32_t ci, def_class = -1;
    uint32_t m_sym;
    int32_t mi;
    SpClass *klass;
    SpObject *obj;
    SpValue out = sp_value_nil();
    bool ok;

    ci = bc_class_by_name(prog, class_name);
    if (ci < 0 || !sp_intern((SpIntern *)&prog->names, arena, method_name,
                             strlen(method_name), &m_sym)) {
        sp_diag_set(diag, SP_ERR_NAME, 0, 0, "acteur: classe/méthode inconnue");
        return false;
    }
    mi = sp_resolve_find_method(prog, ci, m_sym, &def_class);
    if (mi < 0) {
        sp_diag_set(diag, SP_ERR_NAME, 0, 0, "acteur: méthode inconnue");
        return false;
    }
    memset(&b, 0, sizeof(b));
    b.arena = arena;
    b.diag = diag;
    b.bc = (SpBytecode *)bc;
    b.prog = (SpProgram *)prog;
    b.limits = *limits;
    b.actors = sys;
    b.current_actor = actor;
    /* la classe runtime est créée par le programme principal ; on la
     * retrouve via le nom dans une table reconstruite à la volée */
    klass = sp_class_new(arena, prog->classes[ci].name, NULL);
    if (klass == NULL) {
        sp_diag_set(diag, SP_ERR_OUT_OF_MEMORY, 0, 0, "arene (acteur)");
        return false;
    }
    b.klasses = sp_arena_alloc(arena, prog->class_count * sizeof(SpClass *));
    if (b.klasses == NULL) {
        sp_diag_set(diag, SP_ERR_OUT_OF_MEMORY, 0, 0, "arene (acteur)");
        return false;
    }
    {
        size_t k;

        for (k = 0; k < prog->class_count; k++) {
            b.klasses[k] = sp_class_new(arena, prog->classes[k].name, NULL);
        }
    }
    b.klasses[ci] = klass;
    obj = sp_object_new(arena, klass);
    if (obj == NULL) {
        sp_diag_set(diag, SP_ERR_OUT_OF_MEMORY, 0, 0, "arene (acteur)");
        return false;
    }
    b.principal = obj;
    ok = bc_call_method(&b, (size_t)mi, obj, NULL, 0, &out, 0);
    return ok;
}

/* CP-43 : exécute un bloc (acteur-bloc) en bytecode ; message = param. */
bool sp_bc_run_block(SpArena *arena, SpDiag *diag, const SpBytecode *bc,
                     const SpProgram *prog, const SpEvalLimits *limits,
                     uint32_t block_pc, SpValue message,
                     SpActorSystem *sys, SpActor *actor)
{
    Bc b;
    SpFrame *frame = NULL;
    SpValue out = sp_value_nil();
    bool ok;

    memset(&b, 0, sizeof(b));
    b.arena = arena;
    b.diag = diag;
    b.bc = (SpBytecode *)bc;
    b.prog = (SpProgram *)prog;
    b.limits = *limits;
    b.actors = sys;
    b.current_actor = actor;
    b.principal = sp_object_new(arena, sp_class_new(arena, 0, NULL));
    if (b.principal == NULL) {
        sp_diag_set(diag, SP_ERR_OUT_OF_MEMORY, 0, 0, "arene (bloc)");
        return false;
    }
    {
        uint32_t pcount = sp_bc_block_param_count(bc, block_pc);
        uint32_t lcount = sp_bc_block_local_count(bc, block_pc);

        if (!sp_frame_new(arena, NULL, b.principal, pcount + lcount,
                          &frame)) {
            sp_diag_set(diag, SP_ERR_OUT_OF_MEMORY, 0, 0,
                        "arene (frame bloc)");
            return false;
        }
        if (pcount == 1) {
            if (!sp_frame_set(frame, 0, message)) {
                return false;
            }
        } else if (pcount >= 2) {
            /* |x, i| : message = [élément, index] */
            SpValue e, idx;

            if (message.tag != SP_VAL_ARRAY ||
                sp_array_get(message.as.array, 0, &e) != SP_INDEX_OK ||
                sp_array_get(message.as.array, 1, &idx) != SP_INDEX_OK ||
                !sp_frame_set(frame, 0, e) ||
                !sp_frame_set(frame, 1, idx)) {
                sp_diag_set(diag, SP_ERR_INTERNAL, 0, 0,
                            "message de bloc illisible");
                return false;
            }
        }
    }
    b.frame = frame;
    ok = bc_exec(&b, block_pc, true, &out);
    return ok;
}
