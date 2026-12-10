/* native_arm64.c — CP-68 : émetteur aarch64 minimal (DISCOVERY §37.2).
 *
 * Sous-ensemble traduit nativement (top-level) :
 *   PUSH_INT/NIL/TRUE/FALSE, LOAD_LOCAL, STORE_LOCAL,
 *   ADD SUB MUL, LT LE GT GE EQ NE, NEG,
 *   JMP, JMP_IF_FALSE, JMP_IF_TRUE, POP, DUP, RETURN, HALT.
 * Tout autre opcode -> sp_native_arm64_run retourne 1 (fallback VM).
 * Arith/comparaison non-entiers -> fallback demandé à l'exécution (2).
 *
 * SpValue = { tag u32 @0 ; union 8 octets @8 } (16 octets).
 * Registres : x9 = ctx, x10-x15 = scratch.
 */
#include <pthread.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>

#include "native_arm64.h"

/* ---- encodage aarch64 ---- */
static uint32_t e_movz(int rd, uint64_t imm, int hw) {
    return 0xD2800000u | ((uint32_t)hw << 21) | ((uint32_t)(imm & 0xFFFF) << 5) | (uint32_t)rd;
}
static uint32_t e_movk(int rd, uint64_t imm, int hw) {
    return 0xF2800000u | ((uint32_t)hw << 21) | ((uint32_t)(imm & 0xFFFF) << 5) | (uint32_t)rd;
}
static uint32_t e_ldr64(int rt, int rn, int imm) {
    return 0xF9400000u | ((uint32_t)(imm / 8) << 10) | ((uint32_t)rn << 5) | (uint32_t)rt;
}
static uint32_t e_str64(int rt, int rn, int imm) {
    return 0xF9000000u | ((uint32_t)(imm / 8) << 10) | ((uint32_t)rn << 5) | (uint32_t)rt;
}
static uint32_t e_ldr32(int rt, int rn, int imm) {
    return 0xB9400000u | ((uint32_t)(imm / 4) << 10) | ((uint32_t)rn << 5) | (uint32_t)rt;
}
static uint32_t e_str32(int rt, int rn, int imm) {
    return 0xB9000000u | ((uint32_t)(imm / 4) << 10) | ((uint32_t)rn << 5) | (uint32_t)rt;
}
static uint32_t e_add(int rd, int rn, int rm) {
    return 0x8B000000u | ((uint32_t)rm << 16) | ((uint32_t)rn << 5) | (uint32_t)rd;
}
static uint32_t e_sub(int rd, int rn, int rm) {
    return 0xCB000000u | ((uint32_t)rm << 16) | ((uint32_t)rn << 5) | (uint32_t)rd;
}
static uint32_t e_cmp(int rn, int rm) { /* subs xzr, rn, rm */
    return 0xEB000000u | ((uint32_t)rm << 16) | ((uint32_t)rn << 5) | 31;
}
static uint32_t e_cset(int rd, int cond) { /* cset rd, cond */
    return 0x9ABF07E0u | (((uint32_t)(cond ^ 1)) << 12) | (uint32_t)rd;
}
static uint32_t e_mov(int rd, int rn) { /* mov rd, rn */
    return 0xAA0003E0u | ((uint32_t)rn << 5) | (uint32_t)rd;
}
static uint32_t e_b(int32_t off) {
    return 0x14000000u | ((uint32_t)(off >> 2) & 0x3FFFFFF);
}
static uint32_t e_bcond(int cond, int32_t off) {
    return 0x54000000u | (((uint32_t)(off >> 2) & 0x7FFFF) << 5) | (uint32_t)cond;
}
static uint32_t e_cbz(int rt, int32_t off) {
    return 0x34000000u | (((uint32_t)(off >> 2) & 0x7FFFF) << 5) | (uint32_t)rt;
}

/* conditions arm64 */
#define C_EQ 0
#define C_NE 1
#define C_GE 11
#define C_GT 12
#define C_LE 13
#define C_LT 10

/* ---- allocation mmap (hors arène, comme le code JIT) ---- */
static void *n64_alloc(size_t sz) {
    void *p = mmap(NULL, sz, PROT_READ | PROT_WRITE,
                   MAP_PRIVATE | MAP_ANON, -1, 0);
    return p == MAP_FAILED ? NULL : p;
}

/* ---- buffer de code ---- */
typedef struct {
    uint32_t *w;
    size_t len, cap;
} N64;

static void n64_emit(N64 *n, uint32_t x) {
    if (n->len == n->cap) {
        size_t old = n->cap * 4;
        size_t ncap = (n->cap ? n->cap * 2 : 256) * 4;
        uint32_t *nw = n64_alloc(ncap);
        if (!nw) return;
        if (n->w) { memcpy(nw, n->w, old); munmap(n->w, old); }
        n->w = nw;
        n->cap = ncap / 4;
    }
    n->w[n->len++] = x;
}

static void emit_mov_imm64(N64 *n, int rd, uint64_t v) {
    n64_emit(n, e_movz(rd, v & 0xFFFF, 0));
    if (v >> 16) n64_emit(n, e_movk(rd, (v >> 16) & 0xFFFF, 1));
    if (v >> 32) n64_emit(n, e_movk(rd, (v >> 32) & 0xFFFF, 2));
    if (v >> 48) n64_emit(n, e_movk(rd, (v >> 48) & 0xFFFF, 3));
}

/* add x13, x12, x13, lsl #4 (x13 = x12 + x13*16) */
static uint32_t e_add_lsl4(int rd, int rn, int rm) {
    return 0x8B000000u | ((uint32_t)rm << 16) | ((uint32_t)rn << 5) | (uint32_t)rd | (4u << 10);
}
static uint32_t e_stp_pre(int rt, int rt2) {  /* stp rt, rt2, [sp, #-16]! */
    return 0xA9800000u | (0x7Eu << 15) | ((uint32_t)rt2 << 10) | (31u << 5) | (uint32_t)rt;
}
static uint32_t e_ldp_post(int rt, int rt2) { /* ldp rt, rt2, [sp], #16 */
    return 0xA8C00000u | (2u << 15) | ((uint32_t)rt2 << 10) | (31u << 5) | (uint32_t)rt;
}

/* CP-68 étape 2c : x16 = sp (registre), x9 = ctx, sommet de pile en
 * w11/x10 quand top_valid. La mémoire n'est touchée qu'aux spills. */
static void emit_spill(N64 *n, int *top_valid) {
    if (!*top_valid) return;
    /* garde sp==0 : rien à spill */
    size_t br = n->len; n64_emit(n, e_cbz(16, 0));
    n64_emit(n, e_ldr64(12, 9, 0));          /* x12 = stack */
    n64_emit(n, e_movz(13, 1, 0));
    n64_emit(n, e_sub(13, 16, 13));          /* sp-1 */
    n64_emit(n, e_add_lsl4(13, 12, 13));     /* x13 = stack + (sp-1)*16 */
    n64_emit(n, e_str32(11, 13, 0));         /* tag */
    n64_emit(n, e_str64(10, 13, 8));         /* val */
    /* patch cbz -> instruction suivante (saut de 5 mots) */
    n->w[br] = e_cbz(16, (int32_t)((n->len - br) * 4));
    *top_valid = 0;
}

static void emit_reload(N64 *n, int *top_valid) {
    if (*top_valid) return;
    /* garde sp==0 : pas de sommet */
    size_t br = n->len; n64_emit(n, e_cbz(16, 0));
    n64_emit(n, e_ldr64(12, 9, 0));
    n64_emit(n, e_movz(13, 1, 0));
    n64_emit(n, e_sub(13, 16, 13));
    n64_emit(n, e_add_lsl4(13, 12, 13));
    n64_emit(n, e_ldr32(11, 13, 0));         /* tag */
    n64_emit(n, e_ldr64(10, 13, 8));         /* val */
    n->w[br] = e_cbz(16, (int32_t)((n->len - br) * 4));
    *top_valid = 1;
}

static void emit_sp_inc(N64 *n) {
    n64_emit(n, e_movz(13, 1, 0));
    n64_emit(n, e_add(16, 16, 13));
}

static void emit_sp_dec(N64 *n) {
    n64_emit(n, e_movz(13, 1, 0));
    n64_emit(n, e_sub(16, 16, 13));
}

typedef struct {
    size_t word_idx;
    size_t target_pc;
    int kind; /* 0 = b, 1 = bcond, 2 = cbz */
    int cond;
    int rt;
} Fixup;

typedef struct {
    size_t *pc_off;   /* pc -> index mot, SIZE_MAX si pas début d'opcode */
    Fixup *fix;
    size_t nfix, fixcap;
    size_t fb_word;   /* label fallback (fin de fonction) */
} T;

static void add_fix(T *t, size_t wi, size_t tpc, int kind, int cond, int rt) {
    if (t->nfix == t->fixcap) {
        size_t old = t->fixcap * sizeof(Fixup);
        size_t ncap = (t->fixcap ? t->fixcap * 2 : 64) * sizeof(Fixup);
        Fixup *nf = n64_alloc(ncap);
        if (t->fix) { memcpy(nf, t->fix, old); munmap(t->fix, old); }
        t->fix = nf;
        t->fixcap = ncap / sizeof(Fixup);
    }
    t->fix[t->nfix++] = (Fixup){ wi, tpc, kind, cond, rt };
}

int sp_native_arm64_run(SpArena *arena, SpDiag *diag, const SpBytecode *bc,
                        const SpProgram *prog, uint64_t max_steps)
{
    N64 n = { 0 };
    T t;
    size_t pc;
    int rc = 0;
    void *mem;
    int (*fn)(N64Ctx *);
    N64Ctx ctx;
    SpValue *stack = n64_alloc(4096 * sizeof(SpValue));
    SpValue *locals = n64_alloc(256 * sizeof(SpValue));

    (void)arena; (void)prog;
    memset(&t, 0, sizeof t);
    t.pc_off = n64_alloc(bc->code_len * sizeof(size_t));
    for (pc = 0; pc < bc->code_len; pc++) t.pc_off[pc] = SIZE_MAX;
    /* cibles de sauts : il faut y arriver avec le sommet en mémoire */
    char *is_target = n64_alloc(bc->code_len);
    memset(is_target, 0, bc->code_len);
    for (pc = 0; pc + 1 < bc->code_len; pc++) {
        uint32_t o = bc->code[pc];
        if (o == OP_JMP || o == OP_JMP_IF_FALSE || o == OP_JMP_IF_TRUE) {
            int64_t d = (int32_t)bc->code[pc + 1];
            size_t tgt = (size_t)((int64_t)pc + 2 + d);
            if (tgt < bc->code_len) is_target[tgt] = 1;
        }
    }
    int top_valid = 0;

    /* prologue : sauve x29/x30 + x19-x26 (locaux en registres), x16 = sp */
    n64_emit(&n, e_stp_pre(29, 30));
    n64_emit(&n, e_stp_pre(19, 20));
    n64_emit(&n, e_stp_pre(21, 22));
    n64_emit(&n, e_stp_pre(23, 24));
    n64_emit(&n, e_stp_pre(25, 26));
    n64_emit(&n, e_mov(9, 0));  /* x9 = ctx */
    n64_emit(&n, e_ldr64(16, 9, 8)); /* x16 = sp */
    pc = 0;
    while (pc < bc->code_len) {
        uint32_t op = bc->code[pc];
        t.pc_off[pc] = n.len;
        /* étape 2d : invariant "sommet toujours en registres" — aucun
         * spill/reload aux frontières d'opcodes, les sauts sont gratuits. */
        switch (op) {
        case OP_PUSH_INT: {
            uint64_t v = (uint64_t)bc->code[pc + 1] | ((uint64_t)bc->code[pc + 2] << 32);
            emit_spill(&n, &top_valid);
            emit_mov_imm64(&n, 10, v);
            n64_emit(&n, e_movz(11, SP_VAL_INT, 0));
            emit_sp_inc(&n);
            top_valid = 1;
            pc += 3;
            break;
        }
        case OP_PUSH_NIL:
            emit_spill(&n, &top_valid);
            n64_emit(&n, e_movz(10, 0, 0));
            n64_emit(&n, e_movz(11, SP_VAL_NIL, 0));
            emit_sp_inc(&n);
            top_valid = 1;
            pc += 1;
            break;
        case OP_PUSH_TRUE:
            emit_spill(&n, &top_valid);
            n64_emit(&n, e_movz(10, 1, 0));
            n64_emit(&n, e_movz(11, SP_VAL_BOOL, 0));
            emit_sp_inc(&n);
            top_valid = 1;
            pc += 1;
            break;
        case OP_PUSH_FALSE:
            emit_spill(&n, &top_valid);
            n64_emit(&n, e_movz(10, 0, 0));
            n64_emit(&n, e_movz(11, SP_VAL_BOOL, 0));
            emit_sp_inc(&n);
            top_valid = 1;
            pc += 1;
            break;
        case OP_LOAD_LOCAL: {
            uint32_t slot = bc->code[pc + 1];
            if (slot >= 256) { rc = 1; goto done; }
            emit_spill(&n, &top_valid);
            if (slot < 8) {
                /* val en registre x19+slot, tag en mémoire */
                n64_emit(&n, e_mov(10, 19 + (int)slot));
                n64_emit(&n, e_ldr64(12, 9, 24));
                n64_emit(&n, e_ldr32(11, 12, (int)slot * 16));
            } else {
                n64_emit(&n, e_ldr64(12, 9, 24));
                n64_emit(&n, e_ldr32(11, 12, (int)slot * 16));
                n64_emit(&n, e_ldr64(10, 12, (int)slot * 16 + 8));
            }
            emit_sp_inc(&n);
            top_valid = 1;
            pc += 2;
            break;
        }
        case OP_STORE_LOCAL: {
            uint32_t slot = bc->code[pc + 1];
            if (slot >= 256) { rc = 1; goto done; }
            /* sommet en registres : w11/x10 -> locals[slot] */
            n64_emit(&n, e_ldr64(12, 9, 24));
            n64_emit(&n, e_str32(11, 12, (int)slot * 16));
            if (slot < 8)
                n64_emit(&n, e_mov(19 + (int)slot, 10));
            else
                n64_emit(&n, e_str64(10, 12, (int)slot * 16 + 8));
            emit_sp_dec(&n);
            emit_reload(&n, &top_valid);       /* sommet toujours en regs */
            pc += 2;
            break;
        }
        case OP_ADD: case OP_SUB: case OP_MUL:
        case OP_LT: case OP_LE: case OP_GT: case OP_GE:
        case OP_EQ: case OP_NE: {
            int cond = C_EQ;
            size_t fb1, fb2;
            /* b = sommet (w11/x10) ; a = sous-sommet */
            n64_emit(&n, e_mov(14, 11));           /* x14 = tag b */
            n64_emit(&n, e_mov(8, 10));            /* x8 = val b */
            emit_sp_dec(&n);
            emit_reload(&n, &top_valid);           /* a : w11, x10 */
            n64_emit(&n, e_movz(12, SP_VAL_INT, 0));
            n64_emit(&n, e_cmp(11, 12));
            fb1 = n.len; n64_emit(&n, e_bcond(C_NE, 0));
            n64_emit(&n, e_cmp(14, 12));
            fb2 = n.len; n64_emit(&n, e_bcond(C_NE, 0));
            switch (op) {
            case OP_ADD: n64_emit(&n, e_add(10, 10, 8)); break;
            case OP_SUB: n64_emit(&n, e_sub(10, 10, 8)); break;
            case OP_MUL:
                n64_emit(&n, 0x9B000000u | (8u << 16) | (10u << 5) | 10u); break;
            case OP_LT: cond = C_LT; goto cmpcase;
            case OP_LE: cond = C_LE; goto cmpcase;
            case OP_GT: cond = C_GT; goto cmpcase;
            case OP_GE: cond = C_GE; goto cmpcase;
            case OP_EQ: cond = C_EQ; goto cmpcase;
            case OP_NE: cond = C_NE; goto cmpcase;
            cmpcase:
                n64_emit(&n, e_cmp(10, 8));
                n64_emit(&n, e_cset(10, cond));
                break;
            }
            if (op == OP_ADD || op == OP_SUB || op == OP_MUL)
                n64_emit(&n, e_movz(11, SP_VAL_INT, 0));
            else
                n64_emit(&n, e_movz(11, SP_VAL_BOOL, 0));
            top_valid = 1;                     /* résultat = sommet */
            add_fix(&t, fb1, SIZE_MAX, 3, 0, 0);
            add_fix(&t, fb2, SIZE_MAX, 3, 0, 0);
            pc += 1;
            break;
        }
        case OP_NEG:
            n64_emit(&n, e_movz(12, SP_VAL_INT, 0));
            n64_emit(&n, e_cmp(11, 12));
            {
                size_t fb = n.len; n64_emit(&n, e_bcond(C_NE, 0));
                add_fix(&t, fb, SIZE_MAX, 3, 0, 0);
            }
            n64_emit(&n, e_sub(10, 31, 10));       /* neg : sub x10, xzr, x10 */
            pc += 1;
            break;
        case OP_JMP: {
            int64_t d = (int32_t)bc->code[pc + 1];
            size_t target = (size_t)((int64_t)pc + 2 + d);
            /* sommet reste en registres : la cible fait reload si besoin */
            if (d < 0) {
                /* compteur de pas sur saut arrière : +8/jump ~ corps moyen */
                n64_emit(&n, e_ldr64(10, 9, 40));
                n64_emit(&n, e_movz(11, 8, 0));
                n64_emit(&n, e_add(10, 10, 11));
                n64_emit(&n, e_str64(10, 9, 40));
                n64_emit(&n, e_ldr64(11, 9, 48));
                n64_emit(&n, e_cmp(10, 11));
                add_fix(&t, n.len, SIZE_MAX, 3, 0, 0);
                n64_emit(&n, e_bcond(C_GT, 0));
            }
            add_fix(&t, n.len, target, 0, 0, 0);
            n64_emit(&n, e_b(0));
            pc += 2;
            break;
        }
        case OP_JMP_IF_FALSE: {
            int64_t d = (int32_t)bc->code[pc + 1];
            size_t target = (size_t)((int64_t)pc + 2 + d);
            if (d < 0) {
                /* compteur de pas sur saut arrière : +8/jump ~ corps moyen */
                n64_emit(&n, e_ldr64(10, 9, 40));
                n64_emit(&n, e_movz(11, 8, 0));
                n64_emit(&n, e_add(10, 10, 11));
                n64_emit(&n, e_str64(10, 9, 40));
                n64_emit(&n, e_ldr64(11, 9, 48));
                n64_emit(&n, e_cmp(10, 11));
                add_fix(&t, n.len, SIZE_MAX, 3, 0, 0);
                n64_emit(&n, e_bcond(C_GT, 0));
            }
            /* sommet en registres : w11 tag, x10 val ; falsy = NIL ou (BOOL et val==0) */
            n64_emit(&n, e_cbz(11, 0));
            add_fix(&t, n.len - 1, target, 2, 0, 11);
            n64_emit(&n, e_movz(12, SP_VAL_BOOL, 0));
            n64_emit(&n, e_cmp(11, 12));
            n64_emit(&n, e_bcond(C_NE, 8));       /* truthy : saute le cbz val */
            n64_emit(&n, e_cbz(10, 0));
            add_fix(&t, n.len - 1, target, 2, 0, 10);
            emit_sp_dec(&n);
            emit_reload(&n, &top_valid);
            pc += 2;
            break;
        }
        case OP_JMP_IF_TRUE:
            rc = 1; goto done;                     /* non supporté -> fallback */
        case OP_POP:
            emit_sp_dec(&n);
            emit_reload(&n, &top_valid);
            pc += 1;
            break;
        case OP_DUP:
            emit_spill(&n, &top_valid);
            emit_sp_inc(&n);
            emit_reload(&n, &top_valid);
            pc += 1;
            break;
        case OP_RETURN: case OP_HALT:
            emit_spill(&n, &top_valid);
            n64_emit(&n, e_movz(0, 0, 0));         /* x0 = 0 */
            goto epilogue;
        default:
            rc = 1; goto done;                     /* opcode non supporté */
        }
    }
    n64_emit(&n, e_movz(0, 0, 0));
epilogue:
    /* label fallback : x0 = 1/2, retour */
    t.fb_word = n.len;
    n64_emit(&n, e_str64(16, 9, 8)); /* sp -> ctx */
    n64_emit(&n, e_ldp_post(25, 26));
    n64_emit(&n, e_ldp_post(23, 24));
    n64_emit(&n, e_ldp_post(21, 22));
    n64_emit(&n, e_ldp_post(19, 20));
    n64_emit(&n, e_ldp_post(29, 30));
    n64_emit(&n, 0xD65F03C0); /* ret */
    /* prologue de fallback (atteint par branchements fixup kind 3) */
    {
        size_t fb = n.len;
        n64_emit(&n, e_str64(16, 9, 8));
        n64_emit(&n, e_movz(0, 2, 0));
        n64_emit(&n, e_ldp_post(25, 26));
        n64_emit(&n, e_ldp_post(23, 24));
        n64_emit(&n, e_ldp_post(21, 22));
        n64_emit(&n, e_ldp_post(19, 20));
        n64_emit(&n, e_ldp_post(29, 30));
        n64_emit(&n, 0xD65F03C0);
        /* patch fixups kind 3 -> fb ; kind 0/2 -> pc_off[target] */
        for (size_t i = 0; i < t.nfix; i++) {
            Fixup *f = &t.fix[i];
            int32_t off;
            if (f->kind == 3) {
                off = (int32_t)((fb - f->word_idx) * 4);
                n.w[f->word_idx] = (n.w[f->word_idx] & 0xFF00001Fu) |
                                   (((uint32_t)(off >> 2) & 0x7FFFF) << 5);
            } else if (f->kind == 0) {
                off = (int32_t)((t.pc_off[f->target_pc] - f->word_idx) * 4);
                n.w[f->word_idx] = e_b(off);
            } else { /* cbz */
                off = (int32_t)((t.pc_off[f->target_pc] - f->word_idx) * 4);
                n.w[f->word_idx] = e_cbz(f->rt, off);
            }
        }
    }

    /* exécution : mmap JIT (Apple Silicon W^X) */
    pthread_jit_write_protect_np(0);
    mem = mmap(NULL, n.len * 4, PROT_READ | PROT_WRITE | PROT_EXEC,
               MAP_PRIVATE | MAP_ANON | MAP_JIT, -1, 0);
    if (mem == MAP_FAILED) { rc = 1; goto done; }
    memcpy(mem, n.w, n.len * 4);
    pthread_jit_write_protect_np(1);
    fn = (int (*)(N64Ctx *))mem;

    memset(&ctx, 0, sizeof ctx);
    ctx.stack = stack;
    ctx.sp = 0;
    ctx.stack_cap = 4096;
    ctx.locals = locals;
    ctx.locals_cap = 256;
    ctx.max_steps = max_steps;
    {
        int r = fn(&ctx);
        if (r == 2) rc = 2;
        else if (r != 0) rc = 3;
    }
    pthread_jit_write_protect_np(0);
    munmap(mem, n.len * 4);
    pthread_jit_write_protect_np(1);
    munmap(stack, 4096 * sizeof(SpValue));
    munmap(locals, 256 * sizeof(SpValue));

done:
    if (n.w) munmap(n.w, n.cap * 4);
    if (t.pc_off) munmap(t.pc_off, bc->code_len * sizeof(size_t));
    if (is_target) munmap(is_target, bc->code_len);
    if (t.fix) munmap(t.fix, t.fixcap * sizeof(Fixup));
    (void)diag;
    return rc;
}
