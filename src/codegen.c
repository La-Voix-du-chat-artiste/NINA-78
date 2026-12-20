/* codegen.c — CP-38 : AST résolu -> bytecode stack-machine.
 *
 * Chaque expression émet du code qui pousse UNE valeur ; chaque
 * instruction émet son code + OP_POP sauf si sa valeur est consommée.
 * Les sauts sont des deltas relatifs (u32) depuis l'opcode suivant.
 * Les noms sont les symboles du resolver (déjà internés) ; les chaînes
 * vont dans un pool de constantes.
 */
#include <string.h>

#include "codegen.h"
#include "lexer.h"

typedef struct {
    SpArena *arena;
    SpDiag *diag;
    SpAst *ast;
    SpProgram *prog;
    SpBytecode *bc;
    bool ok;
    /* piles de fixups pour break/next de la boucle englobante */
    size_t *break_fix;
    size_t break_count, break_cap;
    size_t *next_fix;
    size_t next_count, next_cap;
    bool infer;                 /* CP-80 : --infer */
    const SpMethodInfo *cur_method; /* méthode en cours d'émission */
} Cg;

static void cg_fail(Cg *g, SpErrorCode code, const SpAstNode *n,
                    const char *msg)
{
    if (!g->ok) {
        return;
    }
    g->ok = false;
    sp_diag_set(g->diag, code, n != NULL ? n->line : 0,
                n != NULL ? n->col : 0, "%s", msg);
}

static bool cg_emit(Cg *g, uint32_t word)
{
    if (g->bc->code_len == g->bc->code_cap) {
        size_t ncap = g->bc->code_cap == 0 ? 256 : g->bc->code_cap * 2;
        uint32_t *nb = sp_arena_alloc(g->arena, ncap * sizeof(uint32_t));
        if (nb == NULL) {
            cg_fail(g, SP_ERR_OUT_OF_MEMORY, NULL, "arene (codegen code)");
            return false;
        }
        if (g->bc->code_len > 0) {
            memcpy(nb, g->bc->code, g->bc->code_len * sizeof(uint32_t));
        }
        g->bc->code = nb;
        g->bc->code_cap = ncap;
    }
    g->bc->code[g->bc->code_len++] = word;
    return true;
}

static bool cg_op(Cg *g, uint32_t op, const SpAstNode *n)
{
    /* debug line : une entrée par instruction (pc pair) */
    if (g->bc->dbg_len == g->bc->dbg_cap) {
        size_t ncap = g->bc->dbg_cap == 0 ? 256 : g->bc->dbg_cap * 2;
        uint32_t *nl = sp_arena_alloc(g->arena, ncap * sizeof(uint32_t));
        uint32_t *nc = sp_arena_alloc(g->arena, ncap * sizeof(uint32_t));
        if (nl == NULL || nc == NULL) {
            cg_fail(g, SP_ERR_OUT_OF_MEMORY, NULL, "arene (codegen dbg)");
            return false;
        }
        if (g->bc->dbg_len > 0) {
            memcpy(nl, g->bc->lines, g->bc->dbg_len * sizeof(uint32_t));
            memcpy(nc, g->bc->cols, g->bc->dbg_len * sizeof(uint32_t));
        }
        g->bc->lines = nl;
        g->bc->cols = nc;
        g->bc->dbg_cap = ncap;
    }
    g->bc->lines[g->bc->dbg_len] = n != NULL ? n->line : 0;
    g->bc->cols[g->bc->dbg_len] = n != NULL ? n->col : 0;
    g->bc->dbg_len++;
    return cg_emit(g, op);
}

static bool cg_u32(Cg *g, uint32_t w)
{
    return cg_emit(g, w);
}

/* Pool de chaînes : dédupliqué. */
static bool cg_str(Cg *g, const char *bytes, size_t len, uint32_t *idx)
{
    size_t i;

    for (i = 0; i < g->bc->str_count; i++) {
        uint32_t sym = g->bc->str_const[i];
        const char *b;
        size_t l;

        if (!sp_intern_name(&g->prog->names, sym, &b, &l) ||
            l != len || memcmp(b, bytes, len) != 0) {
            continue;
        }
        *idx = (uint32_t)i;
        return true;
    }
    {
        uint32_t sym;

        if (!sp_intern(&g->prog->names, g->arena, bytes, len, &sym)) {
            cg_fail(g, SP_ERR_OUT_OF_MEMORY, NULL, "arene (codegen str)");
            return false;
        }
        if (g->bc->str_count == g->bc->str_cap) {
            size_t ncap = g->bc->str_cap == 0 ? 64 : g->bc->str_cap * 2;
            uint32_t *nb = sp_arena_alloc(g->arena, ncap * sizeof(uint32_t));
            if (nb == NULL) {
                cg_fail(g, SP_ERR_OUT_OF_MEMORY, NULL, "arene (codegen strs)");
                return false;
            }
            if (g->bc->str_count > 0) {
                memcpy(nb, g->bc->str_const,
                       g->bc->str_count * sizeof(uint32_t));
            }
            g->bc->str_const = nb;
            g->bc->str_cap = ncap;
        }
        g->bc->str_const[g->bc->str_count] = sym;
        *idx = (uint32_t)g->bc->str_count++;
    }
    return true;
}

/* Position courante (pour les sauts). */
static size_t cg_pc(Cg *g)
{
    return g->bc->code_len;
}

/* Émet un saut avec delta à patcher ; retourne la position du delta. */
static bool cg_jmp(Cg *g, uint32_t op, const SpAstNode *n, size_t *delta_pos)
{
    if (!cg_op(g, op, n) || !cg_u32(g, 0)) {
        return false;
    }
    *delta_pos = g->bc->code_len - 1;
    return true;
}

static void cg_patch(Cg *g, size_t delta_pos, size_t target)
{
    /* delta signé (saut arrière possible) : stocké en complément à 2 */
    int64_t d = (int64_t)target - (int64_t)delta_pos - 1;

    g->bc->code[delta_pos] = (uint32_t)d;
}

static bool cg_expr(Cg *g, SpNodeId id);
static bool cg_stmt(Cg *g, SpNodeId id);
static bool cg_block(Cg *g, SpNodeId block);
static bool cg_block_keep(Cg *g, SpNodeId block);

static SpAstNode *cg_node(Cg *g, SpNodeId id)
{
    SpAstNode *n = sp_ast_get(g->ast, id);

    if (n == NULL) {
        cg_fail(g, SP_ERR_INTERNAL, NULL, "table AST incoherente (codegen)");
    }
    return n;
}

static SpNodeId cg_child(Cg *g, const SpAstNode *n, size_t i)
{
    return sp_ast_child(g->ast, n, i);
}

/* Symbole interné d'un noeud nommé (le resolver ne le stocke pas dans
 * ival pour les appels). */
static bool cg_sym(Cg *g, const SpAstNode *n, uint32_t *sym)
{
    if (!sp_intern(&g->prog->names, g->arena, n->text, n->text_len, sym)) {
        cg_fail(g, SP_ERR_OUT_OF_MEMORY, n, "arene (codegen sym)");
        return false;
    }
    return true;
}

static bool cg_expr(Cg *g, SpNodeId id)
{
    SpAstNode *n = cg_node(g, id);
    SpNodeId c;

    if (n == NULL || !g->ok) {
        return false;
    }
    switch (n->kind) {
    case SP_NODE_INT_LIT:
        return cg_op(g, OP_PUSH_INT, n) &&
               cg_emit(g, (uint32_t)((uint64_t)n->ival & 0xFFFFFFFFu)) &&
               cg_emit(g, (uint32_t)(((uint64_t)n->ival >> 32) & 0xFFFFFFFFu));
    case SP_NODE_DEC_LIT: /* CP-48 */
        return cg_op(g, OP_PUSH_DEC, n) &&
               cg_emit(g, (uint32_t)((uint64_t)n->ival & 0xFFFFFFFFu)) &&
               cg_emit(g, (uint32_t)(((uint64_t)n->ival >> 32) & 0xFFFFFFFFu));
    case SP_NODE_FLOAT_LIT: { /* CP-60 */
        uint64_t bits;
        memcpy(&bits, &n->fval, sizeof(bits));
        return cg_op(g, OP_PUSH_FLOAT, n) &&
               cg_emit(g, (uint32_t)(bits & 0xFFFFFFFFu)) &&
               cg_emit(g, (uint32_t)(bits >> 32));
    }
    case SP_NODE_STR_LIT: {
        uint32_t idx;

        if (!cg_str(g, n->text, n->text_len, &idx)) {
            return false;
        }
        return cg_op(g, OP_PUSH_STR, n) && cg_u32(g, idx);
    }
    case SP_NODE_NIL_LIT:
        return cg_op(g, OP_PUSH_NIL, n);
    case SP_NODE_TRUE_LIT:
        return cg_op(g, OP_PUSH_TRUE, n);
    case SP_NODE_FALSE_LIT:
        return cg_op(g, OP_PUSH_FALSE, n);
    case SP_NODE_SELF:
        return cg_op(g, OP_PUSH_SELF, n);
    case SP_NODE_NAME:
        switch (n->op) {
        case SP_RSLT_PARAM:
        case SP_RSLT_LOCAL:
            return cg_op(g, OP_LOAD_LOCAL, n) && cg_u32(g, (uint32_t)n->ival);
        case SP_RSLT_CALL: {
            /* appel zéro argument sans récepteur : self implicite */
            uint32_t sym;

            if (!cg_sym(g, n, &sym)) {
                return false;
            }
            return cg_op(g, OP_PUSH_SELF, n) &&
                   cg_op(g, OP_SEND, n) && cg_u32(g, sym) &&
                   cg_u32(g, 0);
        }
        default:
            cg_fail(g, SP_ERR_INTERNAL, n, "nom non résolu (codegen)");
            return false;
        }
    case SP_NODE_IVAR_REF:
        return cg_op(g, OP_LOAD_IVAR, n) && cg_u32(g, (uint32_t)n->ival);
    case SP_NODE_UNARY: {
        SpNodeId op_id = cg_child(g, n, 0);

        if (!cg_expr(g, op_id)) {
            return false;
        }
        if (n->op == (uint32_t)SP_TOK_BANG) {
            return cg_op(g, OP_NOT, n);
        }
        return cg_op(g, OP_NEG, n);
    }
    case SP_NODE_BINARY: {
        static const struct { uint32_t tok; uint32_t op; } map[] = {
            { SP_TOK_PLUS, OP_ADD }, { SP_TOK_MINUS, OP_SUB },
            { SP_TOK_STAR, OP_MUL }, { SP_TOK_SLASH, OP_DIV },
            { SP_TOK_PERCENT, OP_MOD }, { SP_TOK_LT, OP_LT },
            { SP_TOK_LE, OP_LE }, { SP_TOK_GT, OP_GT },
            { SP_TOK_GE, OP_GE }, { SP_TOK_EQ, OP_EQ },
            { SP_TOK_NEQ, OP_NE },
        };
        size_t i;
        uint32_t op = 0xFFFFFFFFu;

        for (i = 0; i < sizeof(map) / sizeof(map[0]); i++) {
            if (map[i].tok == n->op) {
                op = map[i].op;
                break;
            }
        }
        /* CP-80 : opcodes spécialisés si --infer et les 2 opérandes
         * sont des slots inférés INT (I64) ou DOUBLE (F64). */
        if (op != 0xFFFFFFFFu && g->infer && g->cur_method != NULL &&
            g->cur_method->slot_types != NULL) {
            SpAstNode *l = cg_node(g, cg_child(g, n, 0));
            SpAstNode *rr = cg_node(g, cg_child(g, n, 1));
            uint8_t lt = SP_ST_OTHER, rt = SP_ST_OTHER;

            if (l != NULL && l->kind == SP_NODE_NAME &&
                (l->op == (uint32_t)SP_RSLT_LOCAL ||
                 l->op == (uint32_t)SP_RSLT_PARAM) &&
                (size_t)l->ival < g->cur_method->param_count +
                                     g->cur_method->local_count) {
                lt = g->cur_method->slot_types[l->ival];
            }
            if (rr != NULL && rr->kind == SP_NODE_NAME &&
                (rr->op == (uint32_t)SP_RSLT_LOCAL ||
                 rr->op == (uint32_t)SP_RSLT_PARAM) &&
                (size_t)rr->ival < g->cur_method->param_count +
                                      g->cur_method->local_count) {
                rt = g->cur_method->slot_types[rr->ival];
            }
            if (lt != SP_ST_OTHER && lt == rt) {
                static const struct { uint32_t gen; uint32_t i64; uint32_t f64; }
                spec[] = {
                    { OP_ADD, OP_ADD_I64, OP_ADD_F64 },
                    { OP_SUB, OP_SUB_I64, OP_SUB_F64 },
                    { OP_MUL, OP_MUL_I64, OP_MUL_F64 },
                    { OP_LT, OP_LT_I64, 0 }, { OP_LE, OP_LE_I64, 0 },
                    { OP_GT, OP_GT_I64, 0 }, { OP_GE, OP_GE_I64, 0 },
                    { OP_EQ, OP_EQ_I64, 0 },
                };
                size_t si;

                for (si = 0; si < sizeof(spec) / sizeof(spec[0]); si++) {
                    if (spec[si].gen == op) {
                        uint32_t sop = lt == SP_ST_INT
                                           ? spec[si].i64
                                           : (lt == SP_ST_DBL ? spec[si].f64 : 0);

                        if (sop != 0) {
                            op = sop;
                        }
                        break;
                    }
                }
            }
        }
        if (op == 0xFFFFFFFFu) {
            if (n->op == (uint32_t)SP_TOK_AND_AND) {
                /* court-circuit : lhs ; DUP ; JMP_IF_FALSE fin (garde lhs
                 * falsy sur la pile) ; POP ; rhs ; fin: */
                size_t p1;

                if (!cg_expr(g, cg_child(g, n, 0))) {
                    return false;
                }
                if (!cg_op(g, OP_DUP, n) ||
                    !cg_jmp(g, OP_JMP_IF_FALSE, n, &p1)) {
                    return false;
                }
                if (!cg_op(g, OP_POP, n)) {
                    return false;
                }
                if (!cg_expr(g, cg_child(g, n, 1))) {
                    return false;
                }
                cg_patch(g, p1, cg_pc(g));
                return true;
            }
            if (n->op == (uint32_t)SP_TOK_OR_OR) {
                size_t p1;

                if (!cg_expr(g, cg_child(g, n, 0))) {
                    return false;
                }
                if (!cg_op(g, OP_DUP, n) ||
                    !cg_jmp(g, OP_JMP_IF_TRUE, n, &p1)) {
                    return false;
                }
                if (!cg_op(g, OP_POP, n)) {
                    return false;
                }
                if (!cg_expr(g, cg_child(g, n, 1))) {
                    return false;
                }
                cg_patch(g, p1, cg_pc(g));
                return true;
            }
            cg_fail(g, SP_ERR_INTERNAL, n, "opérateur binaire inconnu");
            return false;
        }
        if (!cg_expr(g, cg_child(g, n, 0)) ||
            !cg_expr(g, cg_child(g, n, 1))) {
            return false;
        }
        return cg_op(g, op, n);
    }
    case SP_NODE_ASSIGN:
    case SP_NODE_OP_ASSIGN: {
        SpNodeId t = cg_child(g, n, 0);
        SpNodeId v = cg_child(g, n, 1);
        SpAstNode *tn = cg_node(g, t);

        if (tn == NULL) {
            return false;
        }
        if (n->kind == SP_NODE_OP_ASSIGN) {
            /* target op= value : charge target, évalue value, applique */
            static const struct { uint32_t tok; uint32_t op; } map[] = {
                { SP_TOK_PLUS_ASSIGN, OP_ADD }, { SP_TOK_MINUS_ASSIGN, OP_SUB },
            };
            size_t i;
            uint32_t op = 0xFFFFFFFFu;

            for (i = 0; i < sizeof(map) / sizeof(map[0]); i++) {
                if (map[i].tok == n->op) {
                    op = map[i].op;
                    break;
                }
            }
            if (op == 0xFFFFFFFFu) {
                cg_fail(g, SP_ERR_INTERNAL, n, "op-assign inconnu");
                return false;
            }
            if (tn->kind == SP_NODE_NAME &&
                (tn->op == (uint32_t)SP_RSLT_LOCAL ||
                 tn->op == (uint32_t)SP_RSLT_PARAM)) {
                if (!cg_op(g, OP_LOAD_LOCAL, tn) ||
                    !cg_u32(g, (uint32_t)tn->ival) ||
                    !cg_expr(g, v) || !cg_op(g, op, n) ||
                    !cg_op(g, OP_DUP, n) ||
                    !cg_op(g, OP_STORE_LOCAL, tn) ||
                    !cg_u32(g, (uint32_t)tn->ival)) {
                    return false;
                }
                return true;
            }
            if (tn->kind == SP_NODE_IVAR_REF) {
                if (!cg_op(g, OP_LOAD_IVAR, tn) ||
                    !cg_u32(g, (uint32_t)tn->ival) ||
                    !cg_expr(g, v) || !cg_op(g, op, n) ||
                    !cg_op(g, OP_DUP, n) ||
                    !cg_op(g, OP_STORE_IVAR, tn) ||
                    !cg_u32(g, (uint32_t)tn->ival)) {
                    return false;
                }
                return true;
            }
            if (tn->kind == SP_NODE_INDEX) {
                /* a[i] op= v : recv idx DUP2 INDEX(old) value op INDEX_SET */
                if (!cg_expr(g, cg_child(g, tn, 0)) ||
                    !cg_expr(g, cg_child(g, tn, 1)) ||
                    !cg_op(g, OP_DUP2, n) ||
                    !cg_op(g, OP_INDEX, n) ||
                    !cg_expr(g, v) || !cg_op(g, op, n) ||
                    !cg_op(g, OP_INDEX_SET, n)) {
                    return false;
                }
                return true;
            }
            cg_fail(g, SP_ERR_INTERNAL, tn, "cible op-assign invalide");
            return false;
        }
        /* assign simple */
        if (tn->kind == SP_NODE_INDEX) {
            /* a[i] = v : recv, idx, value, INDEX_SET (pousse value) */
            if (!cg_expr(g, cg_child(g, tn, 0)) ||
                !cg_expr(g, cg_child(g, tn, 1)) ||
                !cg_expr(g, v) ||
                !cg_op(g, OP_INDEX_SET, n)) {
                return false;
            }
            return true;
        }
        /* value, DUP, store */
        if (!cg_expr(g, v)) {
            return false;
        }
        if (tn->kind == SP_NODE_NAME &&
            (tn->op == (uint32_t)SP_RSLT_LOCAL ||
             tn->op == (uint32_t)SP_RSLT_PARAM)) {
            return cg_op(g, OP_DUP, n) &&
                   cg_op(g, OP_STORE_LOCAL, tn) &&
                   cg_u32(g, (uint32_t)tn->ival);
        }
        if (tn->kind == SP_NODE_IVAR_REF) {
            return cg_op(g, OP_DUP, n) &&
                   cg_op(g, OP_STORE_IVAR, tn) &&
                   cg_u32(g, (uint32_t)tn->ival);
        }
        cg_fail(g, SP_ERR_INTERNAL, tn, "cible d'affectation invalide");
        return false;
    }
    case SP_NODE_INDEX:
        if (!cg_expr(g, cg_child(g, n, 0)) ||
            !cg_expr(g, cg_child(g, n, 1))) {
            return false;
        }
        return cg_op(g, OP_INDEX, n);
    case SP_NODE_ARRAY_LIT: {
        size_t count = 0;

        for (c = n->first_child; c != SP_NODE_INVALID;
             c = sp_ast_get(g->ast, c)->next_sibling) {
            if (!cg_expr(g, c)) {
                return false;
            }
            count++;
        }
        return cg_op(g, OP_ARRAY_LIT, n) && cg_u32(g, (uint32_t)count);
    }
    case SP_NODE_HASH_LIT: { /* CP-49 : paires clé,valeur dans l'ordre */
        size_t count = 0;

        for (c = n->first_child; c != SP_NODE_INVALID;
             c = sp_ast_get(g->ast, c)->next_sibling) {
            if (!cg_expr(g, c)) {
                return false;
            }
            count++;
        }
        return cg_op(g, OP_HASH_LIT, n) && cg_u32(g, (uint32_t)(count / 2));
    }
    case SP_NODE_BLOCK_LIT: {
        /* layout : JMP fin ; body_start: <corps> PUSH_NIL RETURN ;
         * fin: BLOCK_LIT body_start  (pousse la valeur bloc) */
        size_t jmp_pos;
        size_t body_start;
        SpNodeId body = SP_NODE_INVALID;

        for (c = n->first_child; c != SP_NODE_INVALID;
             c = sp_ast_get(g->ast, c)->next_sibling) {
            SpAstNode *cn = cg_node(g, c);

            if (cn == NULL) {
                return false;
            }
            if (cn->kind == SP_NODE_BLOCK) {
                body = c;
            }
        }
        if (body == SP_NODE_INVALID) {
            cg_fail(g, SP_ERR_INTERNAL, n, "bloc sans corps");
            return false;
        }
        if (!cg_jmp(g, OP_JMP, n, &jmp_pos)) {
            return false;
        }
        body_start = cg_pc(g);
        if (!cg_block_keep(g, body)) {
            return false;
        }
        if (!cg_op(g, OP_RETURN, n)) {
            return false;
        }
        cg_patch(g, jmp_pos, cg_pc(g));
        /* CP-43 : enregistre (pc, param_count) pour Array#each en bytecode */
        {
            size_t pc_count = 0;

            for (c = n->first_child; c != SP_NODE_INVALID;
                 c = sp_ast_get(g->ast, c)->next_sibling) {
                SpAstNode *cn = sp_ast_get(g->ast, c);

                if (cn != NULL && cn->kind == SP_NODE_PARAM) {
                    pc_count++;
                }
            }
            if (g->bc->block_count == g->bc->block_cap) {
                size_t ncap = g->bc->block_cap == 0 ? 8 : g->bc->block_cap * 2;
                uint32_t *np = sp_arena_alloc(g->arena, ncap * sizeof(uint32_t));
                uint32_t *nq = sp_arena_alloc(g->arena, ncap * sizeof(uint32_t));
                uint32_t *nr = sp_arena_alloc(g->arena, ncap * sizeof(uint32_t));

                if (np == NULL || nq == NULL || nr == NULL) {
                    cg_fail(g, SP_ERR_OUT_OF_MEMORY, n, "arene (block meta)");
                    return false;
                }
                if (g->bc->block_count > 0) {
                    memcpy(np, g->bc->block_pcs,
                           g->bc->block_count * sizeof(uint32_t));
                    memcpy(nq, g->bc->block_params,
                           g->bc->block_count * sizeof(uint32_t));
                    memcpy(nr, g->bc->block_locals,
                           g->bc->block_count * sizeof(uint32_t));
                }
                g->bc->block_pcs = np;
                g->bc->block_params = nq;
                g->bc->block_locals = nr;
                g->bc->block_cap = ncap;
            }
            g->bc->block_pcs[g->bc->block_count] = (uint32_t)body_start;
            g->bc->block_params[g->bc->block_count] = (uint32_t)pc_count;
            g->bc->block_locals[g->bc->block_count] = (uint32_t)n->ival;
            g->bc->block_count++;
        }
        return cg_op(g, OP_BLOCK_LIT, n) && cg_u32(g, (uint32_t)body_start);
    }
    case SP_NODE_CALL: {
        /* name(args) : récepteur implicite = self */
        size_t argc = 0;
        uint32_t sym;

        if (!cg_sym(g, n, &sym)) {
            return false;
        }
        if (!cg_op(g, OP_PUSH_SELF, n)) {
            return false;
        }
        for (c = n->first_child; c != SP_NODE_INVALID;
             c = sp_ast_get(g->ast, c)->next_sibling) {
            if (!cg_expr(g, c)) {
                return false;
            }
            argc++;
        }
        return cg_op(g, OP_SEND, n) && cg_u32(g, sym) &&
               cg_u32(g, (uint32_t)argc);
    }
    case SP_NODE_METHOD_CALL: {
        size_t argc = 0;
        SpNodeId recv = cg_child(g, n, 0);
        SpAstNode *rn = cg_node(g, recv);

        if (rn == NULL) {
            return false;
        }
        if (rn->kind == SP_NODE_CLASS_REF) {
            /* CP-62 : pseudo-classe native "Graph" (sentinelle -2) :
             * Graph.new / Graph.load compilés comme appels builtin sans
             * récepteur (récepteur nil + OP_SEND, géré dans bcvm). */
            if (rn->ival == -3) {
                /* CP-63 : MasgPack.pack/unpack -> builtin de même nom */
                uint32_t sym;

                if (!cg_sym(g, n, &sym)) {
                    return false;
                }
                if (!cg_op(g, OP_PUSH_NIL, n)) {
                    return false;
                }
                for (c = rn->next_sibling; c != SP_NODE_INVALID;
                     c = sp_ast_get(g->ast, c)->next_sibling) {
                    if (!cg_expr(g, c)) {
                        return false;
                    }
                    argc++;
                }
                return cg_op(g, OP_SEND, n) && cg_u32(g, sym) &&
                       cg_u32(g, (uint32_t)argc);
            }
            if (rn->ival == -4) {
                /* CP-64 : Property.new(path) -> builtin "Property" */
                uint32_t sym;

                if (n->text_len != 3 || memcmp(n->text, "new", 3) != 0) {
                    cg_fail(g, SP_ERR_NAME, n,
                            "methode de classe 'Property' inconnue (new "
                            "seul)");
                    return false;
                }
                if (!sp_intern(&g->prog->names, g->arena, "Property", 8,
                               &sym)) {
                    cg_fail(g, SP_ERR_OUT_OF_MEMORY, n,
                            "arene (codegen sym)");
                    return false;
                }
                if (!cg_op(g, OP_PUSH_NIL, n)) {
                    return false;
                }
                for (c = rn->next_sibling; c != SP_NODE_INVALID;
                     c = sp_ast_get(g->ast, c)->next_sibling) {
                    if (!cg_expr(g, c)) {
                        return false;
                    }
                    argc++;
                }
                return cg_op(g, OP_SEND, n) && cg_u32(g, sym) &&
                       cg_u32(g, (uint32_t)argc);
            }
            if (rn->ival == -5) {
                /* CP-78 : Vector.new(n) -> builtin "Vector" */
                uint32_t sym;

                if (n->text_len != 3 || memcmp(n->text, "new", 3) != 0) {
                    cg_fail(g, SP_ERR_NAME, n,
                            "methode de classe 'Vector' inconnue (new "
                            "seul)");
                    return false;
                }
                if (!sp_intern(&g->prog->names, g->arena, "Vector", 6,
                               &sym)) {
                    cg_fail(g, SP_ERR_OUT_OF_MEMORY, n,
                            "arene (codegen sym)");
                    return false;
                }
                if (!cg_op(g, OP_PUSH_NIL, n)) {
                    return false;
                }
                for (c = rn->next_sibling; c != SP_NODE_INVALID;
                     c = sp_ast_get(g->ast, c)->next_sibling) {
                    if (!cg_expr(g, c)) {
                        return false;
                    }
                    argc++;
                }
                return cg_op(g, OP_SEND, n) && cg_u32(g, sym) &&
                       cg_u32(g, (uint32_t)argc);
            }
            if (rn->ival == -6) {
                /* Bytes.new(length) -> builtin "Bytes" without receiver. */
                uint32_t sym;

                if (n->text_len != 3 || memcmp(n->text, "new", 3) != 0) {
                    cg_fail(g, SP_ERR_NAME, n,
                            "methode de classe 'Bytes' inconnue (new seul)");
                    return false;
                }
                if (!sp_intern(&g->prog->names, g->arena, "Bytes", 5,
                               &sym)) {
                    cg_fail(g, SP_ERR_OUT_OF_MEMORY, n,
                            "arene (codegen sym)");
                    return false;
                }
                if (!cg_op(g, OP_PUSH_NIL, n)) {
                    return false;
                }
                for (c = rn->next_sibling; c != SP_NODE_INVALID;
                     c = sp_ast_get(g->ast, c)->next_sibling) {
                    if (!cg_expr(g, c)) {
                        return false;
                    }
                    argc++;
                }
                return cg_op(g, OP_SEND, n) && cg_u32(g, sym) &&
                       cg_u32(g, (uint32_t)argc);
            }
            if (rn->ival == -2) {
                uint32_t sym;
                /* "new" -> builtin "Graph" ; "load" -> builtin "load" */
                const char *bn = (n->text_len == 3 &&
                                  memcmp(n->text, "new", 3) == 0)
                                     ? "Graph"
                                     : n->text;
                size_t bl = (n->text_len == 3 &&
                             memcmp(n->text, "new", 3) == 0)
                                ? 5
                                : n->text_len;

                if (!sp_intern(&g->prog->names, g->arena, bn, bl, &sym)) {
                    cg_fail(g, SP_ERR_OUT_OF_MEMORY, n,
                            "arene (codegen sym)");
                    return false;
                }
                if (!cg_op(g, OP_PUSH_NIL, n)) {
                    return false;
                }
                for (c = rn->next_sibling; c != SP_NODE_INVALID;
                     c = sp_ast_get(g->ast, c)->next_sibling) {
                    if (!cg_expr(g, c)) {
                        return false;
                    }
                    argc++;
                }
                return cg_op(g, OP_SEND, n) && cg_u32(g, sym) &&
                       cg_u32(g, (uint32_t)argc);
            }
            /* Classe.new(args) */
            if (n->text_len == 3 && memcmp(n->text, "new", 3) == 0 &&
                rn->op == (uint32_t)SP_RSLT_CLASS) {
                for (c = rn->next_sibling; c != SP_NODE_INVALID;
                     c = sp_ast_get(g->ast, c)->next_sibling) {
                    if (!cg_expr(g, c)) {
                        return false;
                    }
                    argc++;
                }
                return cg_op(g, OP_NEW, n) &&
                       cg_u32(g, (uint32_t)rn->ival) &&
                       cg_u32(g, (uint32_t)argc);
            }
            cg_fail(g, SP_ERR_NAME, n, "méthode de classe inconnue (codegen)");
            return false;
        }
        if (!cg_expr(g, recv)) {
            return false;
        }
        for (c = sp_ast_get(g->ast, recv)->next_sibling;
             c != SP_NODE_INVALID;
             c = sp_ast_get(g->ast, c)->next_sibling) {
            if (!cg_expr(g, c)) {
                return false;
            }
            argc++;
        }
        if (n->block != SP_NODE_INVALID) {
            /* bloc attaché (each) : le bloc est compilé en sous-programme
             * et passé comme valeur bloc */
            uint32_t sym;

            if (!cg_sym(g, n, &sym) || !cg_expr(g, n->block)) {
                return false;
            }
            return cg_op(g, OP_SEND_BLOCK, n) &&
                   cg_u32(g, sym) && cg_u32(g, (uint32_t)argc);
        }
        {
            uint32_t sym;

            if (!cg_sym(g, n, &sym)) {
                return false;
            }
            return cg_op(g, OP_SEND, n) && cg_u32(g, sym) &&
                   cg_u32(g, (uint32_t)argc);
        }
    }
    case SP_NODE_CLASS_REF:
        cg_fail(g, SP_ERR_UNSUPPORTED, n,
                "valeur de classe non supportée (utilisez Classe.new)");
        return false;
    default:
        cg_fail(g, SP_ERR_INTERNAL, n, "noeud inattendu (codegen expr)");
        return false;
    }
}

static bool cg_block(Cg *g, SpNodeId block)
{
    SpAstNode *bn = cg_node(g, block);
    SpNodeId c;

    if (bn == NULL) {
        return false;
    }
    for (c = bn->first_child; c != SP_NODE_INVALID;
         c = sp_ast_get(g->ast, c)->next_sibling) {
        if (!cg_stmt(g, c)) {
            return false;
        }
    }
    return true;
}

/* Corps de littéral de bloc : la dernière instruction garde sa valeur
 * (retour implicite du bloc, comme une méthode). */
static bool cg_block_keep(Cg *g, SpNodeId block)
{
    SpAstNode *bn = cg_node(g, block);
    SpNodeId c;
    SpNodeId last = SP_NODE_INVALID;

    if (bn == NULL) {
        return false;
    }
    for (c = bn->first_child; c != SP_NODE_INVALID;
         c = sp_ast_get(g->ast, c)->next_sibling) {
        last = c;
    }
    for (c = bn->first_child; c != SP_NODE_INVALID;
         c = sp_ast_get(g->ast, c)->next_sibling) {
        SpAstNode *cn = sp_ast_get(g->ast, c);

        if (cn == NULL) {
            return false;
        }
        if (c == last && cn->kind == SP_NODE_EXPR_STMT) {
            if (!cg_expr(g, cg_child(g, cn, 0))) {
                return false;
            }
        } else if (!cg_stmt(g, c)) {
            return false;
        }
    }
    if (last == SP_NODE_INVALID ||
        sp_ast_get(g->ast, last)->kind != SP_NODE_EXPR_STMT) {
        if (!cg_op(g, OP_PUSH_NIL, bn)) {
            return false;
        }
    }
    return true;
}

/* A required file with only class/method definitions has no top-level
 * side effects. Its classes are emitted statically by sp_codegen_emit, so a
 * runtime require is unnecessary; this also keeps serialized NBC files
 * independent of the in-memory required-file AST registry. Keep the old
 * runtime path for every other file, including executable top-level code. */
static bool cg_required_file_is_static(const Cg *g, const SpAstNode *path,
                                       size_t depth)
{
    size_t i;

    if (g == NULL || g->prog == NULL || path == NULL ||
        path->kind != SP_NODE_STR_LIT || depth > 32) {
        return false;
    }
    for (i = 0; i < g->prog->required_count; i++) {
        const SpRequiredFile *r = &g->prog->required[i];
        const SpAstNode *pn;
        SpNodeId c;

        if (r->path == NULL || r->path->len != path->text_len ||
            memcmp(r->path->bytes, path->text, path->text_len) != 0) {
            continue;
        }
        if (r->ast == NULL) {
            return false;
        }
        pn = sp_ast_get(r->ast, r->prog);
        if (pn == NULL) {
            return false;
        }
        for (c = pn->first_child; c != SP_NODE_INVALID;) {
            const SpAstNode *cn = sp_ast_get(r->ast, c);
            SpNodeId next;

            if (cn == NULL) {
                return false;
            }
            next = sp_ast_get(r->ast, c)->next_sibling;
            if (cn->kind == SP_NODE_CLASS_DEF ||
                cn->kind == SP_NODE_METHOD_DEF) {
                c = next;
                continue;
            }
            if (cn->kind == SP_NODE_CONTRACT &&
                cn->op == (uint32_t)SP_TOK_KW_REQUIRE) {
                SpNodeId e = sp_ast_child(r->ast, cn, 0);
                const SpAstNode *nested = e != SP_NODE_INVALID
                    ? sp_ast_get(r->ast, e) : NULL;

                if (nested != NULL && nested->kind == SP_NODE_STR_LIT &&
                    cg_required_file_is_static(g, nested, depth + 1)) {
                    c = next;
                    continue;
                }
            }
            return false;
        }
        return true;
    }
    return false;
}

static bool cg_stmt(Cg *g, SpNodeId id)
{
    SpAstNode *n = cg_node(g, id);

    if (n == NULL || !g->ok) {
        return false;
    }
    switch (n->kind) {
    case SP_NODE_BLOCK:
        if (!cg_block(g, id)) {
            return false;
        }
        return true;
    case SP_NODE_IF: {
        SpNodeId cond = cg_child(g, n, 0);
        SpNodeId then_b = cg_child(g, n, 1);
        SpNodeId else_b = cg_child(g, n, 2);
        size_t j_else, j_end = 0;

        if (!cg_expr(g, cond)) {
            return false;
        }
        if (!cg_jmp(g, OP_JMP_IF_FALSE, n, &j_else)) {
            return false;
        }
        if (!cg_block(g, then_b)) {
            return false;
        }
        if (else_b != SP_NODE_INVALID) {
            if (!cg_jmp(g, OP_JMP, n, &j_end)) {
                return false;
            }
            cg_patch(g, j_else, cg_pc(g));
            {
                SpAstNode *en = cg_node(g, else_b);

                if (en == NULL) {
                    return false;
                }
                if (en->kind == SP_NODE_IF) {
                    if (!cg_stmt(g, else_b)) {
                        return false;
                    }
                } else if (!cg_block(g, else_b)) {
                    return false;
                }
            }
            cg_patch(g, j_end, cg_pc(g));
        } else {
            cg_patch(g, j_else, cg_pc(g));
        }
        return true;
    }
    case SP_NODE_WHILE: {
        SpNodeId cond = cg_child(g, n, 0);
        SpNodeId body = cg_child(g, n, 1);
        size_t loop = cg_pc(g);
        size_t j_end;
        size_t saved_bc = g->break_count, saved_nc = g->next_count;
        size_t i;

        if (!cg_expr(g, cond)) {
            return false;
        }
        if (!cg_jmp(g, OP_JMP_IF_FALSE, n, &j_end)) {
            return false;
        }
        if (!cg_block(g, body)) {
            return false;
        }
        {
            size_t j_back;

            if (!cg_jmp(g, OP_JMP, n, &j_back)) {
                return false;
            }
            cg_patch(g, j_back, loop);
            cg_patch(g, j_end, cg_pc(g));
        }
        /* patch break -> fin, next -> début de boucle (seulement les
         * fixups ajoutés par CETTE boucle : les boucles englobantes
         * patcheront les leurs) */
        for (i = saved_bc; i < g->break_count; i++) {
            cg_patch(g, g->break_fix[i], cg_pc(g));
        }
        for (i = saved_nc; i < g->next_count; i++) {
            cg_patch(g, g->next_fix[i], loop);
        }
        g->break_count = saved_bc;
        g->next_count = saved_nc;
        return true;
    }
    case SP_NODE_RETURN:
        if (cg_child(g, n, 0) != SP_NODE_INVALID) {
            if (!cg_expr(g, cg_child(g, n, 0))) {
                return false;
            }
        } else if (!cg_op(g, OP_PUSH_NIL, n)) {
            return false;
        }
        return cg_op(g, OP_RETURN, n);
    case SP_NODE_BREAK: {
        size_t pos;

        if (!cg_jmp(g, OP_BREAK, n, &pos)) {
            return false;
        }
        if (g->break_count == g->break_cap) {
            size_t ncap = g->break_cap == 0 ? 8 : g->break_cap * 2;
            size_t *nb = sp_arena_alloc(g->arena, ncap * sizeof(size_t));

            if (nb == NULL) {
                cg_fail(g, SP_ERR_OUT_OF_MEMORY, n, "arene (break)");
                return false;
            }
            if (g->break_count > 0) {
                memcpy(nb, g->break_fix, g->break_count * sizeof(size_t));
            }
            g->break_fix = nb;
            g->break_cap = ncap;
        }
        g->break_fix[g->break_count++] = pos;
        return true;
    }
    case SP_NODE_NEXT: {
        size_t pos;

        if (!cg_jmp(g, OP_NEXT, n, &pos)) {
            return false;
        }
        if (g->next_count == g->next_cap) {
            size_t ncap = g->next_cap == 0 ? 8 : g->next_cap * 2;
            size_t *nb = sp_arena_alloc(g->arena, ncap * sizeof(size_t));

            if (nb == NULL) {
                cg_fail(g, SP_ERR_OUT_OF_MEMORY, n, "arene (next)");
                return false;
            }
            if (g->next_count > 0) {
                memcpy(nb, g->next_fix, g->next_count * sizeof(size_t));
            }
            g->next_fix = nb;
            g->next_cap = ncap;
        }
        g->next_fix[g->next_count++] = pos;
        return true;
    }
    case SP_NODE_EXPR_STMT:
        if (!cg_expr(g, cg_child(g, n, 0))) {
            return false;
        }
        return cg_op(g, OP_POP, n);
    case SP_NODE_CONTRACT: {
        /* CP-74 : `require "path"` -> appel builtin require(path) */
        SpAstNode *cn = n;
        SpNodeId e = cg_child(g, n, 0);
        SpAstNode *en = e != SP_NODE_INVALID ? cg_node(g, e) : NULL;
        uint32_t sym;

        if (cn == NULL || cn->op != (uint32_t)SP_TOK_KW_REQUIRE ||
            en == NULL || en->kind != SP_NODE_STR_LIT) {
            cg_fail(g, SP_ERR_UNSUPPORTED, n,
                    "clause de contrat hors corps de methode (codegen)");
            return false;
        }
        if (cg_required_file_is_static(g, en, 0)) {
            /* Classes are already emitted statically; preserve require's
             * true result without needing its AST registry at run time. */
            return cg_op(g, OP_PUSH_TRUE, n) && cg_op(g, OP_POP, n);
        }
        if (!cg_op(g, OP_PUSH_NIL, n)) {
            return false;
        }
        if (!cg_expr(g, e)) {
            return false;
        }
        if (!sp_intern(&g->prog->names, g->arena, "require", 7, &sym)) {
            cg_fail(g, SP_ERR_OUT_OF_MEMORY, n, "arene (codegen require)");
            return false;
        }
        return cg_op(g, OP_SEND, n) && cg_u32(g, sym) && cg_u32(g, 1) &&
               cg_op(g, OP_POP, n);
    }
    case SP_NODE_CLASS_DEF:
    case SP_NODE_METHOD_DEF:
        /* gérés au niveau programme / classe, pas ici */
        cg_fail(g, SP_ERR_INTERNAL, n, "définition hors contexte (codegen)");
        return false;
    default:
        cg_fail(g, SP_ERR_INTERNAL, n, "noeud inattendu (codegen stmt)");
        return false;
    }
}

/* CP-74 : émet une classe (OP_DEF_CLASS + méthodes) depuis
 * l'AST rast (fichier principal ou require). */
static bool cg_emit_class(Cg *g, SpAst *rast, SpProgram *prog, SpNodeId c)
{
    SpAstNode *cn = sp_ast_get(rast, c);
        if (cn == NULL) {
        cg_fail(g, SP_ERR_INTERNAL, NULL, "table AST incoherente");
        return false;
    }
    if (cn->kind == SP_NODE_CLASS_DEF) {
            /* OP_DEF_CLASS class_idx super ; les méthodes suivent en
             * sous-programmes sautés */
            int32_t super = -1;
            int32_t class_idx = -1;
            SpNodeId sup = cg_child(g, cn, 0);
            SpNodeId m;
            size_t ci2;

            for (ci2 = 0; ci2 < prog->class_count; ci2++) {
                if (prog->classes[ci2].node == c &&
                    prog->classes[ci2].ast == rast) {
                    class_idx = (int32_t)ci2;
                    break;
                }
            }
            if (class_idx < 0) {
                cg_fail(g, SP_ERR_INTERNAL, cn, "classe non résolue");
                return false;
            }
            if (sup != SP_NODE_INVALID) {
                SpAstNode *sn = cg_node(g, sup);

                if (sn == NULL) {
                    return false;
                }
                if (sn->kind == SP_NODE_CLASS_REF) {
                    if (sn->op != (uint32_t)SP_RSLT_CLASS) {
                        cg_fail(g, SP_ERR_INTERNAL, cn, "parent non résolu");
                        return false;
                    }
                    super = (int32_t)sn->ival;
                }
            }
            if (!cg_op(g, OP_DEF_CLASS, cn) ||
                !cg_u32(g, (uint32_t)class_idx) ||
                !cg_u32(g, (uint32_t)super)) {
                return false;
            }
            for (m = cn->first_child; m != SP_NODE_INVALID;
                 m = sp_ast_get(rast, m)->next_sibling) {
                SpAstNode *mn = sp_ast_get(rast, m);
                const SpMethodInfo *mi = NULL;
                size_t k;

                if (mn == NULL || mn->kind != SP_NODE_METHOD_DEF) {
                    continue; /* invariant de classe : ignoré en bytecode
                                * (voir LIM-047) */
                }
                for (k = 0; k < prog->method_count; k++) {
                    if (prog->methods[k].node == m &&
                        prog->methods[k].ast == rast) {
                        mi = &prog->methods[k];
                        break;
                    }
                }
                if (mi == NULL) {
                    cg_fail(g, SP_ERR_INTERNAL, mn, "méthode non résolue");
                    return false;
                }
                g->cur_method = mi; /* CP-80 : slot_types pour --infer */
                if (g->bc->method_pc_count <= k) {
                    size_t ncap = prog->method_count;
                    uint32_t *np = sp_arena_alloc(g->arena,
                                                  ncap * sizeof(uint32_t));

                    if (np == NULL) {
                        cg_fail(g, SP_ERR_OUT_OF_MEMORY, NULL,
                                "arene (codegen method_pc)");
                        return false;
                    }
                    memset(np, 0xFF, ncap * sizeof(uint32_t));
                    if (g->bc->method_pc_count > 0) {
                        memcpy(np, g->bc->method_pc,
                               g->bc->method_pc_count * sizeof(uint32_t));
                    }
                    g->bc->method_pc = np;
                    g->bc->method_pc_count = ncap;
                }
                {
                    size_t jmp_pos;
                    size_t body_pc;
                    SpNodeId last = SP_NODE_INVALID;

                    if (!cg_jmp(g, OP_JMP, mn, &jmp_pos)) {
                        return false;
                    }
                    body_pc = cg_pc(g);
                    if (!cg_op(g, OP_DEF_METHOD, mn) ||
                        !cg_u32(g, (uint32_t)class_idx) ||
                        !cg_u32(g, mi->name) ||
                        !cg_u32(g, (uint32_t)mi->param_count) ||
                        !cg_u32(g, (uint32_t)mi->local_count) ||
                        !cg_u32(g, (uint32_t)body_pc)) {
                        return false;
                    }
                    /* corps : enfants non PARAM/CONTRACT ; la dernière
                     * instruction garde sa valeur (retour implicite) */
                    {
                        SpNodeId b;

                        for (b = mn->first_child; b != SP_NODE_INVALID;
                             b = sp_ast_get(rast, b)->next_sibling) {
                            SpAstNode *bn = sp_ast_get(rast, b);

                            if (bn == NULL) {
                                return false;
                            }
                            if (bn->kind == SP_NODE_PARAM ||
                                bn->kind == SP_NODE_CONTRACT) {
                                continue;
                            }
                            last = b;
                        }
                        for (b = mn->first_child; b != SP_NODE_INVALID;
                             b = sp_ast_get(rast, b)->next_sibling) {
                            SpAstNode *bn = sp_ast_get(rast, b);

                            if (bn == NULL) {
                                return false;
                            }
                            if (bn->kind == SP_NODE_PARAM ||
                                bn->kind == SP_NODE_CONTRACT) {
                                continue;
                            }
                            if (b == last && bn->kind == SP_NODE_EXPR_STMT) {
                                if (!cg_expr(g, cg_child(g, bn, 0))) {
                                    return false;
                                }
                            } else if (!cg_stmt(g, b)) {
                                return false;
                            }
                        }
                    }
                    if (last == SP_NODE_INVALID ||
                        sp_ast_get(rast, last)->kind != SP_NODE_EXPR_STMT) {
                        if (!cg_op(g, OP_PUSH_NIL, mn)) {
                            return false;
                        }
                    }
                    if (!cg_op(g, OP_RETURN, mn)) {
                        return false;
                    }
                    g->bc->method_pc[k] = (uint32_t)body_pc;
                    cg_patch(g, jmp_pos, cg_pc(g));
                    g->cur_method = NULL;
                }
            }

    }
    return true;
}

bool sp_codegen_emit(SpArena *arena, SpDiag *diag, SpAst *ast,
                     SpNodeId program, SpProgram *prog, SpBytecode *out,
                     bool infer)
{
    Cg g;
    SpAstNode *pn = sp_ast_get(ast, program);
    SpNodeId c;

    memset(out, 0, sizeof(*out));
    memset(&g, 0, sizeof(g));
    if (pn == NULL) {
        sp_diag_set(diag, SP_ERR_INTERNAL, 0, 0, "programme absent");
        return false;
    }
    g.arena = arena;
    g.diag = diag;
    g.ast = ast;
    g.prog = prog;
    g.bc = out;
    g.ok = true;
    g.infer = infer; /* CP-80 */

    for (c = pn->first_child; c != SP_NODE_INVALID;
         c = sp_ast_get(ast, c)->next_sibling) {
        SpAstNode *cn = sp_ast_get(ast, c);

        if (cn == NULL) {
            cg_fail(&g, SP_ERR_INTERNAL, NULL, "table AST incoherente");
            return false;
        }
        if (cn->kind == SP_NODE_CLASS_DEF) {
            if (!cg_emit_class(&g, ast, prog, c)) {
                return false;
            }
        } else {
            if (!cg_stmt(&g, c)) {
                return false;
            }
        }
    }
    /* CP-74 : classes des fichiers require (AST propre, mêmes
     * index dans prog). */
    {
        size_t ri;
        bool ok_emit;
        for (ri = 0; ri < prog->required_count; ri++) {
            SpAst *rast = prog->required[ri].ast;
            const SpAstNode *rpn = rast != NULL
                ? sp_ast_get(rast, prog->required[ri].prog) : NULL;
            SpNodeId rc;
            if (rpn == NULL) {
                continue;
            }
            for (rc = rpn->first_child; rc != SP_NODE_INVALID;
                 rc = sp_ast_get(rast, rc)->next_sibling) {
                SpAstNode *rcn = sp_ast_get(rast, rc);
                if (rcn != NULL && rcn->kind == SP_NODE_CLASS_DEF) {
                    SpAst *saved_ast = g.ast;

                    g.ast = rast; /* cg_emit_class travaille dans rast */
                    ok_emit = cg_emit_class(&g, rast, prog, rc);
                    g.ast = saved_ast;
                    if (!ok_emit) {
                        return false;
                    }
                }
            }
        }
    }
    if (!cg_op(&g, OP_HALT, pn)) {
        return false;
    }
    return g.ok;
}
