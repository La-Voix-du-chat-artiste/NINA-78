/* bcvm.c — CP-39 : VM bytecode stack-machine (BYTECODE_CODING_PLAN.md).
 *
 * Un seul moteur d'exécution (bc_exec) interprète le code plat : la
 * pile de valeurs, les frames (sp_frame), le dispatch méthodes/builtin
 * réutilisent object/builtins/checked. Hors périmètre CP-37 (LIM-047) :
 * opcodes acteurs (OP_ACTOR_*) -> SP_ERR_UNSUPPORTED.
 */
#include <stdarg.h>
#include <string.h>

#include "bcvm.h"
#include "builtins.h"
#include "checked.h"
#include "config.h"
#include "env.h"
#include "object.h"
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
} Bc;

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
                                 0, out, &ok, NULL, NULL, NULL,
                                 SP_NODE_INVALID);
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
    if (recv.tag == SP_VAL_ARRAY || recv.tag == SP_VAL_STRING) {
        SpBuiltinStatus st;
        bool ok = false;

        if (with_block) {
            bc_fail(b, SP_ERR_UNSUPPORTED, bc_line(b, pc), 0,
                    "Array#each avec bloc non supporté en bytecode "
                    "(LIM-047)");
            return false;
        }
        st = sp_builtin_dispatch(b->arena, b->diag, bc_sym(b, sym),
                                 strlen(bc_sym(b, sym)), true, recv, args,
                                 argc, bc_line(b, pc), 0, &out, &ok,
                                 NULL, NULL, NULL, SP_NODE_INVALID);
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
        SpFrame *saved = b->frame;
        SpFrame *frame = NULL;
        SpValue v = sp_value_nil();
        bool ok;

        /* le SpBlock porte le pc du corps (posé par OP_BLOCK_LIT) */
        body_pc = blk_v->node;
        if (!sp_frame_new(b->arena, saved,
                          saved != NULL ? saved->self : b->principal,
                          argc + 1, &frame)) {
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
        switch (op) {
        case OP_HALT:
            if (stop_at_return) {
                bc_fail(b, SP_ERR_INTERNAL, 0, 0,
                        "HALT dans un corps de méthode");
                return false;
            }
            return true;
        case OP_RETURN:
            if (!stop_at_return) {
                return true;
            }
            return bc_pop(b, ret);
        case OP_PUSH_INT:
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
            break;
        case OP_PUSH_STR:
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
            break;
        case OP_PUSH_NIL:
            if (!bc_push(b, sp_value_nil())) return false;
            pc += 1;
            break;
        case OP_PUSH_TRUE:
            if (!bc_push(b, sp_value_bool(true))) return false;
            pc += 1;
            break;
        case OP_PUSH_FALSE:
            if (!bc_push(b, sp_value_bool(false))) return false;
            pc += 1;
            break;
        case OP_PUSH_SELF: {
            SpValue self = sp_value_nil();

            if (b->frame != NULL) {
                self = sp_value_object(b->frame->self);
            } else if (b->principal != NULL) {
                self = sp_value_object(b->principal);
            }
            if (!bc_push(b, self)) return false;
            pc += 1;
            break;
        }
        case OP_LOAD_LOCAL:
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
            break;
        case OP_STORE_LOCAL:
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
            break;
        case OP_LOAD_IVAR:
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
            break;
        case OP_STORE_IVAR:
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
            break;
        case OP_ADD: case OP_SUB: case OP_MUL: case OP_DIV: case OP_MOD: {
            SpValue x, y, r;

            if (!bc_pop(b, &y) || !bc_pop(b, &x) ||
                !bc_arith(b, pc, op, x, y, &r) || !bc_push(b, r)) {
                return false;
            }
            pc += 1;
            break;
        }
        case OP_LT: case OP_LE: case OP_GT: case OP_GE:
        case OP_EQ: case OP_NE: {
            SpValue x, y, r;

            if (!bc_pop(b, &y) || !bc_pop(b, &x) ||
                !bc_cmp(b, pc, op, x, y, &r) || !bc_push(b, r)) {
                return false;
            }
            pc += 1;
            break;
        }
        case OP_NEG: {
            SpValue x;
            int64_t v, r = 0;

            if (!bc_pop(b, &x) || !sp_value_as_int(x, &v)) {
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
            break;
        }
        case OP_NOT: {
            SpValue x;

            if (!bc_pop(b, &x) ||
                !bc_push(b, sp_value_bool(!sp_value_truthy(x)))) {
                return false;
            }
            pc += 1;
            break;
        }
        case OP_JMP: {
            int64_t d = (int32_t)b->bc->code[pc + 1];

            pc = (size_t)((int64_t)pc + 2 + d);
            break;
        }
        case OP_JMP_IF_FALSE:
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
            break;
        case OP_JMP_IF_TRUE:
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
            break;
        case OP_POP: {
            SpValue v;

            if (!bc_pop(b, &v)) return false;
            pc += 1;
            break;
        }
        case OP_DUP: {
            if (b->sp == 0) {
                bc_fail(b, SP_ERR_INTERNAL, 0, 0, "DUP sur pile vide");
                return false;
            }
            if (!bc_push(b, b->stack[b->sp - 1])) {
                return false;
            }
            pc += 1;
            break;
        }
        case OP_DUP2: {
            if (b->sp < 2) {
                bc_fail(b, SP_ERR_INTERNAL, 0, 0, "DUP2 sur pile insuffisante");
                return false;
            }
            if (!bc_push(b, b->stack[b->sp - 2]) ||
                !bc_push(b, b->stack[b->sp - 2])) {
                return false;
            }
            pc += 1;
            break;
        }
        case OP_BREAK:
        case OP_NEXT: {
            int64_t d = (int32_t)b->bc->code[pc + 1];

            pc = (size_t)((int64_t)pc + 2 + d);
            break;
        }
        case OP_INDEX: {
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
            } else {
                bc_fail(b, SP_ERR_UNSUPPORTED, bc_line(b, pc), 0,
                        "index non supporté pour ce type");
                return false;
            }
            if (!bc_push(b, r)) return false;
            pc += 1;
            break;
        }
        case OP_INDEX_SET: {
            SpValue val, idx, recv;

            if (!bc_pop(b, &val) || !bc_pop(b, &idx) || !bc_pop(b, &recv)) {
                return false;
            }
            if (recv.tag != SP_VAL_ARRAY || idx.tag != SP_VAL_INT) {
                bc_fail(b, SP_ERR_INDEX, bc_line(b, pc), 0,
                        "index hors bornes");
                return false;
            }
            {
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
            break;
        }
        case OP_ARRAY_LIT:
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
            break;
        case OP_BLOCK_LIT:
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
            break;
        case OP_NEW:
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

                    if (!sp_intern(&b->prog->names, b->arena, "initialize", 10,
                                   &init_sym)) {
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
            break;
        case OP_SEND:
            a1 = b->bc->code[pc + 1];
            a2 = b->bc->code[pc + 2];
            if (!bc_send(b, pc, a1, a2, false)) return false;
            pc += 3;
            break;
        case OP_SEND_BLOCK:
            a1 = b->bc->code[pc + 1];
            a2 = b->bc->code[pc + 2];
            if (!bc_send(b, pc, a1, a2, true)) return false;
            pc += 3;
            break;
        case OP_DEF_CLASS:
            a1 = b->bc->code[pc + 1];
            a2 = b->bc->code[pc + 2];
            {
                SpClass *sup = (a2 == 0xFFFFFFFFu) ? NULL : b->klasses[a2];

                if (a1 >= b->prog->class_count) {
                    bc_fail(b, SP_ERR_INTERNAL, 0, 0, "classe inconnue (def)");
                    return false;
                }
                b->klasses[a1] = sp_class_new(b->arena, a1, sup);
                if (b->klasses[a1] == NULL) {
                    bc_fail(b, SP_ERR_OUT_OF_MEMORY, 0, 0, "arene (def class)");
                    return false;
                }
                pc += 3;
            }
            break;
        case OP_DEF_METHOD:
            /* enregistré statiquement via method_pc : rien à faire */
            pc += 6;
            break;
        case OP_ACTOR_SPAWN: case OP_ACTOR_SEND:
        case OP_ACTOR_RECEIVE: case OP_ACTOR_DRAIN:
            bc_fail(b, SP_ERR_UNSUPPORTED, bc_line(b, pc), 0,
                    "feature Actor non supportée en bytecode (LIM-047)");
            return false;
        default:
            bc_fail(b, SP_ERR_INTERNAL, bc_line(b, pc), 0,
                    "opcode inconnu %u", op);
            return false;
        }
    }
}

bool sp_bc_run(SpArena *arena, SpDiag *diag, SpBytecode *bc,
               SpProgram *prog, const SpEvalLimits *limits)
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

    b.klasses = sp_arena_alloc(arena,
                               prog->class_count * sizeof(SpClass *));
    if (b.klasses == NULL && prog->class_count > 0) {
        sp_diag_set(diag, SP_ERR_OUT_OF_MEMORY, 0, 0, "arene (klasses)");
        return false;
    }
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
