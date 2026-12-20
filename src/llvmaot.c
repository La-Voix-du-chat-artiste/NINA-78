/* llvmaot.c — CP-81 : backend LLVM AOT depuis le bytecode (DISCOVERY §50).
 *
 * Traduit les méthodes éligibles du bytecode en IR LLVM : une fonction
 * LLVM par méthode, signature identique au pont AOT (SpAotFn), avec
 * pile virtuelle SpValue {i32 tag, i64 payload} et appels aux helpers
 * runtime C (sp_aot_*, sp_rt_*). Les opcodes I64/F64 (CP-80) sont
 * traduits en arithmétique i64/double native -> vectorisable par LLVM.
 * Toute méthode contenant un opcode hors sous-ensemble est ignorée
 * (fallback VM via l'absence d'entrée dans la table).
 */
#include "llvmaot.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <llvm-c/Core.h>

#include "aot.h"
#include "builtins.h"
#include "checked.h"
#include "codegen.h"
#include "diag.h"
#include "lexer.h"
#include "object.h"

/* ==================== Runtime C (appelé par l'IR) ==================== */

SpValue sp_rt_int(int64_t v)
{
    return sp_value_int(v);
}

SpValue sp_rt_float(double v)
{
    return sp_value_float(v);
}

SpValue sp_rt_bool(int v)
{
    return sp_value_bool(v != 0);
}

/* Arith générique (chemin lent ; le rapide I64/F64 est inline dans l'IR). */
SpValue sp_rt_arith(SpArena *a, int64_t op, SpValue x, SpValue y)
{
    int64_t xi = 0, yi = 0, r = 0;
    SpArithStatus st;

    (void)a;
    if (x.tag == SP_VAL_INT && y.tag == SP_VAL_INT) {
        xi = x.as.integer;
        yi = y.as.integer;
        switch (op) {
        case OP_ADD: st = sp_checked_add_i64(xi, yi, &r); break;
        case OP_SUB: st = sp_checked_sub_i64(xi, yi, &r); break;
        case OP_MUL: st = sp_checked_mul_i64(xi, yi, &r); break;
        case OP_DIV: st = sp_checked_div_i64(xi, yi, &r); break;
        default: st = sp_checked_mod_i64(xi, yi, &r); break;
        }
        if (st == SP_ARITH_OK) {
            return sp_value_int(r);
        }
        return sp_value_nil();
    }
    if (x.tag == SP_VAL_FLOAT || y.tag == SP_VAL_FLOAT) {
        double fa = sp_aot_as_double(x), fb = sp_aot_as_double(y);

        switch (op) {
        case OP_ADD: return sp_value_float(fa + fb);
        case OP_SUB: return sp_value_float(fa - fb);
        case OP_MUL: return sp_value_float(fa * fb);
        case OP_DIV: return sp_value_float(fa / fb);
        default: return sp_value_float(fmod(fa, fb));
        }
    }
    return sp_value_nil();
}

SpValue sp_rt_cmp(SpArena *a, int64_t op, SpValue x, SpValue y)
{
    (void)a;
    if (x.tag == SP_VAL_INT && y.tag == SP_VAL_INT) {
        int64_t xi = x.as.integer, yi = y.as.integer;

        switch (op) {
        case OP_LT: return sp_value_bool(xi < yi);
        case OP_LE: return sp_value_bool(xi <= yi);
        case OP_GT: return sp_value_bool(xi > yi);
        case OP_GE: return sp_value_bool(xi >= yi);
        case OP_EQ: return sp_value_bool(xi == yi);
        default: return sp_value_bool(xi != yi);
        }
    }
    switch (op) {
    case OP_EQ: return sp_value_bool(sp_value_equal(x, y));
    case OP_NE: return sp_value_bool(!sp_value_equal(x, y));
    default: return sp_value_bool(false);
    }
}

/* Envoi générique : builtins uniquement (les appels de méthodes traduites
 * sont des appels directs dans l'IR). */
SpValue sp_rt_send(SpArena *a, SpValue recv, const char *name,
                   const SpValue *args, int64_t argc)
{
    static SpDiag diag;
    SpValue out = sp_value_nil();
    bool ok = false;
    SpBuiltinStatus st;

    memset(&diag, 0, sizeof(diag));
    st = sp_builtin_dispatch(a, &diag, name, strlen(name), true, recv,
                             args, (size_t)argc, 0, 0, &out, &ok, NULL,
                             NULL, NULL, SP_NODE_INVALID);
    if (st != SP_BUILTIN_DONE || !ok) {
        return sp_value_nil();
    }
    return out;
}

/* ==================== Traducteur bytecode -> IR ===================== */

/* %SpValue = { i32 tag, i64 payload } — même layout que le C. */
#define TAG_NIL 0
#define TAG_BOOL 1
#define TAG_INT 2
#define TAG_FLOAT 4

typedef struct {
    LLVMContextRef ctx;
    LLVMModuleRef mod;
    LLVMBuilderRef b;
    LLVMTypeRef t_val;   /* %SpValue */
    LLVMTypeRef t_i32, t_i64, t_i1, t_dbl, t_ptr, t_arena;
    LLVMValueRef f_rt_arith, f_rt_cmp, f_rt_int, f_rt_float, f_rt_bool,
        f_rt_send, f_aot_index, f_aot_index_set, f_aot_str, f_aot_array,
        f_aot_puts, f_aot_length, f_aot_push, f_aot_pop, f_aot_swap,
        f_aot_as_int, f_aot_as_dbl, f_aot_eq, f_aot_truthy;
    SpArena *arena;
    const SpBytecode *bc;
    const SpProgram *prog;
    SpAotMethod *entries;
    size_t nent, capent;
    char (*fn_names)[160];
    size_t fn_cap;
    bool oom;
} LT;

static LLVMValueRef val_const(LT *t, int tag, uint64_t payload)
{
    LLVMValueRef v = LLVMGetUndef(t->t_val);

    v = LLVMBuildInsertValue(t->b, v,
                             LLVMConstInt(t->t_i32, (unsigned)tag, 0), 0,
                             "");
    v = LLVMBuildInsertValue(t->b, v, LLVMConstInt(t->t_i64, payload, 1),
                             1, "");
    return v;
}

static LLVMValueRef val_payload(LT *t, LLVMValueRef v)
{
    return LLVMBuildExtractValue(t->b, v, 1, "p");
}

static LLVMValueRef rt_call(LT *t, LLVMValueRef f, LLVMValueRef *args,
                            unsigned n, const char *name)
{
    return LLVMBuildCall2(t->b, LLVMGlobalGetValueType(f), f, args, n,
                          name);
}

/* Déclare les fonctions runtime dans le module. */
static void declare_rt(LT *t)
{
    LLVMTypeRef val = t->t_val;
    LLVMTypeRef va[4];
    LLVMTypeRef fty;

    t->f_rt_int = LLVMAddFunction(t->mod, "sp_rt_int",
                                   LLVMFunctionType(val, &t->t_i64, 1, 0));
    t->f_rt_float = LLVMAddFunction(t->mod, "sp_rt_float",
                                     LLVMFunctionType(val, &t->t_dbl, 1, 0));
    t->f_rt_bool = LLVMAddFunction(t->mod, "sp_rt_bool",
                                    LLVMFunctionType(val, &t->t_i32, 1, 0));
    va[0] = t->t_arena; va[1] = t->t_i64; va[2] = val; va[3] = val;
    fty = LLVMFunctionType(val, va, 4, 0);
    t->f_rt_arith = LLVMAddFunction(t->mod, "sp_rt_arith", fty);
    t->f_rt_cmp = LLVMAddFunction(t->mod, "sp_rt_cmp", fty);
    {
        LLVMTypeRef sa[5];

        sa[0] = t->t_arena; sa[1] = val; sa[2] = t->t_ptr;
        sa[3] = t->t_ptr; sa[4] = t->t_i64;
        t->f_rt_send = LLVMAddFunction(t->mod, "sp_rt_send",
                                       LLVMFunctionType(val, sa, 5, 0));
    }
    va[0] = val; va[1] = val;
    t->f_aot_index = LLVMAddFunction(t->mod, "sp_aot_index",
                                     LLVMFunctionType(val, va, 2, 0));
    {
        LLVMTypeRef sa[4];

        sa[0] = t->t_arena; sa[1] = val; sa[2] = val; sa[3] = val;
        t->f_aot_index_set = LLVMAddFunction(t->mod, "sp_aot_index_set",
                                               LLVMFunctionType(
                                                   LLVMVoidTypeInContext(
                                                       t->ctx),
                                                   sa, 4, 0));
    }
    {
        LLVMTypeRef sa[3];

        sa[0] = t->t_arena; sa[1] = t->t_ptr; sa[2] = t->t_i64;
        t->f_aot_str = LLVMAddFunction(t->mod, "sp_aot_str",
                                       LLVMFunctionType(val, sa, 3, 0));
    }
    {
        LLVMTypeRef sa[3];

        sa[0] = t->t_arena; sa[1] = t->t_ptr; sa[2] = t->t_i64;
        t->f_aot_array = LLVMAddFunction(t->mod, "sp_aot_array_lit",
                                           LLVMFunctionType(val, sa, 3, 0));
    }
    {
        LLVMTypeRef sa[2];

        sa[0] = t->t_arena; sa[1] = val;
        t->f_aot_puts = LLVMAddFunction(t->mod, "sp_aot_puts",
                                        LLVMFunctionType(val, sa, 2, 0));
    }
    t->f_aot_length = LLVMAddFunction(t->mod, "sp_aot_length",
                                      LLVMFunctionType(t->t_i64, &val, 1, 0));
    {
        LLVMTypeRef sa[3];

        sa[0] = t->t_arena; sa[1] = val; sa[2] = val;
        t->f_aot_push = LLVMAddFunction(t->mod, "sp_aot_push",
                                         LLVMFunctionType(val, sa, 3, 0));
    }
    t->f_aot_pop = LLVMAddFunction(t->mod, "sp_aot_pop",
                                   LLVMFunctionType(val, &val, 1, 0));
    {
        LLVMTypeRef sa[2];

        sa[0] = val; sa[1] = val;
        t->f_aot_swap = LLVMAddFunction(t->mod, "sp_aot_swap_with",
                                        LLVMFunctionType(val, sa, 2, 0));
    }
    t->f_aot_as_int = LLVMAddFunction(t->mod, "sp_aot_as_int",
                                      LLVMFunctionType(t->t_i64, &val, 1, 0));
    t->f_aot_as_dbl = LLVMAddFunction(t->mod, "sp_aot_as_double",
                                      LLVMFunctionType(t->t_dbl, &val, 1, 0));
    {
        LLVMTypeRef sa[2];

        sa[0] = val; sa[1] = val;
        t->f_aot_eq = LLVMAddFunction(t->mod, "sp_aot_eq",
                                      LLVMFunctionType(t->t_i32, sa, 2, 0));
        t->f_aot_truthy = LLVMAddFunction(t->mod, "sp_aot_truthy",
                                          LLVMFunctionType(t->t_i32, &val, 1,
                                                           0));
    }
}

/* Traduction d'une méthode. Retourne false si opcode hors sous-ensemble. */
static bool translate_method(LT *t, const SpMethodInfo *mi, uint32_t start_pc,
                             uint32_t end_pc, const char *fn_name,
                             const uint8_t *slot_types)
{
    LLVMValueRef fn;
    LLVMTypeRef fty;
    LLVMValueRef params[4];
    LLVMBasicBlockRef entry;
    LLVMBasicBlockRef *blocks;
    LLVMValueRef *stack;
    uint32_t *code = t->bc->code;
    size_t nslots = mi->param_count + mi->local_count;
    LLVMValueRef *locals;
    int sp = 0;
    uint32_t pc;
    size_t i;

    blocks = sp_arena_alloc_array(t->arena, end_pc - start_pc + 1,
                                  sizeof(LLVMBasicBlockRef));
    stack = sp_arena_alloc_array(t->arena, 512, sizeof(LLVMValueRef));
    locals = sp_arena_alloc_array(t->arena, nslots > 0 ? nslots : 1,
                                  sizeof(LLVMValueRef));
    if (blocks == NULL || stack == NULL || locals == NULL) {
        t->oom = true;
        return false;
    }

    {
        LLVMTypeRef pa[4];

        pa[0] = t->t_arena; pa[1] = t->t_val; pa[2] = t->t_ptr;
        pa[3] = t->t_i64;
        fty = LLVMFunctionType(t->t_val, pa, 4, 0);
    }
    fn = LLVMAddFunction(t->mod, fn_name, fty);
    entry = LLVMAppendBasicBlockInContext(t->ctx, fn, "entry");
    t->b = LLVMCreateBuilderInContext(t->ctx);
    LLVMPositionBuilderAtEnd(t->b, entry);
    params[0] = LLVMGetParam(fn, 0); /* arena */
    params[1] = LLVMGetParam(fn, 1); /* self */
    params[2] = LLVMGetParam(fn, 2); /* args */
    params[3] = LLVMGetParam(fn, 3); /* argc */

    /* allocas des slots */
    for (i = 0; i < nslots; i++) {
        locals[i] = LLVMBuildAlloca(t->b, t->t_val, "s");
        LLVMBuildStore(t->b, val_const(t, TAG_NIL, 0), locals[i]);
    }
    /* params : args[i] -> slot i */
    for (i = 0; i < mi->param_count; i++) {
        LLVMValueRef idxs[1];
        LLVMValueRef p;

        idxs[0] = LLVMConstInt(t->t_i64, i, 0);
        p = LLVMBuildGEP2(t->b, t->t_val, params[2], idxs, 1, "argp");
        LLVMValueRef v = LLVMBuildLoad2(t->b, t->t_val, p, "arg");

        LLVMBuildStore(t->b, v, locals[i]);
    }

    /* passe 1 : blocs pour chaque cible de saut */
    for (i = 0; i < end_pc - start_pc + 1; i++) {
        blocks[i] = NULL;
    }
    for (pc = start_pc; pc < end_pc; pc++) {
        uint32_t op = code[pc];
        uint32_t tgt;

        if (op == OP_JMP || op == OP_JMP_IF_FALSE || op == OP_JMP_IF_TRUE ||
            op == OP_BREAK || op == OP_NEXT) {
            int64_t d = (int32_t)code[pc + 1];
            int64_t raw = (int64_t)pc + 2 + d;

            tgt = raw < (int64_t)start_pc
                      ? start_pc
                      : raw > (int64_t)end_pc ? end_pc : (uint32_t)raw;
            if (tgt >= start_pc && tgt <= end_pc &&
                blocks[tgt - start_pc] == NULL) {
                blocks[tgt - start_pc] = LLVMAppendBasicBlockInContext(
                    t->ctx, fn, "bb");
            }
            if (op != OP_JMP && op != OP_BREAK && op != OP_NEXT &&
                pc + 1 <= end_pc && blocks[pc + 1 - start_pc] == NULL) {
                blocks[pc + 1 - start_pc] = LLVMAppendBasicBlockInContext(
                    t->ctx, fn, "bb");
            }
        }
    }
    if (blocks[0] == NULL) {
        blocks[0] = entry;
    }

    /* passe 2 : émission */
    for (pc = start_pc; pc < end_pc; pc++) {
        uint32_t op = code[pc];
        LLVMBasicBlockRef blk = blocks[pc - start_pc];
        if (pc == start_pc) {
            blk = entry;
            blocks[0] = entry;
        }

        if (blk == NULL) {
            blk = LLVMAppendBasicBlockInContext(t->ctx, fn, "bb");
            blocks[pc - start_pc] = blk;
        }
        LLVMPositionBuilderAtEnd(t->b, blk);
        switch (op) {
        case OP_PUSH_INT: {
            /* i64 inline : 2 x u32 en pc+1, pc+2 */
            uint64_t v = (uint64_t)code[pc + 1] |
                         ((uint64_t)code[pc + 2] << 32);

            stack[sp++] = val_const(t, TAG_INT, v);
            pc += 2;
            break;
        }
        case OP_PUSH_FLOAT: {
            uint64_t bits = (uint64_t)code[pc + 1] |
                            ((uint64_t)code[pc + 2] << 32);
            double d;
            LLVMValueRef v;

            memcpy(&d, &bits, 8);
            v = LLVMGetUndef(t->t_val);
            v = LLVMBuildInsertValue(t->b, v,
                                     LLVMConstInt(t->t_i32, TAG_FLOAT, 0), 0,
                                     "");
            v = LLVMBuildInsertValue(t->b, v, LLVMConstReal(t->t_dbl, d), 1,
                                     "");
            stack[sp++] = v;
            pc += 2;
            break;
        }
        case OP_PUSH_DEC: { /* CP-48 : mantissa inline 2 x u32, tag DECIMAL */
            uint64_t v = (uint64_t)code[pc + 1] |
                         ((uint64_t)code[pc + 2] << 32);

            stack[sp++] = val_const(t, 3, v);
            pc += 2;
            break;
        }
        case OP_PUSH_NIL:
            stack[sp++] = val_const(t, TAG_NIL, 0);
            break;
        case OP_PUSH_TRUE:
            stack[sp++] = val_const(t, TAG_BOOL, 1);
            break;
        case OP_PUSH_FALSE:
            stack[sp++] = val_const(t, TAG_BOOL, 0);
            break;
        case OP_PUSH_STR: {
            /* str_const[idx] = index dans names -> octets */
            const char *bytes;
            size_t len;
            uint32_t nidx = t->bc->str_const[code[pc + 1]];
            LLVMValueRef g, args[3];

            if (!sp_intern_name(&t->prog->names, nidx, &bytes, &len)) {
                t->oom = true;
                return false;
            }
            {
                LLVMTypeRef at = LLVMArrayType(t->t_i32, 0);
                LLVMValueRef init;
                LLVMValueRef chars[256];
                size_t k;

                (void)at;
                if (len > 255) {
                    return false; /* fallback */
                }
                for (k = 0; k < len; k++) {
                    chars[k] = LLVMConstInt(t->t_i32,
                                            (unsigned char)bytes[k], 0);
                }
                init = LLVMConstArray(t->t_i32, chars, (unsigned)len);
                g = LLVMAddGlobal(t->mod, LLVMTypeOf(init), "str");
                LLVMSetInitializer(g, init);
                LLVMSetGlobalConstant(g, 1);
                args[0] = params[0];
                args[1] = LLVMBuildPointerCast(t->b, g,
                                               t->t_ptr, "sp");
                args[2] = LLVMConstInt(t->t_i64, len, 0);
                stack[sp++] = rt_call(t, t->f_aot_str, args, 3, "s");
            }
            pc += 1;
            break;
        }
        case OP_LOAD_LOCAL:
            stack[sp++] = LLVMBuildLoad2(t->b, t->t_val,
                                         locals[code[pc + 1]], "l");
            pc += 1;
            break;
        case OP_STORE_LOCAL:
            LLVMBuildStore(t->b, stack[--sp], locals[code[pc + 1]]);
            pc += 1;
            break;
        case OP_POP:
            sp--;
            break;
        case OP_DUP:
            stack[sp] = stack[sp - 1];
            sp++;
            break;
        case OP_ADD: case OP_SUB: case OP_MUL: case OP_DIV: case OP_MOD:
        case OP_ADD_I64: case OP_SUB_I64: case OP_MUL_I64: {
            LLVMValueRef b = stack[--sp], a = stack[--sp], r;
            uint32_t gen = op >= OP_ADD_I64 && op <= OP_MUL_I64
                               ? op - OP_ADD_I64 + OP_ADD
                               : op;

            if (op >= OP_ADD_I64 && op <= OP_MUL_I64) {
                LLVMValueRef ai = val_payload(t, a), bi = val_payload(t, b);
                LLVMValueRef rr;

                switch (op) {
                case OP_ADD_I64: rr = LLVMBuildAdd(t->b, ai, bi, "r"); break;
                case OP_SUB_I64: rr = LLVMBuildSub(t->b, ai, bi, "r"); break;
                default: rr = LLVMBuildMul(t->b, ai, bi, "r"); break;
                }
                r = val_const(t, TAG_INT, 0);
                r = LLVMBuildInsertValue(t->b, r, rr, 1, "");
            } else {
                LLVMValueRef args[4];

                args[0] = params[0];
                args[1] = LLVMConstInt(t->t_i64, gen, 0);
                args[2] = a;
                args[3] = b;
                r = rt_call(t, t->f_rt_arith, args, 4, "ar");
            }
            stack[sp++] = r;
            break;
        }
        case OP_ADD_F64: case OP_SUB_F64: case OP_MUL_F64: {
            LLVMValueRef b = stack[--sp], a = stack[--sp];
            LLVMValueRef ai = LLVMBuildBitCast(t->b, val_payload(t, a),
                                                t->t_dbl, "fa");
            LLVMValueRef bi = LLVMBuildBitCast(t->b, val_payload(t, b),
                                                t->t_dbl, "fb");
            LLVMValueRef rr = op == OP_ADD_F64
                                  ? LLVMBuildFAdd(t->b, ai, bi, "r")
                                  : op == OP_SUB_F64
                                        ? LLVMBuildFSub(t->b, ai, bi, "r")
                                        : LLVMBuildFMul(t->b, ai, bi, "r");
            LLVMValueRef r = LLVMGetUndef(t->t_val);

            r = LLVMBuildInsertValue(t->b, r,
                                     LLVMConstInt(t->t_i32, TAG_FLOAT, 0), 0,
                                     "");
            r = LLVMBuildInsertValue(t->b, r,
                                     LLVMBuildBitCast(t->b, rr, t->t_i64, "p"),
                                     1, "");
            stack[sp++] = r;
            break;
        }
        case OP_LT: case OP_LE: case OP_GT: case OP_GE: case OP_EQ:
        case OP_NE: case OP_LT_I64: case OP_LE_I64: case OP_GT_I64:
        case OP_GE_I64: case OP_EQ_I64: {
            LLVMValueRef b = stack[--sp], a = stack[--sp], r;
            uint32_t gen = op >= OP_LT_I64 ? op - OP_LT_I64 + OP_LT : op;

            if (op >= OP_LT_I64) {
                LLVMValueRef ai = val_payload(t, a), bi = val_payload(t, b);
                LLVMValueRef c;

                switch (op) {
                case OP_LT_I64: c = LLVMBuildICmp(t->b, LLVMIntSLT, ai, bi, "c"); break;
                case OP_LE_I64: c = LLVMBuildICmp(t->b, LLVMIntSLE, ai, bi, "c"); break;
                case OP_GT_I64: c = LLVMBuildICmp(t->b, LLVMIntSGT, ai, bi, "c"); break;
                case OP_GE_I64: c = LLVMBuildICmp(t->b, LLVMIntSGE, ai, bi, "c"); break;
                default: c = LLVMBuildICmp(t->b, LLVMIntEQ, ai, bi, "c"); break;
                }
                r = val_const(t, TAG_BOOL, 0);
                r = LLVMBuildInsertValue(t->b, r,
                                         LLVMBuildZExt(t->b, c, t->t_i64, "z"),
                                         1, "");
            } else {
                LLVMValueRef args[4];

                args[0] = params[0];
                args[1] = LLVMConstInt(t->t_i64, gen, 0);
                args[2] = a;
                args[3] = b;
                r = rt_call(t, t->f_rt_cmp, args, 4, "cmp");
            }
            stack[sp++] = r;
            break;
        }
        case OP_JMP: case OP_BREAK: case OP_NEXT: {
            int64_t d = (int32_t)code[pc + 1];
            int64_t raw = (int64_t)pc + 2 + d;
            uint32_t tgt = raw < (int64_t)start_pc
                               ? start_pc
                               : raw > (int64_t)end_pc ? end_pc
                                                         : (uint32_t)raw;

            LLVMBuildBr(t->b, blocks[tgt - start_pc]);
            pc += 1;
            break;
        }
        case OP_JMP_IF_FALSE: case OP_JMP_IF_TRUE: {
            int64_t d = (int32_t)code[pc + 1];
            int64_t raw = (int64_t)pc + 2 + d;
            uint32_t tgt = raw < (int64_t)start_pc
                               ? start_pc
                               : raw > (int64_t)end_pc ? end_pc
                                                         : (uint32_t)raw;
            LLVMValueRef v = stack[--sp];
            LLVMValueRef cond;
            LLVMValueRef args[1];

            args[0] = v;
            cond = rt_call(t, t->f_aot_truthy, args, 1, "tr");
            cond = LLVMBuildICmp(t->b, LLVMIntNE, cond,
                                 LLVMConstInt(t->t_i32, 0, 0), "c");
            if (op == OP_JMP_IF_FALSE) {
                cond = LLVMBuildNot(t->b, cond, "n");
            }
            LLVMBuildCondBr(t->b, cond, blocks[tgt - start_pc],
                            blocks[pc + 1 - start_pc]);
            pc += 1;
            break;
        }
        case OP_RETURN:
            LLVMBuildRet(t->b, sp > 0 ? stack[sp - 1]
                                      : val_const(t, TAG_NIL, 0));
            sp = 0;
            break;
        case OP_INDEX: {
            LLVMValueRef idx = stack[--sp], recv = stack[--sp];
            /* chemin rapide inline si recv est un Array (tag 6) :
             * SpArray = { i64 len, i64 cap, ptr items } ; items[i] est un
             * SpValue { i32, i64 } de 16 octets. Sinon runtime. */
            LLVMValueRef tag = LLVMBuildExtractValue(t->b, recv, 0, "tg");
            LLVMValueRef is_arr = LLVMBuildICmp(t->b, LLVMIntEQ, tag,
                                                 LLVMConstInt(t->t_i32, 6, 0),
                                                 "isa");
            LLVMBasicBlockRef cur = LLVMGetInsertBlock(t->b);
            LLVMBasicBlockRef b_fast = LLVMAppendBasicBlockInContext(
                t->ctx, fn, "ixfast");
            LLVMBasicBlockRef b_slow = LLVMAppendBasicBlockInContext(
                t->ctx, fn, "ixslow");
            LLVMBasicBlockRef b_end = LLVMAppendBasicBlockInContext(
                t->ctx, fn, "ixend");
            LLVMValueRef res;

            LLVMBuildCondBr(t->b, is_arr, b_fast, b_slow);
            LLVMPositionBuilderAtEnd(t->b, b_fast);
            {
                LLVMTypeRef t_arr = LLVMStructCreateNamed(t->ctx, "SpArray");
                LLVMTypeRef body[3];
                LLVMValueRef arr, items, elem, iv;
                LLVMValueRef idxs[1];

                body[0] = t->t_i64;
                body[1] = t->t_i64;
                body[2] = t->t_ptr;
                LLVMStructSetBody(t_arr, body, 3, 0);
                arr = LLVMBuildBitCast(t->b, val_payload(t, recv), t->t_ptr,
                                       "arrp");
                arr = LLVMBuildLoad2(t->b, t_arr, arr, "arr");
                items = LLVMBuildExtractValue(t->b, arr, 2, "items");
                idxs[0] = val_payload(t, idx);
                elem = LLVMBuildGEP2(t->b, t->t_val, items, idxs, 1, "el");
                iv = LLVMBuildLoad2(t->b, t->t_val, elem, "v");
                LLVMBuildBr(t->b, b_end);
                res = iv;
                /* res doit être défini dans les 2 blocs : on stocke via phi */
                LLVMPositionBuilderAtEnd(t->b, b_slow);
                {
                    LLVMValueRef args[2];

                    args[0] = recv;
                    args[1] = idx;
                    res = rt_call(t, t->f_aot_index, args, 2, "ix");
                }
                LLVMBuildBr(t->b, b_end);
                LLVMPositionBuilderAtEnd(t->b, b_end);
                {
                    LLVMValueRef phi = LLVMBuildPhi(t->b, t->t_val, "ixr");
                    LLVMValueRef vals[2];
                    LLVMBasicBlockRef preds[2];

                    vals[0] = iv;
                    preds[0] = b_fast;
                    vals[1] = res;
                    preds[1] = b_slow;
                    LLVMAddIncoming(phi, vals, preds, 2);
                    stack[sp++] = phi;
                }
                (void)cur;
            }
            break;
        }
        case OP_INDEX_SET: {
            LLVMValueRef v = stack[--sp], idx = stack[--sp],
                        recv = stack[--sp];
            LLVMValueRef tag = LLVMBuildExtractValue(t->b, recv, 0, "tg");
            LLVMValueRef is_arr = LLVMBuildICmp(t->b, LLVMIntEQ, tag,
                                                 LLVMConstInt(t->t_i32, 6, 0),
                                                 "isa");
            LLVMBasicBlockRef b_fast = LLVMAppendBasicBlockInContext(
                t->ctx, fn, "isfast");
            LLVMBasicBlockRef b_slow = LLVMAppendBasicBlockInContext(
                t->ctx, fn, "isslow");
            LLVMBasicBlockRef b_end = LLVMAppendBasicBlockInContext(
                t->ctx, fn, "isend");

            LLVMBuildCondBr(t->b, is_arr, b_fast, b_slow);
            LLVMPositionBuilderAtEnd(t->b, b_fast);
            {
                LLVMTypeRef t_arr = LLVMStructCreateNamed(t->ctx, "SpArray2");
                LLVMTypeRef body[3];
                LLVMValueRef arr, items, elem;
                LLVMValueRef idxs[1];

                body[0] = t->t_i64;
                body[1] = t->t_i64;
                body[2] = t->t_ptr;
                LLVMStructSetBody(t_arr, body, 3, 0);
                arr = LLVMBuildBitCast(t->b, val_payload(t, recv), t->t_ptr,
                                       "arrp");
                arr = LLVMBuildLoad2(t->b, t_arr, arr, "arr");
                items = LLVMBuildExtractValue(t->b, arr, 2, "items");
                idxs[0] = val_payload(t, idx);
                elem = LLVMBuildGEP2(t->b, t->t_val, items, idxs, 1, "el");
                LLVMBuildStore(t->b, v, elem);
                LLVMBuildBr(t->b, b_end);
            }
            LLVMPositionBuilderAtEnd(t->b, b_slow);
            {
                LLVMValueRef args[4];

                args[0] = params[0];
                args[1] = recv;
                args[2] = idx;
                args[3] = v;
                (void)rt_call(t, t->f_aot_index_set, args, 4, "");
                LLVMBuildBr(t->b, b_end);
            }
            LLVMPositionBuilderAtEnd(t->b, b_end);
            stack[sp++] = v;
            break;
        }
        case OP_ARRAY_LIT: {
            uint32_t n = code[pc + 1];
            LLVMValueRef arr, args[3];
            uint32_t k;

            arr = LLVMBuildAlloca(t->b, t->t_val, "arr");
            for (k = 0; k < n; k++) {
                LLVMValueRef idxs[1];

                idxs[0] = LLVMConstInt(t->t_i64, k, 0);
                LLVMBuildStore(t->b, stack[sp - (int)n + (int)k],
                              LLVMBuildGEP2(t->b, t->t_val, arr, idxs, 1,
                                            ""));
            }
            sp -= n;
            args[0] = params[0];
            args[1] = LLVMBuildLoad2(t->b, t->t_val, arr, "a");
            args[2] = LLVMConstInt(t->t_i64, n, 0);
            stack[sp++] = rt_call(t, t->f_aot_array, args, 3, "al");
            pc += 1;
            break;
        }
        case OP_SEND: {
            uint32_t sym = code[pc + 1];
            uint32_t argc = code[pc + 2];
            const char *nm;
            size_t nl;
            LLVMValueRef recv = stack[sp - (int)argc - 1];
            LLVMValueRef args[5];
            LLVMValueRef argp;
            uint32_t k;

            if (!sp_intern_name(&t->prog->names, sym, &nm, &nl)) {
                return false;
            }
            argp = LLVMBuildAlloca(t->b, t->t_val, "aa");
            for (k = 0; k < argc; k++) {
                LLVMValueRef idxs[1];

                idxs[0] = LLVMConstInt(t->t_i64, k, 0);
                LLVMBuildStore(t->b, stack[sp - (int)argc + (int)k],
                              LLVMBuildGEP2(t->b, t->t_val, argp, idxs, 1,
                                            ""));
            }
            sp -= argc + 1;
            args[0] = params[0];
            args[1] = recv;
            /* nom : constante globale */
            {
                LLVMValueRef chars[64];
                LLVMValueRef init, g;

                if (nl > 63) {
                    return false;
                }
                for (k = 0; k < nl; k++) {
                    chars[k] = LLVMConstInt(t->t_i32, (unsigned char)nm[k],
                                            0);
                }
                init = LLVMConstArray(t->t_i32, chars, (unsigned)nl);
                g = LLVMAddGlobal(t->mod, LLVMTypeOf(init), "nm");
                LLVMSetInitializer(g, init);
                LLVMSetGlobalConstant(g, 1);
                args[2] = LLVMBuildPointerCast(t->b, g, t->t_ptr, "nmp");
            }
            args[3] = LLVMBuildPointerCast(t->b, argp, t->t_ptr, "ap");
            args[4] = LLVMConstInt(t->t_i64, argc, 0);
            stack[sp++] = rt_call(t, t->f_rt_send, args, 5, "send");
            pc += 2;
            break;
        }
        default:
            /* opcode hors sous-ensemble -> méthode fallback (VM) */
            LLVMDisposeBuilder(t->b);
            LLVMDeleteFunction(fn);
            return false;
        }
    }
    /* tout bloc sans terminateur (cible jamais atteinte par la passe 2)
     * reçoit un ret nil pour valider le module */
    for (i = 0; i < end_pc - start_pc + 1; i++) {
        if (blocks[i] != NULL &&
            LLVMGetBasicBlockTerminator(blocks[i]) == NULL) {
            LLVMPositionBuilderAtEnd(t->b, blocks[i]);
            LLVMBuildRet(t->b, val_const(t, TAG_NIL, 0));
        }
    }
    LLVMDisposeBuilder(t->b);
    (void)slot_types;
    return true;
}

static bool llvm_graphics_bytecode(const SpBytecode *bc,
                                   const SpProgram *prog)
{
    size_t pc;

    if (bc == NULL || prog == NULL) {
        return false;
    }
    for (pc = 0; pc + 2 < bc->code_len; pc++) {
        const char *name = NULL;
        size_t len = 0;
        uint32_t sym;

        if (bc->code[pc] != OP_SEND && bc->code[pc] != OP_SEND_BLOCK) {
            continue;
        }
        sym = bc->code[pc + 1];
        if (!sp_intern_name(&prog->names, sym, &name, &len) || name == NULL) {
            continue;
        }
        if ((len == 5 && memcmp(name, "Bytes", 5) == 0) ||
            (len >= 4 && memcmp(name, "gfx_", 4) == 0) ||
            (len == 3 && memcmp(name, "ord", 3) == 0) ||
            (len == 12 && memcmp(name, "char_by_code", 12) == 0)) {
            return true;
        }
    }
    return false;
}

bool sp_llvmaot_emit(SpArena *arena, const SpBytecode *bc,
                     const SpProgram *prog, bool hot_only, char **out_ll,
                     size_t *out_len, SpAotMethod **out_entries,
                     size_t *out_count)
{
    LT t;
    size_t k;
    bool suppress_graphics = llvm_graphics_bytecode(bc, prog);

    memset(&t, 0, sizeof(t));
    t.arena = arena;
    t.bc = bc;
    t.prog = prog;
    t.ctx = LLVMContextCreate();
    t.mod = LLVMModuleCreateWithNameInContext("nina78_llvm", t.ctx);
    t.t_i32 = LLVMInt32TypeInContext(t.ctx);
    t.t_i64 = LLVMInt64TypeInContext(t.ctx);
    t.t_i1 = LLVMInt1TypeInContext(t.ctx);
    t.t_dbl = LLVMDoubleTypeInContext(t.ctx);
    t.t_ptr = LLVMPointerType(LLVMInt8TypeInContext(t.ctx), 0);
    t.t_arena = t.t_ptr;
    t.t_val = LLVMStructCreateNamed(t.ctx, "SpValue");
    {
        LLVMTypeRef body[2];

        body[0] = t.t_i32;
        body[1] = t.t_i64;
        LLVMStructSetBody(t.t_val, body, 2, 0);
    }
    declare_rt(&t);

    for (k = 0; k < prog->method_count && !suppress_graphics; k++) {
        const SpMethodInfo *mi = &prog->methods[k];
        /* method_pc[k] = pc de OP_DEF_METHOD ; le corps commence après
         * l'opcode + ses 5 opérandes u32 et finit à son OP_RETURN. */
        uint32_t start = bc->method_pc[k] + 6;
        uint32_t end;
        {
            uint32_t p;

            for (p = start; p < bc->code_len; p++) {
                if (bc->code[p] == OP_RETURN) {
                    break;
                }
                /* saute les opérandes pour rester aligné */
                if (bc->code[p] == OP_PUSH_INT || bc->code[p] == OP_PUSH_FLOAT ||
                    bc->code[p] == OP_PUSH_DEC) {
                    p += 2;
                } else if (bc->code[p] == OP_PUSH_STR ||
                           bc->code[p] == OP_LOAD_LOCAL ||
                           bc->code[p] == OP_STORE_LOCAL ||
                           bc->code[p] == OP_LOAD_IVAR ||
                           bc->code[p] == OP_STORE_IVAR ||
                           bc->code[p] == OP_JMP ||
                           bc->code[p] == OP_JMP_IF_FALSE ||
                           bc->code[p] == OP_JMP_IF_TRUE ||
                           bc->code[p] == OP_BREAK || bc->code[p] == OP_NEXT) {
                    p += 1;
                } else if (bc->code[p] == OP_SEND ||
                           bc->code[p] == OP_SEND_BLOCK ||
                           bc->code[p] == OP_NEW ||
                           bc->code[p] == OP_ARRAY_LIT) {
                    p += 2;
                }
            }
            end = p < bc->code_len ? p + 1 : (uint32_t)bc->code_len;
        }
        const char *cn, *mn;
        size_t cnl, mnl;
        char fn_name[160];
        char cls[64], mth[64];
        size_t i, o;

        if (start >= bc->code_len) {
            continue;
        }
        /* hot_only : la méthode doit contenir un OP_WHILE-like ; le bytecode
         * n'a pas de marqueur, on scanne les JMP arrière comme proxy */
        if (hot_only) {
            bool has_loop = false;
            uint32_t pc;

            for (pc = start; pc < end && pc < bc->code_len; pc++) {
                uint32_t op = bc->code[pc];

                if (op == OP_JMP || op == OP_JMP_IF_FALSE ||
                    op == OP_JMP_IF_TRUE || op == OP_BREAK ||
                    op == OP_NEXT) {
                    int64_t d = (int32_t)bc->code[pc + 1];
                    if (d < 0) {
                        has_loop = true;
                        break;
                    }
                }
                /* saute les opérandes */
                if (op == OP_PUSH_INT || op == OP_PUSH_FLOAT ||
                    op == OP_PUSH_DEC) {
                    pc += 2;
                } else if (op == OP_PUSH_STR ||
                           op == OP_LOAD_LOCAL ||
                           op == OP_STORE_LOCAL || op == OP_LOAD_IVAR ||
                           op == OP_STORE_IVAR || op == OP_JMP ||
                           op == OP_JMP_IF_FALSE || op == OP_JMP_IF_TRUE ||
                           op == OP_BREAK || op == OP_NEXT) {
                    pc += 1;
                } else if (op == OP_SEND || op == OP_SEND_BLOCK ||
                           op == OP_NEW || op == OP_ARRAY_LIT ||
                           op == OP_DEF_CLASS || op == OP_DEF_METHOD ||
                           op == OP_ACTOR_SPAWN || op == OP_ACTOR_SEND) {
                    pc += 2;
                }
            }
            if (!has_loop) {
                continue;
            }
        }
        if (!sp_intern_name(&prog->names, prog->classes[mi->owner].name,
                             &cn, &cnl) ||
            !sp_intern_name(&prog->names, mi->name, &mn, &mnl)) {
            continue;
        }
        for (i = 0, o = 0; i < cnl && o < 63; i++) {
            char c = cn[i];

            cls[o++] = (c == '_' || (c >= 'a' && c <= 'z') ||
                        (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9'))
                           ? c
                           : '_';
        }
        cls[o] = 0;
        for (i = 0, o = 0; i < mnl && o < 63; i++) {
            char c = mn[i];

            mth[o++] = (c == '_' || (c >= 'a' && c <= 'z') ||
                        (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9'))
                           ? c
                           : '_';
        }
        mth[o] = 0;
        snprintf(fn_name, sizeof(fn_name), "sp_llvm_%s_%s", cls, mth);
        if (!translate_method(&t, mi, start, end, fn_name,
                              mi->slot_types)) {
            if (t.oom) {
                LLVMContextDispose(t.ctx);
                return false;
            }
            continue; /* fallback VM */
        }
        if (t.nent == t.capent) {
            size_t nc = t.capent == 0 ? 8 : t.capent * 2;
            SpAotMethod *nb = sp_arena_alloc(arena, nc * sizeof(SpAotMethod));
            char (*nf)[160] = sp_arena_alloc(arena, nc * 160);

            if (nb == NULL || nf == NULL) {
                t.oom = true;
                break;
            }
            if (t.entries != NULL) {
                memcpy(nb, t.entries, t.capent * sizeof(SpAotMethod));
                memcpy(nf, t.fn_names, t.capent * 160);
            }
            t.entries = nb;
            t.fn_names = nf;
            t.capent = nc;
        }
        t.entries[t.nent].cls = cn;
        t.entries[t.nent].method = mn;
        snprintf(t.fn_names[t.nent], 160, "%s", fn_name);
        t.nent++;
    }

    /* .ll = IR du module uniquement ; la table k_aot (C) est écrite par
     * main.c dans le .gen.c à partir de entries/fn_names. */
    {
        char *ir = LLVMPrintModuleToString(t.mod);

        if (ir == NULL) {
            LLVMContextDispose(t.ctx);
            return false;
        }
        *out_ll = sp_arena_alloc(arena, strlen(ir) + 1);
        if (*out_ll == NULL) {
            LLVMDisposeMessage(ir);
            LLVMContextDispose(t.ctx);
            return false;
        }
        strcpy(*out_ll, ir);
        *out_len = strlen(ir);
        LLVMDisposeMessage(ir);
    }
    *out_entries = t.entries;
    *out_count = t.nent;
    /* fn_names exposé via une sortie supplémentaire implicite : on le
     * stocke dans entries[i].fn == NULL et un tableau parallèle n'est
     * pas nécessaire — main.c regénère les noms depuis cls/method. */
    LLVMContextDispose(t.ctx);
    return true;
}
