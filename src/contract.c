/* contract.c — exécution des contrats de méthode (CP-11).
 *
 * Évaluateur d'expressions de contrat DÉDIÉ (contract_expr), séparé
 * de l'évaluateur général (eval.c) : il n'accepte que la liste blanche
 * posée par le resolver (docs/contracts.md §2) et ne peut donc ni
 * allouer, ni appeler une méthode utilisateur, ni affecter. Toute
 * construction inattendue est un bug interne (SP_ERR_INTERNAL) : le
 * resolver garantit qu'elle ne peut pas apparaître.
 */
#include "contract.h"

#include <stdarg.h>
#include <string.h>

#include "checked.h"
#include "config.h"
#include "value.h"

/* Profondeur maximale de récursion de l'évaluateur de contrat ; même
 * marge que l'évaluateur général (E-025). Le resolver garantit déjà
 * une profondeur d'AST <= SP_MAX_SYNTAX_DEPTH. */
#define SP_CONTRACT_DEPTH_MAX (SP_MAX_SYNTAX_DEPTH + 8)

/* ---------------------------------------------------------------- */
/* Diagnostics (première erreur gagne, même sémantique que eval.c)    */
/* ---------------------------------------------------------------- */

static void fail_at(SpContractCtx *cx, SpErrorCode code, uint32_t line,
                    uint32_t col, const char *fmt, ...)
    __attribute__((format(printf, 5, 6)));

static void fail_at(SpContractCtx *cx, SpErrorCode code, uint32_t line,
                    uint32_t col, const char *fmt, ...)
{
    va_list ap;

    va_start(ap, fmt);
    sp_diag_set_v(cx->diag, code, line, col, fmt, ap);
    va_end(ap);
}

static void fail_node(SpContractCtx *cx, SpErrorCode code,
                      const SpAstNode *n, const char *fmt, ...)
    __attribute__((format(printf, 4, 5)));

static void fail_node(SpContractCtx *cx, SpErrorCode code,
                      const SpAstNode *n, const char *fmt, ...)
{
    va_list ap;
    uint32_t line = n != NULL ? n->line : 0;
    uint32_t col = n != NULL ? n->col : 0;

    va_start(ap, fmt);
    sp_diag_set_v(cx->diag, code, line, col, fmt, ap);
    va_end(ap);
}

/* Nom lisible d'un symbole (jamais NULL). */
static const char *sym_str(SpContractCtx *cx, uint32_t sym)
{
    const char *b = NULL;

    if (!sp_intern_name(&cx->prog->names, sym, &b, NULL) || b == NULL) {
        return "?";
    }
    return b;
}

/* Échec de contrat : diagnostic sur la CLAUSE (position source,
 * docs/contracts.md §1), message citant le label (s'il existe), la
 * méthode et la position de l'appel. */
static void fail_clause(SpContractCtx *cx, SpErrorCode code,
                        const SpAstNode *clause, const char *kind)
{
    char label[32];
    const char *mname;

    label[0] = '\0';
    if (clause->text != NULL && clause->text_len > 0) {
        size_t n = clause->text_len < sizeof(label) - 1
                       ? clause->text_len
                       : sizeof(label) - 1;

        memcpy(label, clause->text, n);
        label[n] = '\0';
    }
    mname = sym_str(cx, cx->method_sym);
    if (label[0] != '\0') {
        fail_at(cx, code, clause->line, clause->col,
                "%s '%s' echouee pour la methode '%s' (appel ligne "
                "%u:%u)", kind, label, mname, cx->call_line,
                cx->call_col);
    } else {
        fail_at(cx, code, clause->line, clause->col,
                "%s echouee pour la methode '%s' (appel ligne %u:%u)",
                kind, mname, cx->call_line, cx->call_col);
    }
}

/* ---------------------------------------------------------------- */
/* Collecte des clauses effectives (héritage)                         */
/* ---------------------------------------------------------------- */

/* Cette classe définit-elle la méthode ? -> noeud METHOD_DEF.
 * CP-74 : *ast_out reçoit l'AST de la méthode (fichier require). */
static SpNodeId method_def_in_class(SpContractCtx *cx, int32_t ci,
                                     SpAst **ast_out)
{
    const SpClassInfo *kl;
    size_t m;

    if (ci < 0 || (size_t)ci >= cx->prog->class_count) {
        return SP_NODE_INVALID;
    }
    kl = &cx->prog->classes[ci];
    for (m = 0; m < kl->method_count; m++) {
        const SpMethodInfo *mi =
            &cx->prog->methods[kl->method_first + m];

        if (mi->name == cx->method_sym) {
            if (ast_out != NULL) {
                *ast_out = mi->ast != NULL ? (SpAst *)mi->ast : cx->ast;
            }
            return mi->node;
        }
    }
    return SP_NODE_INVALID;
}

typedef struct SpClauseSet {
    SpNodeId *clauses;   /* noeuds SP_NODE_CONTRACT, ancêtre -> enfant */
    SpAst **asts;        /* AST propriétaire de chaque clause (require) */
    size_t count;
    size_t *group_ends;  /* borne exclusive de chaque groupe (classe) */
    size_t groups;
} SpClauseSet;

/* group_ends est un tableau de def_count bornes exclusives. */

/* Parcourt la chaîne (récepteur -> racine) et collecte les clauses
 * `require` (post = false) ou `ensure` (post = true) de TOUTES les
 * définitions de la méthode, ordre ancêtre -> enfant, avec une borne
 * de groupe par classe définissante. false : arène saturée. */
static bool collect_clauses(SpContractCtx *cx, bool post, SpClauseSet *out)
{
    size_t chain_len = 0;
    int32_t k;
    size_t i;
    int32_t *defs = NULL;
    size_t def_count = 0;
    size_t def_cap = 0;
    size_t total = 0;
    size_t w = 0;
    SpNodeId *clauses = NULL;
    SpAst **asts = NULL;
    size_t *group_ends = NULL;

    /* passe 1 : compte la chaîne et les classes définissantes */
    for (k = cx->real_class; k >= 0 && (size_t)k < cx->prog->class_count;
         k = cx->prog->classes[k].super) {
        if (chain_len >= cx->prog->class_count) {
            fail_at(cx, SP_ERR_INTERNAL, 0, 0,
                    "chaine de classes cyclique (tables)");
            return false;
        }
        chain_len++;
        if (method_def_in_class(cx, k, NULL) != SP_NODE_INVALID) {
            def_cap++;
        }
    }
    if (def_cap == 0) {
        out->clauses = NULL;
        out->asts = NULL;
        out->count = 0;
        out->group_ends = NULL;
        out->groups = 0;
        return true;
    }
    defs = sp_arena_alloc_array(cx->arena, def_cap, sizeof(int32_t));
    group_ends = sp_arena_alloc_array(cx->arena, def_cap,
                                      sizeof(size_t));
    if (defs == NULL || group_ends == NULL) {
        fail_at(cx, SP_ERR_OUT_OF_MEMORY, 0, 0,
                "budget d'arene epuise (contrats herites)");
        return false;
    }
    /* ancêtre -> enfant : la chaîne est remontée en push, on remplit
     * defs en la parcourant deux fois (comptage puis remplissage) ;
     * pour éviter un tableau intermédiaire, on re-remonte en collectant
     * les indexes puis on inverse sur place. */
    {
        int32_t *chain = sp_arena_alloc_array(cx->arena, chain_len,
                                              sizeof(int32_t));

        if (chain == NULL) {
            fail_at(cx, SP_ERR_OUT_OF_MEMORY, 0, 0,
                    "budget d'arene epuise (chain de classes)");
            return false;
        }
        i = 0;
        /* borne défensive : chain_len a été validé ci-dessus, la
         * condition i < chain_len empêche tout débordement si les
         * tables étaient incohérentes */
        for (k = cx->real_class;
             k >= 0 && (size_t)k < cx->prog->class_count &&
             i < chain_len;
             k = cx->prog->classes[k].super) {
            chain[i++] = k;
        }
        for (i = chain_len; i > 0; i--) {
            if (method_def_in_class(cx, chain[i - 1], NULL) !=
                SP_NODE_INVALID) {
                defs[def_count++] = chain[i - 1];
            }
        }
    }
    /* passe 2 : compte les clauses */
    for (i = 0; i < def_count; i++) {
        SpAst *mast = (SpAst *)cx->ast; /* CP-74 : AST du fichier require */
        SpNodeId method_node = method_def_in_class(cx, defs[i], &mast);
        const SpAstNode *mn = sp_ast_get(mast, method_node);
        SpNodeId c;
        uint32_t want = post ? (uint32_t)SP_TOK_KW_ENSURE
                             : (uint32_t)SP_TOK_KW_REQUIRE;

        if (mn == NULL || mn->kind != SP_NODE_METHOD_DEF) {
            fail_at(cx, SP_ERR_INTERNAL, 0, 0,
                    "definition de methode illisible (resolver)");
            return false;
        }
        for (c = mn->first_child; c != SP_NODE_INVALID; ) {
            const SpAstNode *cn = sp_ast_get(mast, c);

            if (cn == NULL) {
                fail_at(cx, SP_ERR_INTERNAL, 0, 0,
                        "table AST incoherente");
                return false;
            }
            if (cn->kind == SP_NODE_CONTRACT && cn->op == want) {
                total++;
            }
            c = cn->next_sibling;
        }
    }
    if (total > 0) {
        clauses = sp_arena_alloc_array(cx->arena, total,
                                       sizeof(SpNodeId));
        asts = sp_arena_alloc_array(cx->arena, total, sizeof(SpAst *));
        if (clauses == NULL || asts == NULL) {
            fail_at(cx, SP_ERR_OUT_OF_MEMORY, 0, 0,
                    "budget d'arene epuise (contrats herites)");
            return false;
        }
    }
    /* passe 3 : copie et bornes de groupes. `total` (passe 2) majore
     * strictement w : si total == 0, clauses reste NULL et la boucle
     * n'écrit jamais (garde explicite, pas implicite). */
    for (i = 0; i < def_count && total > 0; i++) {
        SpAst *mast = (SpAst *)cx->ast; /* CP-74 */
        SpNodeId method_node = method_def_in_class(cx, defs[i], &mast);
        const SpAstNode *mn = sp_ast_get(mast, method_node);
        SpNodeId c;
        uint32_t want = post ? (uint32_t)SP_TOK_KW_ENSURE
                             : (uint32_t)SP_TOK_KW_REQUIRE;

        if (mn == NULL) {
            fail_at(cx, SP_ERR_INTERNAL, 0, 0,
                    "definition de methode illisible (resolver)");
            return false;
        }
        for (c = mn->first_child; c != SP_NODE_INVALID; ) {
            const SpAstNode *cn = sp_ast_get(mast, c);

            if (cn == NULL) {
                fail_at(cx, SP_ERR_INTERNAL, 0, 0,
                        "table AST incoherente");
                return false;
            }
            if (cn->kind == SP_NODE_CONTRACT && cn->op == want) {
                clauses[w] = c;
                asts[w] = mast;
                w++;
            }
            c = cn->next_sibling;
        }
        group_ends[i] = w;
    }
    out->clauses = clauses;
    out->asts = asts;
    out->count = total;
    out->group_ends = group_ends;
    out->groups = def_count;
    return true;
}

/* ---------------------------------------------------------------- */
/* contract_expr — évaluateur dédié (liste blanche, sans allocation)  */
/* ---------------------------------------------------------------- */

static bool contract_expr(SpContractCtx *cx, const SpAstNode *n,
                          size_t depth, SpValue *out);

/* Littéral chaîne SANS allocation : SpString STABLE préparé une fois
 * par programme (sp_contract_prepare), indexé par n->ival ; ses octets
 * pointent sur le texte de l'AST. Aucune structure transitoire sur la
 * pile : une valeur peut survivre à l'appel (capture old) et être lue
 * par les postconditions (revue CP-11). */
static bool contract_string(SpContractCtx *cx, const SpAstNode *n,
                            SpValue *out)
{
    size_t idx = (size_t)n->ival;

    if (cx->lit_strings == NULL || idx >= cx->lit_count) {
        fail_node(cx, SP_ERR_INTERNAL, n,
                  "litteral de contrat non prepare (interne)");
        return false;
    }
    *out = sp_value_string(&cx->lit_strings[idx]);
    return true;
}

static bool contract_arith(SpContractCtx *cx, const SpAstNode *n,
                           uint32_t op, int64_t a, int64_t b,
                           SpValue *out)
{
    SpArithStatus st;
    int64_t r = 0;

    switch (op) {
    case SP_TOK_PLUS:
        st = sp_checked_add_i64(a, b, &r);
        break;
    case SP_TOK_MINUS:
        st = sp_checked_sub_i64(a, b, &r);
        break;
    case SP_TOK_STAR:
        st = sp_checked_mul_i64(a, b, &r);
        break;
    case SP_TOK_SLASH:
        st = sp_checked_div_i64(a, b, &r);
        break;
    case SP_TOK_PERCENT:
        st = sp_checked_mod_i64(a, b, &r);
        break;
    default:
        fail_node(cx, SP_ERR_INTERNAL, n, "operateur de contrat inconnu");
        return false;
    }
    if (st == SP_ARITH_DIV_ZERO) {
        fail_node(cx, SP_ERR_DIVIDE_BY_ZERO, n,
                  "division ou modulo par zero");
        return false;
    }
    if (st != SP_ARITH_OK) {
        fail_node(cx, SP_ERR_INTEGER_OVERFLOW, n,
                  "debordement arithmetique (int64)");
        return false;
    }
    *out = sp_value_int(r);
    return true;
}

static bool contract_binary(SpContractCtx *cx, const SpAstNode *n,
                            size_t depth, SpValue *out)
{
    SpNodeId lhs_id = sp_ast_child(cx->ast, n, 0);
    SpNodeId rhs_id = sp_ast_child(cx->ast, n, 1);
    const SpAstNode *lhs_n;
    const SpAstNode *rhs_n;
    SpValue lhs, rhs;
    bool eq;

    if (lhs_id == SP_NODE_INVALID || rhs_id == SP_NODE_INVALID) {
        fail_node(cx, SP_ERR_INTERNAL, n, "operande binaire absent");
        return false;
    }
    /* && / || : court-circuit, valeur = opérande (Ruby) */
    if (n->op == (uint32_t)SP_TOK_AND_AND) {
        if (!contract_expr(cx, sp_ast_get(cx->ast, lhs_id), depth + 1,
                           &lhs)) {
            return false;
        }
        if (!sp_value_truthy(lhs)) {
            *out = lhs;
            return true;
        }
        return contract_expr(cx, sp_ast_get(cx->ast, rhs_id), depth + 1,
                             out);
    }
    if (n->op == (uint32_t)SP_TOK_OR_OR) {
        if (!contract_expr(cx, sp_ast_get(cx->ast, lhs_id), depth + 1,
                           &lhs)) {
            return false;
        }
        if (sp_value_truthy(lhs)) {
            *out = lhs;
            return true;
        }
        return contract_expr(cx, sp_ast_get(cx->ast, rhs_id), depth + 1,
                             out);
    }
    lhs_n = sp_ast_get(cx->ast, lhs_id);
    rhs_n = sp_ast_get(cx->ast, rhs_id);
    if (lhs_n == NULL || rhs_n == NULL) {
        fail_node(cx, SP_ERR_INTERNAL, n, "table AST incoherente");
        return false;
    }
    if (!contract_expr(cx, lhs_n, depth + 1, &lhs) ||
        !contract_expr(cx, rhs_n, depth + 1, &rhs)) {
        return false;
    }
    switch (n->op) {
    case SP_TOK_EQ:
        eq = sp_value_equal(lhs, rhs);
        *out = sp_value_bool(eq);
        return true;
    case SP_TOK_NEQ:
        eq = sp_value_equal(lhs, rhs);
        *out = sp_value_bool(!eq);
        return true;
    case SP_TOK_LT:
    case SP_TOK_LE:
    case SP_TOK_GT:
    case SP_TOK_GE:
        if (lhs.tag != SP_VAL_INT || rhs.tag != SP_VAL_INT) {
            fail_node(cx, SP_ERR_UNSUPPORTED, n,
                      "comparaison d'ordre supportee pour les entiers "
                      "uniquement (MVP)");
            return false;
        }
        switch (n->op) {
        case SP_TOK_LT:
            *out = sp_value_bool(lhs.as.integer < rhs.as.integer);
            break;
        case SP_TOK_LE:
            *out = sp_value_bool(lhs.as.integer <= rhs.as.integer);
            break;
        case SP_TOK_GT:
            *out = sp_value_bool(lhs.as.integer > rhs.as.integer);
            break;
        default:
            *out = sp_value_bool(lhs.as.integer >= rhs.as.integer);
            break;
        }
        return true;
    case SP_TOK_PLUS:
        /* String#+ alloue : un contrat ne peut pas échouer par OOM,
         * donc refus explicite (docs/contracts.md §2) */
        if (lhs.tag == SP_VAL_STRING || rhs.tag == SP_VAL_STRING) {
            fail_node(cx, SP_ERR_UNSUPPORTED, n,
                      "String#+ interdit dans un contrat (allocation)");
            return false;
        }
        if (lhs.tag != SP_VAL_INT || rhs.tag != SP_VAL_INT) {
            fail_node(cx, SP_ERR_TYPE, n,
                      "entier attendu pour cette operation");
            return false;
        }
        return contract_arith(cx, n, n->op, lhs.as.integer,
                              rhs.as.integer, out);
    case SP_TOK_MINUS:
    case SP_TOK_STAR:
    case SP_TOK_SLASH:
    case SP_TOK_PERCENT:
        if (lhs.tag != SP_VAL_INT || rhs.tag != SP_VAL_INT) {
            fail_node(cx, SP_ERR_TYPE, n,
                      "entier attendu pour cette operation");
            return false;
        }
        return contract_arith(cx, n, n->op, lhs.as.integer,
                              rhs.as.integer, out);
    default:
        fail_node(cx, SP_ERR_INTERNAL, n,
                  "operateur binaire interdit dans un contrat");
        return false;
    }
}

/* Expression de contrat : liste blanche exacte (le resolver garantit
 * que seul cet ensemble peut apparaître) ; toute autre construction
 * est un bug interne. Ne fait JAMAIS d'allocation ni d'effet de bord. */
static bool contract_expr(SpContractCtx *cx, const SpAstNode *n,
                          size_t depth, SpValue *out)
{
    if (n == NULL) {
        fail_at(cx, SP_ERR_INTERNAL, 0, 0, "table AST incoherente");
        return false;
    }
    if (depth > SP_CONTRACT_DEPTH_MAX) {
        fail_node(cx, SP_ERR_LIMIT, n,
                  "profondeur d'evaluation depassee (limite %zu)",
                  SP_CONTRACT_DEPTH_MAX);
        return false;
    }
    switch (n->kind) {
    case SP_NODE_INT_LIT:
        if (n->flags & SP_NODEFLAG_PEND) {
            fail_node(cx, SP_ERR_INTEGER_OVERFLOW, n,
                      "magnitude 2^63 sans moins unaire (interne)");
            return false;
        }
        *out = sp_value_int(n->ival);
        return true;
    case SP_NODE_DEC_LIT: /* CP-48 */
        *out = sp_value_decimal(n->ival);
        return true;
    case SP_NODE_FLOAT_LIT: /* CP-60 */
        *out = sp_value_float(n->fval);
        return true;
    case SP_NODE_STR_LIT:
        return contract_string(cx, n, out);
    case SP_NODE_NIL_LIT:
        *out = sp_value_nil();
        return true;
    case SP_NODE_TRUE_LIT:
        *out = sp_value_bool(true);
        return true;
    case SP_NODE_FALSE_LIT:
        *out = sp_value_bool(false);
        return true;
    case SP_NODE_SELF:
        *out = sp_value_object(cx->self);
        return true;
    case SP_NODE_RESULT:
        /* resolver : `result` uniquement en clause ensure de méthode */
        *out = cx->result;
        return true;
    case SP_NODE_OLD: {
        size_t idx;

        if (cx->old_cache == NULL) {
            fail_node(cx, SP_ERR_INTERNAL, n,
                      "capture old sans cache (interne)");
            return false;
        }
        idx = (size_t)n->ival; /* index posé par capture_old_expr */
        if (idx >= cx->old_count) {
            fail_node(cx, SP_ERR_INTERNAL, n,
                      "index de capture old invalide");
            return false;
        }
        *out = cx->old_cache[idx];
        return true;
    }
    case SP_NODE_IVAR_REF: {
        SpValue v;

        if (!sp_object_get_ivar(cx->self, (uint32_t)n->ival, &v)) {
            fail_node(cx, SP_ERR_INTERNAL, n, "lecture d'ivar echouee");
            return false;
        }
        *out = v;
        return true;
    }
    case SP_NODE_NAME:
        if (n->op != (uint32_t)SP_RSLT_PARAM) {
            /* resolver : aucune locale, aucun appel nu dans un contrat */
            fail_node(cx, SP_ERR_INTERNAL, n,
                      "identifiant non parametre dans un contrat");
            return false;
        }
        if (!sp_frame_get(cx->frame, (size_t)n->ival, out)) {
            fail_node(cx, SP_ERR_INTERNAL, n,
                      "slot de parametre invalide");
            return false;
        }
        return true;
    case SP_NODE_UNARY: {
        SpNodeId c = sp_ast_child(cx->ast, n, 0);
        const SpAstNode *cn;
        SpValue v;

        if (c == SP_NODE_INVALID) {
            fail_node(cx, SP_ERR_INTERNAL, n, "operande unaire absent");
            return false;
        }
        cn = sp_ast_get(cx->ast, c);
        if (cn == NULL) {
            fail_node(cx, SP_ERR_INTERNAL, n, "table AST incoherente");
            return false;
        }
        if (!contract_expr(cx, cn, depth + 1, &v)) {
            return false;
        }
        if (n->op == (uint32_t)SP_TOK_BANG) {
            *out = sp_value_bool(!sp_value_truthy(v));
            return true;
        }
        if (v.tag != SP_VAL_INT) {
            fail_node(cx, SP_ERR_TYPE, n,
                      "entier attendu pour cette operation");
            return false;
        }
        return contract_arith(cx, n, (uint32_t)SP_TOK_MINUS, 0,
                              v.as.integer, out);
    }
    case SP_NODE_BINARY:
        return contract_binary(cx, n, depth, out);
    case SP_NODE_METHOD_CALL: {
        /* whitelist : recv.length / recv.size, zéro argument */
        SpNodeId recv_id = sp_ast_child(cx->ast, n, 0);
        const SpAstNode *recv;
        SpValue v;

        if (recv_id == SP_NODE_INVALID) {
            fail_node(cx, SP_ERR_INTERNAL, n, "recepteur absent");
            return false;
        }
        recv = sp_ast_get(cx->ast, recv_id);
        if (recv == NULL) {
            fail_node(cx, SP_ERR_INTERNAL, n, "table AST incoherente");
            return false;
        }
        if (!contract_expr(cx, recv, depth + 1, &v)) {
            return false;
        }
        if (v.tag == SP_VAL_STRING) {
            *out = sp_value_int((int64_t)v.as.string->len);
            return true;
        }
        if (v.tag == SP_VAL_ARRAY) {
            *out = sp_value_int((int64_t)v.as.array->len);
            return true;
        }
        fail_node(cx, SP_ERR_TYPE, n,
                  "length/size attend une chaine ou un tableau");
        return false;
    }
    default:
        fail_node(cx, SP_ERR_INTERNAL, n,
                  "construction interdite dans un contrat (%s)",
                  sp_node_kind_name(n->kind));
        return false;
    }
}

/* La clause évalue-t-elle à vrai (vérité Ruby) ? false : échec OU
 * erreur (le diagnostic distingue). */
static bool clause_holds(SpContractCtx *cx, SpAst *ast,
                         SpNodeId clause_id, bool *holds)
{
    SpAst *saved = cx->ast;
    const SpAstNode *clause;
    SpNodeId expr;
    SpValue v;
    bool ok = false;

    if (ast == NULL) {
        ast = saved;
    }
    cx->ast = ast;
    clause = sp_ast_get(cx->ast, clause_id);
    if (clause == NULL || clause->kind != SP_NODE_CONTRACT) {
        fail_at(cx, SP_ERR_INTERNAL, 0, 0, "clause illisible (interne)");
        goto done;
    }
    expr = sp_ast_child(cx->ast, clause, 0);
    if (expr == SP_NODE_INVALID) {
        fail_node(cx, SP_ERR_INTERNAL, clause,
                  "clause de contrat sans expression");
        goto done;
    }
    if (!contract_expr(cx, sp_ast_get(cx->ast, expr), 1, &v)) {
        goto done; /* erreur : propage avec son propre code */
    }
    *holds = sp_value_truthy(v);
    ok = true;

done:
    cx->ast = saved;
    return ok;
}

/* ---------------------------------------------------------------- */
/* Captures old : comptage puis évaluation avide                      */
/* ---------------------------------------------------------------- */

static bool count_old_expr(SpContractCtx *cx, SpNodeId e, size_t *total);

/* Compte récursivement les OLD d'un sous-arbre (profondeur bornée par
 * le resolver ; les OLD imbriqués sont exclus par le resolver, donc
 * pas de double comptage). */
static bool count_old_expr(SpContractCtx *cx, SpNodeId e, size_t *total)
{
    const SpAstNode *n;
    SpNodeId c;

    if (e == SP_NODE_INVALID) {
        return true;
    }
    n = sp_ast_get(cx->ast, e);
    if (n == NULL) {
        fail_at(cx, SP_ERR_INTERNAL, 0, 0, "table AST incoherente");
        return false;
    }
    if (n->kind == SP_NODE_OLD) {
        (*total)++;
        /* resolver : pas d'old imbriqué ni de result dans une capture */
        return count_old_expr(cx, sp_ast_child(cx->ast, n, 0), total);
    }
    for (c = n->first_child; c != SP_NODE_INVALID; ) {
        const SpAstNode *cn = sp_ast_get(cx->ast, c);

        if (cn == NULL) {
            fail_at(cx, SP_ERR_INTERNAL, 0, 0,
                    "table AST incoherente");
            return false;
        }
        if (!count_old_expr(cx, c, total)) {
            return false;
        }
        c = cn->next_sibling;
    }
    return true;
}

/* Pose les index et évalue avidement chaque OLD d'une clause (ordre
 * source) ; chaque occurrence exactement une fois : l'index est posé
 * dans le noeud (ival, libre pour SP_RSLT_OLD) puis l'expression
 * enfant est évaluée. */
static bool capture_old_expr(SpContractCtx *cx, SpAstNode *n,
                             size_t *idx)
{
    SpNodeId c;

    if (n == NULL) {
        fail_at(cx, SP_ERR_INTERNAL, 0, 0, "table AST incoherente");
        return false;
    }
    if (n->kind == SP_NODE_OLD) {
        SpNodeId arg_id = sp_ast_child(cx->ast, n, 0);
        const SpAstNode *arg;
        SpValue v;
        size_t i = (*idx)++;

        n->ival = (int64_t)i; /* index stable pour les postconditions */
        if (arg_id == SP_NODE_INVALID) {
            fail_node(cx, SP_ERR_INTERNAL, n, "old sans expression");
            return false;
        }
        arg = sp_ast_get(cx->ast, arg_id);
        if (!contract_expr(cx, arg, 1, &v)) {
            return false; /* première erreur de capture arrête tout */
        }
        cx->old_cache[i] = v;
        return true;
    }
    for (c = n->first_child; c != SP_NODE_INVALID; ) {
        SpAstNode *cn = sp_ast_get(cx->ast, c);

        if (cn == NULL) {
            fail_at(cx, SP_ERR_INTERNAL, 0, 0,
                    "table AST incoherente");
            return false;
        }
        if (!capture_old_expr(cx, cn, idx)) {
            return false;
        }
        c = cn->next_sibling;
    }
    return true;
}

static bool count_old_clause(SpContractCtx *cx, SpAst *ast,
                             SpNodeId clause_id, size_t *total)
{
    SpAst *saved = cx->ast;
    SpAstNode *clause;
    SpNodeId expr;
    bool ok = false;

    if (ast == NULL) {
        ast = saved;
    }
    cx->ast = ast;
    clause = sp_ast_get(cx->ast, clause_id);
    if (clause == NULL || clause->kind != SP_NODE_CONTRACT) {
        fail_at(cx, SP_ERR_INTERNAL, 0, 0, "clause illisible (interne)");
        goto done;
    }
    expr = sp_ast_child(cx->ast, clause, 0);
    if (expr == SP_NODE_INVALID) {
        fail_node(cx, SP_ERR_INTERNAL, clause,
                  "clause de contrat sans expression");
        goto done;
    }
    ok = count_old_expr(cx, expr, total);

done:
    cx->ast = saved;
    return ok;
}

static bool capture_old_clause(SpContractCtx *cx, SpAst *ast,
                               SpNodeId clause_id, size_t *idx)
{
    SpAst *saved = cx->ast;
    SpAstNode *clause;
    bool ok = false;

    if (ast == NULL) {
        ast = saved;
    }
    cx->ast = ast;
    clause = sp_ast_get(cx->ast, clause_id);
    if (clause == NULL || clause->kind != SP_NODE_CONTRACT) {
        fail_at(cx, SP_ERR_INTERNAL, 0, 0, "clause illisible (interne)");
        goto done;
    }
    ok = capture_old_expr(cx, clause, idx);

done:
    cx->ast = saved;
    return ok;
}

bool sp_contract_capture_old(SpContractCtx *cx)
{
    SpClauseSet set;
    size_t total = 0;
    size_t idx = 0;
    size_t i;

    if (!collect_clauses(cx, true, &set)) {
        return false;
    }
    if (set.count == 0) {
        cx->old_count = 0;
        cx->old_cache = NULL;
        return true;
    }
    for (i = 0; i < set.count; i++) {
        SpAst *ast = set.asts != NULL ? set.asts[i] : cx->ast;

        if (!count_old_clause(cx, ast, set.clauses[i], &total)) {
            return false;
        }
    }
    if (total == 0) {
        cx->old_count = 0;
        cx->old_cache = NULL;
        return true;
    }
    cx->old_cache = sp_arena_alloc_array(cx->arena, total,
                                         sizeof(SpValue));
    if (cx->old_cache == NULL) {
        fail_at(cx, SP_ERR_OUT_OF_MEMORY, 0, 0,
                "budget d'arene epuise (captures old)");
        return false;
    }
    cx->old_count = total;
    for (i = 0; i < set.count; i++) {
        SpAst *ast = set.asts != NULL ? set.asts[i] : cx->ast;

        if (!capture_old_clause(cx, ast, set.clauses[i], &idx)) {
            return false;
        }
    }
    if (idx != total) {
        fail_at(cx, SP_ERR_INTERNAL, 0, 0,
                "comptage de captures old incoherent");
        return false;
    }
    return true;
}

/* ---------------------------------------------------------------- */
/* Préparation des littéraux chaîne (une fois par programme)          */
/* ---------------------------------------------------------------- */

static bool count_lit_expr(SpContractCtx *cx, SpNodeId e,
                           size_t *total, size_t depth);

static bool count_lit_expr(SpContractCtx *cx, SpNodeId e,
                           size_t *total, size_t depth)
{
    SpAstNode *n;
    SpNodeId c;

    if (e == SP_NODE_INVALID) {
        return true;
    }
    if (depth > SP_CONTRACT_DEPTH_MAX) {
        return true; /* le resolver a déjà borné la profondeur */
    }
    n = sp_ast_get(cx->ast, e);
    if (n == NULL) {
        fail_at(cx, SP_ERR_INTERNAL, 0, 0, "table AST incoherente");
        return false;
    }
    if (n->kind == SP_NODE_STR_LIT) {
        (*total)++;
        return true;
    }
    for (c = n->first_child; c != SP_NODE_INVALID; ) {
        SpAstNode *cn = sp_ast_get(cx->ast, c);

        if (cn == NULL) {
            fail_at(cx, SP_ERR_INTERNAL, 0, 0, "table AST incoherente");
            return false;
        }
        if (!count_lit_expr(cx, c, total, depth + 1)) {
            return false;
        }
        c = cn->next_sibling;
    }
    return true;
}

static bool fill_lit_expr(SpContractCtx *cx, SpNodeId e, size_t *idx,
                          size_t depth)
{
    SpAstNode *n;
    SpNodeId c;

    if (e == SP_NODE_INVALID) {
        return true;
    }
    if (depth > SP_CONTRACT_DEPTH_MAX) {
        return true;
    }
    n = sp_ast_get(cx->ast, e);
    if (n == NULL) {
        fail_at(cx, SP_ERR_INTERNAL, 0, 0, "table AST incoherente");
        return false;
    }
    if (n->kind == SP_NODE_STR_LIT) {
        size_t i = (*idx)++;
        SpString *slot;

        n->ival = (int64_t)i; /* index stable, aucun autre usage */
        slot = &cx->lit_strings[i];
        slot->bytes = (char *)(n->text != NULL ? n->text : "");
        slot->len = n->text_len;
        slot->capacity = n->text_len;
        return true;
    }
    for (c = n->first_child; c != SP_NODE_INVALID; ) {
        SpAstNode *cn = sp_ast_get(cx->ast, c);

        if (cn == NULL) {
            fail_at(cx, SP_ERR_INTERNAL, 0, 0, "table AST incoherente");
            return false;
        }
        if (!fill_lit_expr(cx, c, idx, depth + 1)) {
            return false;
        }
        c = cn->next_sibling;
    }
    return true;
}

bool sp_contract_prepare(SpArena *arena, SpDiag *diag, SpAst *ast,
                         const SpProgram *prog, SpString **out,
                         size_t *out_count)
{
    SpContractCtx cx;
    size_t total = 0;
    size_t idx = 0;
    size_t m;
    size_t j;
    SpString *table = NULL;

    *out = NULL;
    *out_count = 0;
    if (arena == NULL || diag == NULL || ast == NULL || prog == NULL) {
        return false;
    }
    memset(&cx, 0, sizeof(cx));
    cx.arena = arena;
    cx.diag = diag;
    cx.ast = ast;
    cx.prog = prog;
    /* compte les littéraux des clauses require/ensure de toutes les
     * méthodes, puis des invariants de classe (CP-12) : les seuls
     * endroits où un STR_LIT de contrat existe */
    for (m = 0; m < prog->class_count; m++) {
        const SpClassInfo *ci = &prog->classes[m];

        cx.ast = ci->ast != NULL ? (SpAst *)ci->ast : ast;
        for (j = 0; j < ci->invariant_count; j++) {
            SpNodeId inv = prog->invariants[ci->invariant_first + j];
            SpNodeId e = sp_ast_child(cx.ast, sp_ast_get(cx.ast, inv), 0);

            if (!count_lit_expr(&cx, e, &total, 0)) {
                return false;
            }
        }
    }
    for (m = 0; m < prog->method_count; m++) {
        SpAst *mast = prog->methods[m].ast != NULL
                            ? (SpAst *)prog->methods[m].ast : ast;
        const SpAstNode *mn;
        SpNodeId c;

        cx.ast = mast;
        mn = sp_ast_get(mast, prog->methods[m].node);
        if (mn == NULL) {
            fail_at(&cx, SP_ERR_INTERNAL, 0, 0,
                    "definition de methode illisible (resolver)");
            return false;
        }
        for (c = mn->first_child; c != SP_NODE_INVALID; ) {
            const SpAstNode *cn = sp_ast_get(mast, c);

            if (cn == NULL) {
                fail_at(&cx, SP_ERR_INTERNAL, 0, 0,
                        "table AST incoherente");
                return false;
            }
            if (cn->kind == SP_NODE_CONTRACT) {
                SpNodeId e = sp_ast_child(mast, cn, 0);

                if (!count_lit_expr(&cx, e, &total, 0)) {
                    return false;
                }
            }
            c = cn->next_sibling;
        }
    }
    if (total == 0) {
        return true;
    }
    table = sp_arena_alloc_array(arena, total, sizeof(SpString));
    if (table == NULL) {
        fail_at(&cx, SP_ERR_OUT_OF_MEMORY, 0, 0,
                "budget d'arene epuise (litteraux de contrat)");
        return false;
    }
    cx.lit_strings = table;
    cx.lit_count = total;
    for (m = 0; m < prog->class_count; m++) {
        const SpClassInfo *ci = &prog->classes[m];

        cx.ast = ci->ast != NULL ? (SpAst *)ci->ast : ast;
        for (j = 0; j < ci->invariant_count; j++) {
            SpNodeId inv = prog->invariants[ci->invariant_first + j];
            SpNodeId e = sp_ast_child(cx.ast, sp_ast_get(cx.ast, inv), 0);

            if (!fill_lit_expr(&cx, e, &idx, 0)) {
                return false;
            }
        }
    }
    for (m = 0; m < prog->method_count; m++) {
        SpAst *mast = prog->methods[m].ast != NULL
                            ? (SpAst *)prog->methods[m].ast : ast;
        const SpAstNode *mn;
        SpNodeId c;

        cx.ast = mast;
        mn = sp_ast_get(mast, prog->methods[m].node);
        if (mn == NULL) {
            fail_at(&cx, SP_ERR_INTERNAL, 0, 0,
                    "definition de methode illisible (resolver)");
            return false;
        }
        for (c = mn->first_child; c != SP_NODE_INVALID; ) {
            const SpAstNode *cn = sp_ast_get(mast, c);

            if (cn == NULL) {
                fail_at(&cx, SP_ERR_INTERNAL, 0, 0,
                        "table AST incoherente");
                return false;
            }
            if (cn->kind == SP_NODE_CONTRACT) {
                SpNodeId e = sp_ast_child(mast, cn, 0);

                if (!fill_lit_expr(&cx, e, &idx, 0)) {
                    return false;
                }
            }
            c = cn->next_sibling;
        }
    }
    *out = table;
    *out_count = total;
    return true;
}

/* ---------------------------------------------------------------- */
/* Préconditions / postconditions                                     */
/* ---------------------------------------------------------------- */

bool sp_contract_check_pre(SpContractCtx *cx)
{
    SpClauseSet set;
    size_t g;
    size_t start = 0;

    if (!collect_clauses(cx, false, &set)) {
        return false;
    }
    if (set.groups == 0 || set.count == 0) {
        return true; /* aucune précondition effective */
    }
    /* OR entre groupes (parent -> enfant), AND interne : le premier
     * groupe entièrement vrai gagne ; une erreur propage telle quelle.
     * Un groupe VIDE (classe qui redéfinit la méthode sans `require`)
     * n'est ni vrai ni faux : il ne doit pas court-circuiter l'OR, sinon
     * les préconditions héritées seraient ignorées (revue CP-11). */
    for (g = 0; g < set.groups; g++) {
        bool group_true = true;
        size_t i;

        if (start == set.group_ends[g]) {
            continue; /* groupe vide : aucune clause à évaluer */
        }
        for (i = start; i < set.group_ends[g]; i++) {
            bool holds = false;

            if (!clause_holds(cx, set.asts != NULL ? set.asts[i] : cx->ast,
                             set.clauses[i], &holds)) {
                return false;
            }
            if (!holds) {
                group_true = false;
                break;
            }
        }
        if (group_true) {
            return true; /* les groupes suivants ne sont pas évalués */
        }
        start = set.group_ends[g];
    }
    /* aucune clause vraie : signaler la première clause du premier
     * groupe porteur (position la plus ancienne) */
    fail_clause(cx, SP_ERR_PRECONDITION,
                sp_ast_get(set.asts != NULL ? set.asts[0] : cx->ast,
                           set.clauses[0]), "precondition");
    return false;
}

bool sp_contract_check_post(SpContractCtx *cx)
{
    SpClauseSet set;
    size_t i;

    if (!collect_clauses(cx, true, &set)) {
        return false;
    }
    /* AND entre groupes (parent -> enfant) et interne : premier faux
     * arrête ; une erreur propage telle quelle. */
    for (i = 0; i < set.count; i++) {
        bool holds = false;

        if (!clause_holds(cx, set.asts != NULL ? set.asts[i] : cx->ast,
                             set.clauses[i], &holds)) {
            return false;
        }
        if (!holds) {
            fail_clause(cx, SP_ERR_POSTCONDITION,
                        sp_ast_get(set.asts != NULL ? set.asts[i] : cx->ast,
                           set.clauses[i]),
                        "postcondition");
            return false;
        }
    }
    return true;
}

/* ---------------------------------------------------------------- */
/* Invariants de classe (CP-12)                                       */
/* ---------------------------------------------------------------- */

/* Échec d'invariant : diagnostic sur la CLAUSE, message citant le
 * label (s'il existe), la classe propriétaire et la position de
 * l'appel. */
static void fail_invariant(SpContractCtx *cx, const SpAstNode *clause,
                           int32_t ci)
{
    char label[32];
    const char *cname;

    label[0] = '\0';
    if (clause->text != NULL && clause->text_len > 0) {
        size_t n = clause->text_len < sizeof(label) - 1
                       ? clause->text_len
                       : sizeof(label) - 1;

        memcpy(label, clause->text, n);
        label[n] = '\0';
    }
    cname = ci >= 0 && (size_t)ci < cx->prog->class_count
                ? sym_str(cx, cx->prog->classes[ci].name)
                : "?";
    if (label[0] != '\0') {
        fail_at(cx, SP_ERR_INVARIANT, clause->line, clause->col,
                "invariant '%s' echouee pour la classe '%s' (appel "
                "ligne %u:%u)", label, cname, cx->call_line,
                cx->call_col);
    } else {
        fail_at(cx, SP_ERR_INVARIANT, clause->line, clause->col,
                "invariant echouee pour la classe '%s' (appel ligne "
                "%u:%u)", cname, cx->call_line, cx->call_col);
    }
}

bool sp_contract_check_invariant(SpContractCtx *cx)
{
    int32_t k;
    size_t chain_len = 0;
    size_t j;
    SpNodeId *chain;

    if (cx->real_class < 0 ||
        (size_t)cx->real_class >= cx->prog->class_count) {
        fail_at(cx, SP_ERR_INTERNAL, 0, 0,
                "classe du recepteur invalide (invariants)");
        return false;
    }
    /* rapide : aucune classe de la chaîne ne porte d'invariant */
    for (k = cx->real_class;
         k >= 0 && (size_t)k < cx->prog->class_count &&
         chain_len <= cx->prog->class_count;
         k = cx->prog->classes[k].super) {
        if (cx->prog->classes[k].invariant_count > 0) {
            break;
        }
        chain_len++;
    }
    if (k < 0 || (size_t)k >= cx->prog->class_count ||
        cx->prog->classes[k].invariant_count == 0) {
        return true; /* aucun invariant sur la chaîne */
    }
    /* chaîne complète (récepteur -> racine), bornée défensivement :
     * un cycle est impossible (resolver) mais la table ne boucle
     * jamais et ne déborde jamais, même incohérente */
    chain_len = 0;
    for (k = cx->real_class;
         k >= 0 && (size_t)k < cx->prog->class_count;
         k = cx->prog->classes[k].super) {
        if (chain_len >= cx->prog->class_count) {
            fail_at(cx, SP_ERR_INTERNAL, 0, 0,
                    "chaine de classes cyclique (tables)");
            return false;
        }
        chain_len++;
    }
    chain = sp_arena_alloc_array(cx->arena, chain_len, sizeof(SpNodeId));
    if (chain == NULL) {
        fail_at(cx, SP_ERR_OUT_OF_MEMORY, 0, 0,
                "budget d'arene epuise (invariants)");
        return false;
    }
    j = 0;
    for (k = cx->real_class;
         k >= 0 && (size_t)k < cx->prog->class_count && j < chain_len;
         k = cx->prog->classes[k].super) {
        chain[j++] = (SpNodeId)k;
    }
    /* composition AND racine -> enfant ; dans une classe, clauses en
     * ordre source ; premier faux arrête (aucun effet de bord : les
     * clauses sont pures) */
    j = chain_len;
    while (j > 0) {
        const SpClassInfo *kl;
        size_t m;

        j--;
        kl = &cx->prog->classes[chain[j]];
        /* bornes défensives : une tranche incohérente est un bug
         * interne, jamais une lecture hors table */
        if (kl->invariant_first > cx->prog->invariant_count ||
            kl->invariant_count >
                cx->prog->invariant_count - kl->invariant_first) {
            fail_at(cx, SP_ERR_INTERNAL, 0, 0,
                    "tranche d'invariants hors table (resolver)");
            return false;
        }
        for (m = 0; m < kl->invariant_count; m++) {
            SpNodeId cl = cx->prog->invariants[kl->invariant_first + m];
            bool holds = false;

            SpAst *ast = kl->ast != NULL ? (SpAst *)kl->ast : cx->ast;

            if (!clause_holds(cx, ast, cl, &holds)) {
                return false; /* erreur : propage avec son code */
            }
            if (!holds) {
                fail_invariant(cx, sp_ast_get(ast, cl),
                               (int32_t)chain[j]);
                return false;
            }
        }
    }
    return true;
}
