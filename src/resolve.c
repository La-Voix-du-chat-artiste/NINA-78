/* resolve.c — resolver et tables sémantiques (CP-07).
 *
 * Voir resolve.h pour les règles. Structure du travail :
 *  1. enregistrement des classes dans l'ordre source (noms internés et
 *     uniques, parent défini AVANT l'enfant) + collecte des invariants
 *     de classe ;
 *  2. corps des classes : méthodes uniques, paramètres uniques, arité
 *     des redéfinitions héritant de contrats, validation des contrats
 *     (contexte + pureté) et résolution des corps ;
 *  3. code de niveau programme : locales propres, `return`/`break`/
 *     `next` refusés, bare names refusés (aucune méthode appelable sur
 *     le self de premier niveau en MVP).
 */
#include <string.h>

#include "resolve.h"

/* ---------------------------------------------------------------- */
/* État et diagnostics                                               */
/* ---------------------------------------------------------------- */

typedef struct SpResolver {
    SpArena *arena;
    SpDiag *diag;
    SpAst *ast;
    SpProgram *prog;
    size_t mcap;    /* capacité de prog->methods (croissance x2) */
    bool failed;
} SpResolver;

/* CP-80 : --infer (DISCOVERY §49) — inférence de types par slot. */
static bool g_infer = false;

void sp_resolve_set_infer(bool infer)
{
    g_infer = infer;
}

static uint8_t static_type(SpResolver *r, SpNodeId id, const uint8_t *st,
                           size_t ns);
static void infer_pass(SpResolver *r, SpNodeId id, uint8_t *st, size_t ns);

static void fail_at(SpResolver *r, SpErrorCode code, uint32_t line,
                    uint32_t col, const char *fmt, ...)
#if defined(__GNUC__)
    __attribute__((format(printf, 5, 6)))
#endif
    ;

static void fail_at(SpResolver *r, SpErrorCode code, uint32_t line,
                    uint32_t col, const char *fmt, ...)
{
    va_list ap;

    if (r == NULL || r->failed) {
        return; /* la première erreur gagne */
    }
    r->failed = true;
    va_start(ap, fmt);
    sp_diag_set_v(r->diag, code, line, col, fmt, ap);
    va_end(ap);
}

static void fail_node(SpResolver *r, SpErrorCode code, const SpAstNode *n,
                      const char *fmt, ...)
#if defined(__GNUC__)
    __attribute__((format(printf, 4, 5)))
#endif
    ;

static void fail_node(SpResolver *r, SpErrorCode code, const SpAstNode *n,
                      const char *fmt, ...)
{
    va_list ap;

    if (r == NULL || r->failed || n == NULL) {
        return;
    }
    va_start(ap, fmt);
    sp_diag_set_v(r->diag, code, n->line, n->col, fmt, ap);
    va_end(ap);
    r->failed = true;
}

/* Nom quotable pour un message (au plus 32 octets imprimables). */
static void name_of(const SpAstNode *n, char *buf, size_t cap)
{
    size_t i = 0;
    size_t len;

    if (n == NULL || n->text == NULL || cap == 0) {
        if (cap > 0) {
            buf[0] = '\0';
        }
        return;
    }
    len = n->text_len < 32 ? n->text_len : 32;
    for (i = 0; i < len && i + 1 < cap; i++) {
        unsigned char c = (unsigned char)n->text[i];

        buf[i] = (c >= 0x20 && c < 0x7F) ? (char)c : '?';
    }
    buf[i] = '\0';
}

static void sym_of(const SpProgram *p, uint32_t sym, char *buf, size_t cap)
{
    const char *bytes = NULL;
    size_t len = 0;
    size_t i = 0;

    if (cap == 0) {
        return;
    }
    if (p != NULL && sp_intern_name(&p->names, sym, &bytes, &len) &&
        bytes != NULL) {
        len = len < 32 ? len : 32;
        for (i = 0; i < len && i + 1 < cap; i++) {
            unsigned char c = (unsigned char)bytes[i];

            buf[i] = (c >= 0x20 && c < 0x7F) ? (char)c : '?';
        }
    }
    buf[i] = '\0';
}

/* Itération d'enfants : lecture contrôlée de la table AST.
 *
 *     SpNodeId c;
 *     for (c = first_child(n); c != SP_NODE_INVALID;
 *          c = next_child(r, n, c)) {
 *         SpAstNode *cn = node_at(r, c);
 *     }
 *
 * next_child retourne SP_NODE_INVALID si la table est incohérente
 * (diagnostic posé une fois via r). */
static SpNodeId first_child(const SpAstNode *n)
{
    return n != NULL ? n->first_child : SP_NODE_INVALID;
}

static SpNodeId next_child(SpResolver *r, const SpAstNode *n, SpNodeId c)
{
    SpAstNode *cn;

    (void)n;
    if (c == SP_NODE_INVALID) {
        return SP_NODE_INVALID;
    }
    cn = sp_ast_get(r->ast, c);
    if (cn == NULL) {
        fail_at(r, SP_ERR_INTERNAL, 0, 0, "table AST incoherente");
        return SP_NODE_INVALID;
    }
    return cn->next_sibling;
}

/* Noeud contrôlé : NULL (avec diagnostic) si la table est incohérente. */
static SpAstNode *node_at(SpResolver *r, SpNodeId id)
{
    SpAstNode *n = sp_ast_get(r->ast, id);

    if (n == NULL) {
        fail_at(r, SP_ERR_INTERNAL, 0, 0, "table AST incoherente");
    }
    return n;
}

static size_t child_count(SpResolver *r, const SpAstNode *n)
{
    SpNodeId c;
    size_t count = 0;

    for (c = first_child( n); c != SP_NODE_INVALID;
         c = next_child(r, n, c)) {
        count++;
        if (count > SP_MAX_NODES) {
            fail_at(r, SP_ERR_LIMIT, 0, 0, "noeud surpeuple");
            return 0;
        }
    }
    return r->failed ? 0 : count;
}

static bool intern_name(SpResolver *r, const SpAstNode *n, uint32_t *sym)
{
    if (n == NULL || n->text == NULL || n->text_len == 0) {
        fail_node(r, SP_ERR_INTERNAL, n, "nom illisible (interne)");
        return false;
    }
    if (!sp_intern(&r->prog->names, r->arena, n->text, n->text_len,
                   sym)) {
        fail_node(r, SP_ERR_OUT_OF_MEMORY, n,
                  "arene saturee (internage de noms)");
        return false;
    }
    return true;
}

static bool is_initialize(const SpAstNode *n)
{
    return n != NULL && n->text != NULL && n->text_len == 10 &&
           memcmp(n->text, "initialize", 10) == 0;
}

/* ---------------------------------------------------------------- */
/* Tables croissantes (doublement contrôlé, arène monotone)          */
/* ---------------------------------------------------------------- */

#define SP_RESOLVE_MAX_ENTRIES SP_MAX_NODES

static bool push_semantic(SpResolver *r, size_t count, size_t *capacity,
                          size_t elem_size, const char *what,
                          void **items_ptr, const void *new_value)
{
    if (count >= *capacity) {
        size_t ncap = *capacity == 0 ? 16 : *capacity * 2;
        void *narr;
        size_t old_bytes;

        if (ncap > SP_RESOLVE_MAX_ENTRIES) {
            ncap = SP_RESOLVE_MAX_ENTRIES;
        }
        if (count >= ncap) {
            fail_at(r, SP_ERR_LIMIT, 0, 0, "trop d'entrees : %s", what);
            return false;
        }
        narr = sp_arena_alloc_array(r->arena, ncap, elem_size);
        if (narr == NULL) {
            fail_at(r, SP_ERR_OUT_OF_MEMORY, 0, 0, "arene saturee : %s",
                    what);
            return false;
        }
        old_bytes = count * elem_size; /* count < ncap <= SP_MAX_NODES */
        if (count > 0) {
            memcpy(narr, *items_ptr, old_bytes);
        }
        *items_ptr = narr;
        *capacity = ncap;
    }
    /* toujours stocker la nouvelle entrée, croissance ou non */
    memcpy((char *)*items_ptr + count * elem_size, new_value, elem_size);
    return true;
}

typedef struct SpScope {
    const uint32_t *param_syms; /* symboles, index = position */
    size_t param_count;
    const uint32_t *local_syms; /* symboles des locales */
    size_t local_count;
    /* Les slots du frame sont : paramètres 0..param_count-1 puis
     * locales. `local_offset` vaut donc param_count pour une méthode
     * (0 au niveau programme) : il garantit qu'une locale ne peut
     * jamais écraser un paramètre (CP-09). */
    size_t local_offset;
} SpScope;

/* Prototype (défini plus bas ; utilisé pour valider les invariants). */
static bool check_contract_clause(SpResolver *r, SpNodeId clause,
                                  const SpScope *sc, bool in_initialize);

/* CP-24 — prototype (défini plus bas ; appelé depuis walk_expr). */
static bool resolve_block_lit(SpResolver *r, SpNodeId bl,
                              int32_t owner_class, size_t depth);

/* ---------------------------------------------------------------- */
/* 1. Classes : enregistrement ordonné + invariants                  */
/* ---------------------------------------------------------------- */

static bool register_classes(SpResolver *r, SpNodeId program)
{
    SpAstNode *prog = node_at(r, program);
    SpNodeId c;
    SpClassInfo *classes = NULL;
    size_t ccount = 0;
    size_t ccap = 0;
    SpNodeId *invariants = NULL;
    size_t icount = 0;
    size_t icap = 0;
    size_t base = r->prog->class_count; /* CP-74 : classes déjà là */

    if (prog == NULL) {
        return false;
    }
    for (c = first_child( prog); c != SP_NODE_INVALID;
         c = next_child(r, prog, c)) {
        SpAstNode *cn = node_at(r, c);
        SpClassInfo info;
        uint32_t name_sym = 0;
        uint32_t pname_sym = 0;
        int32_t super = -1;
        int32_t global_pi = -1;
        SpNodeId kid;
        size_t inv_base;
        size_t i;
        char nb[33];

        if (r->failed) {
            return false;
        }
        if (cn == NULL || cn->kind != SP_NODE_CLASS_DEF) {
            continue;
        }
        name_of(cn, nb, sizeof(nb));
        if (!intern_name(r, cn, &name_sym)) {
            return false;
        }
        /* unicité : pas de réouverture (CP-07) */
        for (i = 0; i < ccount; i++) {
            if (classes[i].name == name_sym) {
                fail_node(r, SP_ERR_RESOLVE, cn,
                          "classe '%s' deja definie (pas de "
                          "reouverture)",
                          nb);
                return false;
            }
        }
        /* parent : premier enfant S'IL est un CLASS_REF (une classe
         * sans parent commence directement par ses invariants ou ses
         * méthodes) ; il doit référencer une classe DÉJÀ enregistrée
         * (ordre source). */
        {
            SpNodeId fc = first_child( cn);

            if (fc != SP_NODE_INVALID) {
                SpAstNode *pn = node_at(r, fc);
                int32_t pi;
                char pb[33];

                if (r->failed) {
                    return false;
                }
                if (pn != NULL && pn->kind == SP_NODE_CLASS_REF) {
                    if (!intern_name(r, pn, &pname_sym)) {
                        return false;
                    }
                    pi = -1;
                    global_pi = -1;
                    for (i = 0; i < ccount; i++) {
                        if (classes[i].name == pname_sym) {
                            pi = (int32_t)i;
                            global_pi = (int32_t)(base + i);
                            break;
                        }
                    }
                    if (pi < 0) {
                        /* CP-74 : le parent peut venir d'un require ;
                         * son index est déjà global (pas d'offset base). */
                        for (i = 0; i < base; i++) {
                            if (r->prog->classes[i].name == pname_sym) {
                                pi = (int32_t)i;
                                global_pi = (int32_t)i;
                                break;
                            }
                        }
                    }
                    if (pi < 0 && global_pi < 0) {
                        sym_of(r->prog, pname_sym, pb, sizeof(pb));
                        fail_node(r, SP_ERR_RESOLVE, pn,
                                  "classe parent '%s' inconnue ou definie "
                                  "apres '%s'",
                                  pb, nb);
                        return false;
                    }
                    /* garde défensive : l'index global du parent doit
                     * être strictement antérieur à celui de l'enfant. */
                    if (global_pi >= (int32_t)(base + ccount)) {
                        fail_node(r, SP_ERR_RESOLVE, cn,
                                  "heritage circulaire implique par '%s'",
                                  nb);
                        return false;
                    }
                    super = global_pi;
                    pn->op = (uint32_t)SP_RSLT_CLASS;
                    pn->ival = (int64_t)global_pi;
                }
            }
        }
        memset(&info, 0, sizeof(info));
        info.name = name_sym;
        info.super = super;
        info.node = c;
        info.ast = r->ast; /* CP-74 */
        info.method_first = 0; /* posé à l'étape 2 */
        info.method_count = 0;
        inv_base = icount;
        info.invariant_first = inv_base;
        /* invariants de classe (contrats INVARIANT dans le corps) */
        for (kid = first_child( cn); kid != SP_NODE_INVALID;
             kid = next_child(r, cn, kid)) {
            SpAstNode *kn = node_at(r, kid);

            if (r->failed) {
                return false;
            }
            if (kn == NULL || kn->kind != SP_NODE_CONTRACT) {
                continue;
            }
            if (kn->op != (uint32_t)SP_TOK_KW_INVARIANT) {
                fail_node(r, SP_ERR_RESOLVE, kn,
                          "clause require/ensure hors methode");
                return false;
            }
            if (!push_semantic(r, icount, &icap, sizeof(SpNodeId),
                               "invariants", (void **)&invariants,
                               &kid)) {
                return false;
            }
            icount++;
            /* validation immédiate : pureté, pas de result/old, scope
             * vide (aucun paramètre ni locale dans un invariant) */
            {
                SpScope empty_scope = { NULL, 0, NULL, 0, 0 };

                if (!check_contract_clause(r, kid, &empty_scope, false)) {
                    return false;
                }
            }
        }
        info.invariant_count = icount - inv_base;
        if (!push_semantic(r, ccount, &ccap, sizeof(SpClassInfo),
                           "classes", (void **)&classes, &info)) {
            return false;
        }
        ccount++;
    }
    /* CP-74 : append dans prog (les classes déjà enregistrées par un
     * require de premier niveau sont conservées ; les index de parent
     * et les bases de méthodes/invariants sont décalés de la base). */
    {
        size_t ibase = r->prog->invariant_count;
        size_t i;

        for (i = 0; i < ccount; i++) {
            SpClassInfo info = classes[i];

            /* info.super est déjà un index global (CP-74 : parent local
             * décalé de base, parent venu d'un require inchangé). */
            info.invariant_first += ibase;
            if (!push_semantic(r, r->prog->class_count,
                               &r->prog->class_cap, sizeof(SpClassInfo),
                               "classes", (void **)&r->prog->classes,
                               &info)) {
                return false;
            }
            r->prog->class_count++;
        }
        for (i = 0; i < icount; i++) {
            if (!push_semantic(r, r->prog->invariant_count,
                               &r->prog->invariant_cap, sizeof(SpNodeId),
                               "invariants", (void **)&r->prog->invariants,
                               &invariants[i])) {
                return false;
            }
            r->prog->invariant_count++;
        }
    }
    return !r->failed;
}

/* ---------------------------------------------------------------- */
/* 2. Contrats : contexte + pureté (docs/contracts.md §2)             */
/* ---------------------------------------------------------------- */

static bool scope_find(const SpScope *sc, uint32_t sym, bool *is_param,
                       size_t *index)
{
    size_t i;

    for (i = 0; i < sc->param_count; i++) {
        if (sc->param_syms[i] == sym) {
            *is_param = true;
            *index = i;
            return true;
        }
    }
    for (i = 0; i < sc->local_count; i++) {
        if (sc->local_syms[i] == sym) {
            *is_param = false;
            *index = sc->local_offset + i;
            return true;
        }
    }
    return false;
}

static bool check_contract_expr(SpResolver *r, SpNodeId e,
                                const SpScope *sc, bool allow_result,
                                bool allow_old, bool in_capture,
                                size_t depth)
{
    SpAstNode *n;

    if (r->failed) {
        return false;
    }
    n = node_at(r, e);
    if (n == NULL) {
        return false;
    }
    if (depth > SP_MAX_SYNTAX_DEPTH) {
        fail_node(r, SP_ERR_LIMIT, n,
                  "expression de contrat trop profonde (limite %zu)",
                  SP_MAX_SYNTAX_DEPTH);
        return false;
    }
    switch (n->kind) {
    case SP_NODE_INT_LIT:
    case SP_NODE_DEC_LIT: /* CP-48 */
    case SP_NODE_FLOAT_LIT: /* CP-60 */
    case SP_NODE_STR_LIT:
    case SP_NODE_NIL_LIT:
    case SP_NODE_TRUE_LIT:
    case SP_NODE_FALSE_LIT:
    case SP_NODE_SELF:
        return true;
    case SP_NODE_NAME: {
        uint32_t sym = 0;
        bool is_param = false;
        size_t index = 0;
        char nb[33];

        if (!intern_name(r, n, &sym)) {
            return false;
        }
        if (!scope_find(sc, sym, &is_param, &index) || !is_param) {
            sym_of(r->prog, sym, nb, sizeof(nb));
            fail_node(r, SP_ERR_RESOLVE, n,
                      "identifiant '%s' interdit dans un contrat "
                      "(parametres, self et ivars uniquement)",
                      nb);
            return false;
        }
        n->op = (uint32_t)SP_RSLT_PARAM;
        n->ival = (int64_t)index;
        return true;
    }
    case SP_NODE_IVAR_REF: {
        uint32_t sym = 0;

        if (!intern_name(r, n, &sym)) {
            return false;
        }
        n->op = (uint32_t)SP_RSLT_IVAR;
        n->ival = (int64_t)sym;
        return true;
    }
    case SP_NODE_RESULT:
        if (in_capture) {
            fail_node(r, SP_ERR_RESOLVE, n,
                      "result interdit dans une capture old");
            return false;
        }
        if (!allow_result) {
            fail_node(r, SP_ERR_RESOLVE, n,
                      "result interdit ici (clause ensure d'une "
                      "methode uniquement)");
            return false;
        }
        n->op = (uint32_t)SP_RSLT_RESULT;
        return true;
    case SP_NODE_OLD: {
        SpNodeId arg = first_child( n);

        if (in_capture) {
            fail_node(r, SP_ERR_RESOLVE, n, "old imbrique interdit");
            return false;
        }
        if (!allow_old) {
            fail_node(r, SP_ERR_RESOLVE, n,
                      "old interdit ici (clause ensure uniquement)");
            return false;
        }
        if (arg == SP_NODE_INVALID) {
            fail_node(r, SP_ERR_RESOLVE, n, "old sans expression");
            return false;
        }
        n->op = (uint32_t)SP_RSLT_OLD;
        /* dans une capture : ni result ni old (docs/contracts.md §2) */
        return check_contract_expr(r, arg, sc, false, false, true,
                                   depth + 1);
    }
    case SP_NODE_UNARY:
        if (n->op != (uint32_t)SP_TOK_BANG &&
            n->op != (uint32_t)SP_TOK_MINUS) {
            fail_node(r, SP_ERR_RESOLVE, n,
                      "operateur unaire interdit dans un contrat");
            return false;
        }
        return check_contract_expr(r, first_child( n), sc,
                                   allow_result, allow_old, false,
                                   depth + 1);
    case SP_NODE_BINARY:
        switch ((SpTokenKind)n->op) {
        case SP_TOK_PLUS:
        case SP_TOK_MINUS:
        case SP_TOK_STAR:
        case SP_TOK_SLASH:
        case SP_TOK_PERCENT:
        case SP_TOK_EQ:
        case SP_TOK_NEQ:
        case SP_TOK_LT:
        case SP_TOK_LE:
        case SP_TOK_GT:
        case SP_TOK_GE:
        case SP_TOK_AND_AND:
        case SP_TOK_OR_OR:
            break;
        default:
            fail_node(r, SP_ERR_RESOLVE, n,
                      "operateur interdit dans un contrat");
            return false;
        }
        return check_contract_expr(r, first_child( n), sc,
                                   allow_result, allow_old, false,
                                   depth + 1) &&
               check_contract_expr(r, next_child(r, n,
                                                 first_child( n)),
                                   sc, allow_result, allow_old, false,
                                   depth + 1);
    case SP_NODE_METHOD_CALL: {
        /* whitelist : recv.length / recv.size, zéro argument */
        bool is_length = n->text != NULL && n->text_len == 6 &&
                         memcmp(n->text, "length", 6) == 0;
        bool is_size = n->text != NULL && n->text_len == 4 &&
                       memcmp(n->text, "size", 4) == 0;
        SpNodeId recv = first_child( n);
        size_t argc;

        if (!is_length && !is_size) {
            fail_node(r, SP_ERR_RESOLVE, n,
                      "seuls les appels length/size sont autorises "
                      "dans un contrat");
            return false;
        }
        if (recv == SP_NODE_INVALID) {
            fail_node(r, SP_ERR_RESOLVE, n,
                      "recepteur absent pour %.*s",
                      n->text != NULL ? (int)n->text_len : 0,
                      n->text != NULL ? n->text : "");
            return false;
        }
        argc = child_count(r, n) - 1; /* moins le récepteur */
        if (argc != 0) {
            fail_node(r, SP_ERR_RESOLVE, n,
                      "arguments interdits sur %.*s dans un contrat",
                      n->text != NULL ? (int)n->text_len : 0,
                      n->text != NULL ? n->text : "");
            return false;
        }
        return check_contract_expr(r, recv, sc, allow_result, allow_old,
                                   false, depth + 1);
    }
    case SP_NODE_CALL:
        fail_node(r, SP_ERR_RESOLVE, n,
                  "appel sans recepteur interdit dans un contrat");
        return false;
    default:
        fail_node(r, SP_ERR_RESOLVE, n,
                  "construction interdite dans un contrat (%s)",
                  sp_node_kind_name(n->kind));
        return false;
    }
}

static bool check_contract_clause(SpResolver *r, SpNodeId clause,
                                  const SpScope *sc, bool in_initialize)
{
    SpAstNode *cn = node_at(r, clause);
    SpNodeId expr;
    SpAstNode *en;
    bool is_ensure;

    if (cn == NULL) {
        return false;
    }
    if (cn->kind != SP_NODE_CONTRACT) {
        fail_node(r, SP_ERR_INTERNAL, cn, "clause illisible (interne)");
        return false;
    }
    is_ensure = cn->op == (uint32_t)SP_TOK_KW_ENSURE;
    expr = first_child( cn);
    if (expr == SP_NODE_INVALID) {
        fail_node(r, SP_ERR_RESOLVE, cn,
                  "clause de contrat sans expression");
        return false;
    }
    en = node_at(r, expr);
    if (r->failed) {
        return false;
    }
    /* `require "fichier"` : la forme Ruby de chargement de fichier
     * n'a pas de production (ISS-014) -> SP_ERR_UNSUPPORTED. */
    if (cn->op == (uint32_t)SP_TOK_KW_REQUIRE && en != NULL &&
        en->kind == SP_NODE_STR_LIT) {
        return true; /* CP-74 : require accepte (voir require.c) */
    }
    return check_contract_expr(r, expr, sc,
                               is_ensure && !in_initialize, is_ensure,
                               false, 0);
}

/* ---------------------------------------------------------------- */
/* 3. Corps : résolution des expressions et instructions              */
/* ---------------------------------------------------------------- */

/* Builtins appelables sans recepteur (liste minimale, completee
 * en CP-10) ; tout autre appel est verifie contre les methodes
 * definies (chaine de la classe propriétaire), et au premier niveau
 * contre cette seule liste. */
static bool is_builtin_name(const SpAstNode *n)
{
    static const char *const k_builtins[] = { "puts", "print",
                                               /* CP-20 : feature Actor */
                                               "actor_spawn", "actor_send",
                                               "actor_receive",
                                               /* CP-25 : blocs (DISCOVERY.md
                                                * §16.2 point 7) */
                                               "p", "clock_ms",
                                               /* CP-30 : réseau réel +
                                                * drain scheduler */
                                               "tcp_listen", "tcp_connect",
                                               "tcp_accept",
                                               "tcp_read", "tcp_write",
                                               "tcp_close", "to_s",
                                               "actor_drain",
                                               /* CP-82 : TLS optionnel */
                                               "tls_available",
                                               "tls_server_new", "tls_accept",
                                               "tls_connect", "tls_starttls",
                                               "tls_is_active",
                                               "tls_last_error",
                                               "tls_read", "tls_write",
                                               "tls_close",
                                               /* CP-45 : fichiers statiques */
                                               "read_file",
                                               /* CP-59 : écriture binaire */
                                               "write_file", "append_file",
                                               /* CP-60 : conversion Float */
                                               "float",
                                               /* CP-46 : poll accept */
                                               "tcp_poll",
                                               /* CP-50 : mémoire acteur */
                                               "actor_memory_used",
                                               /* CP-57 phase 2 : métriques GC acteur */
                                               "actor_gc_cycles",
                                               "actor_gc_freed_bytes",
                                               /* CP-58 : échappement HTML (vues MVC) */
                                               "html_escape",
                                               /* CP-54 step 2 : fork-per-actor */
                                               "actor_fork", "actor_fork_send",
                                               "actor_fork_receive",
                                               "actor_fork_recv",
                                               "actor_fork_reply",
                                               "actor_fork_wait",
                                               "actor_fork_check",
                                               "actor_fork_kill",
                                               "actor_fork_exit",
                                               /* CP-74 : require */
                                               "require",
                                               /* CP-75 : CLI */
                                               "args", "list_dir",
                                               "read_line", "path_kind",
                                               /* CP-76 : crypto vendored */
                                               "sha256_hex",
                                               "pbkdf2_sha256_hex",
                                               "hash_password",
                                               "verify_password",
                                               "aes256gcm_encrypt",
                                               "aes256gcm_decrypt",
                                               "random_bytes_hex",
                                               /* CP-N4 : admin + ops */
                                               "tcp_peer_addr",
                                               "shutdown",
                                               "hot_restart",
                                               "time_now",
                                               "sleep_ms",
                                               "file_lock",
                                               "file_unlock",
                                               "exit",
                                               "env",
                                               "token_compare",
                                               "parse_tokens",
                                               "parse_imap_tokens",
                                               "to_upper", "ord",
                                               "value_type",
                                               "char_by_code",
                                               "base64_decode",
                                               "json_parse",
                                               "json_stringify",
                                               "str_replace",
                                               "str_index_of",
                                               "str_join",
                                               "str_trim",
                                               "str_starts_with",
                                               "str_ends_with",
                                               "str_css_balanced",
                                               "str_js_balanced",
                                               "atomic_write_file",
                                               "mkdir", "remove", "rename",
                                               "realpath",
                                               "read_file_optional",
                                               "http_read_request",
                                               "http_request",
                                               "base64_encode",
                                               "url_decode",
                                               "url_encode",
                                               /* Hosted GFX adapter */
                                               "gfx_open", "gfx_present",
                                               "gfx_poll", "gfx_now_ns",
                                               "gfx_sleep_ns", "gfx_close",
                                               "gfx_error",
                                               /* NeXS31 native surface ops */
                                               "surface_fill_rgba",
                                               "surface_rect_rgba",
                                               "surface_fill_rgb565",
                                               "surface_text_rgba",
                                               "surface_text_rgb565",
                                               "surface_text_cells_rgba",
                                               "surface_text_cells_rgb565",
                                               "surface_blit_rgba",
                                               "surface_blit_rgb565",
                                               "surface_raster_poly",
                                               /* Host Mach-shaped transport */
                                               "mach_port_allocate",
                                               "mach_port_destroy",
                                               "mach_port_deallocate",
                                               "mach_port_bootstrap_register",
                                               "mach_port_bootstrap_lookup",
                                               "mach_msg_send",
                                               "mach_msg_receive",
                                               "mach_msg_pending" };
    size_t i;

    if (n == NULL || n->text == NULL) {
        return false;
    }
    for (i = 0; i < sizeof(k_builtins) / sizeof(k_builtins[0]); i++) {
        size_t bl = strlen(k_builtins[i]);

        if (n->text_len == bl && memcmp(n->text, k_builtins[i], bl) == 0) {
            return true;
        }
    }
    return false;
}

/* `initialize` n'est jamais appelable explicitement (CP-09 point 6) :
 * il ne l'est que par `new` (traité par le runtime, CP-12 pour les
 * invariants). La comparaison porte sur le texte du nom. */
static bool is_initialize_text(const SpAstNode *n)
{
    return n != NULL && n->text != NULL && n->text_len == 10 &&
           memcmp(n->text, "initialize", 10) == 0;
}

static bool walk_expr(SpResolver *r, SpNodeId e, const SpScope *sc,
                      int32_t owner_class, size_t depth)
{
    SpAstNode *n;
    SpNodeId c;

    if (r->failed) {
        return false;
    }
    n = node_at(r, e);
    if (n == NULL) {
        return false;
    }
    if (depth > SP_MAX_SYNTAX_DEPTH) {
        fail_node(r, SP_ERR_LIMIT, n,
                  "expression trop profonde (limite %zu)",
                  SP_MAX_SYNTAX_DEPTH);
        return false;
    }
    switch (n->kind) {
    case SP_NODE_NAME: {
        uint32_t sym = 0;
        bool is_param = false;
        size_t index = 0;
        char nb[33];

        if (!intern_name(r, n, &sym)) {
            return false;
        }
        if (scope_find(sc, sym, &is_param, &index)) {
            n->op = (uint32_t)(is_param ? SP_RSLT_PARAM : SP_RSLT_LOCAL);
            n->ival = (int64_t)index;
            return true;
        }
        /* appel zéro argument sur self (ISS-002) : la méthode doit
         * exister dans la chaîne de la classe propriétaire ; le
         * dispatch reste dynamique (la cible exacte est du runtime).
         * Une méthode utilisateur prime sur un builtin homonyme. */
        if (is_initialize_text(n)) {
            fail_node(r, SP_ERR_RESOLVE, n,
                      "initialize ne peut pas etre appele explicitement");
            return false;
        }
        if (owner_class >= 0 &&
            sp_resolve_find_method(r->prog, owner_class, sym, NULL) >= 0) {
            n->op = (uint32_t)SP_RSLT_CALL;
            return true;
        }
        if (is_builtin_name(n)) {
            n->op = (uint32_t)SP_RSLT_CALL;
            return true;
        }
        sym_of(r->prog, sym, nb, sizeof(nb));
        fail_node(r, SP_ERR_NAME, n, "methode ou locale '%s' inconnue",
                  nb);
        return false;
    }
    case SP_NODE_IVAR_REF: {
        uint32_t sym = 0;

        if (!intern_name(r, n, &sym)) {
            return false;
        }
        n->op = (uint32_t)SP_RSLT_IVAR;
        n->ival = (int64_t)sym;
        return true;
    }
    case SP_NODE_CLASS_REF: {
        uint32_t sym = 0;
        int32_t ci;
        char nb[33];

        if (!intern_name(r, n, &sym)) {
            return false;
        }
        sym_of(r->prog, sym, nb, sizeof(nb));
        /* CP-62 : pseudo-classe native "Graph" (sentinelle -2, gérée
         * dans eval.c : Graph.new / Graph.load). */
        if (strlen(nb) == 5 && memcmp(nb, "Graph", 5) == 0) {
            n->op = (uint32_t)SP_RSLT_CLASS;
            n->ival = -2;
            return true;
        }
        /* CP-63 : pseudo-classe native "MasgPack" (sentinelle -3). */
        if (strlen(nb) == 8 && memcmp(nb, "MasgPack", 8) == 0) {
            n->op = (uint32_t)SP_RSLT_CLASS;
            n->ival = -3;
            return true;
        }
        /* CP-64 : pseudo-classe native "Property" (sentinelle -4,
         * gérée dans eval.c : Property.new(path)). */
        if (strlen(nb) == 8 && memcmp(nb, "Property", 8) == 0) {
            n->op = (uint32_t)SP_RSLT_CLASS;
            n->ival = -4;
            return true;
        }
        /* CP-78 : pseudo-classe native "Vector" (sentinelle -5,
         * gérée dans eval.c : Vector.new(n)). */
        if (strlen(nb) == 6 && memcmp(nb, "Vector", 6) == 0) {
            n->op = (uint32_t)SP_RSLT_CLASS;
            n->ival = -5;
            return true;
        }
        /* Native fixed-length byte buffer pseudo-class. */
        if (strlen(nb) == 5 && memcmp(nb, "Bytes", 5) == 0) {
            n->op = (uint32_t)SP_RSLT_CLASS;
            n->ival = -6;
            return true;
        }
        ci = sp_resolve_class_by_name(r->prog, sym);
        if (ci < 0) {
            fail_node(r, SP_ERR_NAME, n, "classe '%s' inconnue", nb);
            return false;
        }
        n->op = (uint32_t)SP_RSLT_CLASS;
        n->ival = (int64_t)ci;
        return true;
    }
    case SP_NODE_RESULT:
        fail_node(r, SP_ERR_RESOLVE, n,
                  "result hors clause ensure interdit");
        return false;
    case SP_NODE_OLD:
        fail_node(r, SP_ERR_RESOLVE, n,
                  "old hors clause ensure interdit");
        return false;
    case SP_NODE_CALL: {
        uint32_t sym = 0;
        char nb[33];

        if (!intern_name(r, n, &sym)) {
            return false;
        }
        /* appel sans récepteur : dans une méthode, une méthode de la
         * chaîne de la classe propriétaire l'emporte (dispatch
         * dynamique) ; sinon builtin, sinon nom inconnu. Au premier
         * niveau, self n'a aucune méthode utilisateur. */
        if (is_initialize_text(n)) {
            fail_node(r, SP_ERR_RESOLVE, n,
                      "initialize ne peut pas etre appele explicitement");
            return false;
        }
        if (owner_class >= 0 &&
            sp_resolve_find_method(r->prog, owner_class, sym, NULL) >= 0) {
            break;
        }
        if (is_builtin_name(n)) {
            break;
        }
        sym_of(r->prog, sym, nb, sizeof(nb));
        fail_node(r, SP_ERR_NAME, n, "methode '%s' inconnue", nb);
        return false;
    }
    case SP_NODE_BLOCK_LIT:
        /* CP-24 : littéral de bloc -> portée pure (resolve_block_lit) */
        return resolve_block_lit(r, e, owner_class, depth);
    default:
        break;
    }
    for (c = first_child( n); c != SP_NODE_INVALID;
         c = next_child(r, n, c)) {
        if (!walk_expr(r, c, sc, owner_class, depth + 1)) {
            return false;
        }
        if (r->failed) {
            return false;
        }
    }
    /* CP-24 : bloc attaché à un appel (`recv.m(args) { |x| ... }`) —
     * résolu dans sa propre portée pure, hors liste d'enfants. */
    if ((n->kind == SP_NODE_CALL || n->kind == SP_NODE_METHOD_CALL) &&
        n->block != SP_NODE_INVALID) {
        if (!resolve_block_lit(r, n->block, owner_class, depth + 1)) {
            return false;
        }
    }
    return true;
}

static bool walk_block(SpResolver *r, SpNodeId block, const SpScope *sc,
                       int32_t owner_class, bool in_method,
                       size_t loop_depth, size_t depth, bool in_block);

static bool walk_stmt(SpResolver *r, SpNodeId stmt, const SpScope *sc,
                      int32_t owner_class, bool in_method,
                      size_t loop_depth, size_t depth, bool in_block)
{
    SpAstNode *n;
    SpNodeId c;

    if (r->failed) {
        return false;
    }
    n = node_at(r, stmt);
    if (n == NULL) {
        return false;
    }
    if (depth > SP_MAX_SYNTAX_DEPTH) {
        fail_node(r, SP_ERR_LIMIT, n,
                  "instruction trop profonde (limite %zu)",
                  SP_MAX_SYNTAX_DEPTH);
        return false;
    }
    switch (n->kind) {
    case SP_NODE_RETURN:
        /* CP-24 : un bloc est une unité de travail délégable à un
         * acteur — aucun flux de contrôle ne peut en sortir. */
        if (in_block) {
            fail_node(r, SP_ERR_RESOLVE, n,
                      "return interdit dans un bloc");
            return false;
        }
        if (!in_method) {
            fail_node(r, SP_ERR_RESOLVE, n,
                      "return hors methode interdit");
            return false;
        }
        break;
    case SP_NODE_BREAK:
    case SP_NODE_NEXT:
        if (in_block) {
            fail_node(r, SP_ERR_RESOLVE, n,
                      "%s interdit dans un bloc",
                      n->kind == SP_NODE_BREAK ? "break" : "next");
            return false;
        }
        /* seule la présence d'une boucle compte : un while de
         * premier niveau est une boucle comme une autre */
        if (loop_depth == 0) {
            fail_node(r, SP_ERR_RESOLVE, n, "%s hors boucle interdit",
                      n->kind == SP_NODE_BREAK ? "break" : "next");
            return false;
        }
        break;
    case SP_NODE_RESULT:
        fail_node(r, SP_ERR_RESOLVE, n,
                  "result hors clause ensure interdit");
        return false;
    case SP_NODE_OLD:
        fail_node(r, SP_ERR_RESOLVE, n,
                  "old hors clause ensure interdit");
        return false;
    default:
        break;
    }
    if (n->kind == SP_NODE_WHILE) {
        loop_depth++;
    }
    /* IF/WHILE : alternance condition / bloc (ou IF imbriqué pour
     * elsif) ; tout le reste : expressions. On distingue par le kind
     * de chaque enfant. */
    for (c = first_child( n); c != SP_NODE_INVALID;
         c = next_child(r, n, c)) {
        SpAstNode *cn = node_at(r, c);

        if (r->failed) {
            return false;
        }
        if (cn == NULL) {
            return false;
        }
        if (cn->kind == SP_NODE_BLOCK) {
            if (!walk_block(r, c, sc, owner_class, in_method, loop_depth,
                            depth + 1, in_block)) {
                return false;
            }
        } else if (cn->kind == SP_NODE_IF) {
            /* elsif : sous-if imbriqué comme « sinon » */
            if (!walk_stmt(r, c, sc, owner_class, in_method, loop_depth,
                           depth + 1, in_block)) {
                return false;
            }
        } else if (cn->kind == SP_NODE_WHILE) {
            if (!walk_stmt(r, c, sc, owner_class, in_method, loop_depth,
                           depth + 1, in_block)) {
                return false;
            }
        } else {
            if (!walk_expr(r, c, sc, owner_class, depth + 1)) {
                return false;
            }
        }
        if (r->failed) {
            return false;
        }
    }
    return true;
}

static bool walk_block(SpResolver *r, SpNodeId block, const SpScope *sc,
                       int32_t owner_class, bool in_method,
                       size_t loop_depth, size_t depth, bool in_block)
{
    SpAstNode *bn = node_at(r, block);
    SpNodeId c;

    if (r->failed) {
        return false;
    }
    if (bn == NULL) {
        return false;
    }
    for (c = first_child( bn); c != SP_NODE_INVALID;
         c = next_child(r, bn, c)) {
        if (!walk_stmt(r, c, sc, owner_class, in_method, loop_depth,
                       depth + 1, in_block)) {
            return false;
        }
        if (r->failed) {
            return false;
        }
    }
    return true;
}

/* ---------------------------------------------------------------- */
/* Méthodes : unicité, paramètres, locales, contrats, corps           */
/* ---------------------------------------------------------------- */

/* Ajoute un symbole de locale en croissance contrôlée (doublement,
 * plafond SP_MAX_NODES) : le nombre de locales n'est PAS borné par le
 * nombre d'enfants directs de la méthode (affectations imbriquées). */
static bool push_local(SpResolver *r, uint32_t **syms, size_t *count,
                       size_t *cap, uint32_t sym, const SpAstNode *at)
{
    if (*count >= *cap) {
        size_t ncap = *cap == 0 ? 8 : *cap * 2;
        uint32_t *narr;

        if (ncap > SP_RESOLVE_MAX_ENTRIES) {
            ncap = SP_RESOLVE_MAX_ENTRIES;
        }
        if (*count >= ncap) {
            fail_node(r, SP_ERR_LIMIT, at,
                      "trop de locales (max %zu)", ncap);
            return false;
        }
        narr = sp_arena_alloc_array(r->arena, ncap, sizeof(uint32_t));
        if (narr == NULL) {
            fail_node(r, SP_ERR_OUT_OF_MEMORY, at,
                      "arene saturee (locales)");
            return false;
        }
        if (*count > 0) {
            memcpy(narr, *syms, *count * sizeof(uint32_t));
        }
        *syms = narr;
        *cap = ncap;
    }
    (*syms)[(*count)++] = sym;
    return true;
}

/* Collecte récursive des noms affectés (`x = ...`, cible bare NAME).
 * Portée méthode entière (ISS-002) : une affectation n'importe où
 * déclare la locale. Retourne false uniquement en erreur. */
static bool collect_assigned(SpResolver *r, SpNodeId e, uint32_t **syms,
                             size_t *count, size_t *cap, size_t depth)
{
    SpAstNode *n;
    SpNodeId c;

    if (r->failed) {
        return false;
    }
    n = node_at(r, e);
    if (n == NULL) {
        return false;
    }
    if (depth > SP_MAX_SYNTAX_DEPTH) {
        fail_node(r, SP_ERR_LIMIT, n,
                  "expression trop profonde (limite %zu)",
                  SP_MAX_SYNTAX_DEPTH);
        return false;
    }
    /* CP-24 : les affectations à l'intérieur d'un littéral de bloc
     * déclarent des locales DU BLOC, jamais de la portée englobante
     * (bloc pur, migration vers un acteur sans capture). */
    if (n->kind == SP_NODE_BLOCK_LIT) {
        return true;
    }
    if (n->kind == SP_NODE_ASSIGN || n->kind == SP_NODE_OP_ASSIGN) {
        SpNodeId target = first_child( n);
        SpAstNode *tn = target != SP_NODE_INVALID ? node_at(r, target)
                                                  : NULL;

        if (r->failed) {
            return false;
        }
        if (tn != NULL && tn->kind == SP_NODE_NAME) {
            uint32_t sym = 0;
            size_t i;
            bool seen = false;

            if (!intern_name(r, tn, &sym)) {
                return false;
            }
            for (i = 0; i < *count; i++) {
                if ((*syms)[i] == sym) {
                    seen = true;
                    break;
                }
            }
            if (!seen && !push_local(r, syms, count, cap, sym, tn)) {
                return false;
            }
        }
    }
    for (c = first_child( n); c != SP_NODE_INVALID;
         c = next_child(r, n, c)) {
        if (!collect_assigned(r, c, syms, count, cap, depth + 1)) {
            return false;
        }
        if (r->failed) {
            return false;
        }
    }
    return true;
}

/* CP-24 — résolution d'un littéral de bloc (DISCOVERY.md §16.2) :
 * portée PURE — paramètres du bloc + locales internes au corps
 * uniquement ; une référence à une locale/paramètre englobant tombe
 * sur le SP_ERR_NAME habituel de walk_expr (bloc migrable vers
 * un acteur sans capturer de mémoire). Le noeud BLOCK_LIT reçoit
 * op = param_count et ival = local_count (taille du frame d'exécution
 * posée par l'évaluateur). */
static bool resolve_block_lit(SpResolver *r, SpNodeId bl,
                              int32_t owner_class, size_t depth)
{
    SpAstNode *bn = node_at(r, bl);
    SpNodeId c;
    uint32_t *param_syms = NULL;
    size_t param_count = 0;
    size_t param_cap = 0;
    uint32_t *local_syms = NULL;
    size_t local_count = 0;
    size_t local_cap = 0;
    SpScope sc;
    SpNodeId body = SP_NODE_INVALID;

    if (r->failed) {
        return false;
    }
    if (bn == NULL || bn->kind != SP_NODE_BLOCK_LIT) {
        fail_at(r, SP_ERR_INTERNAL, 0, 0, "litteral de bloc illisible");
        return false;
    }
    if (depth > SP_MAX_SYNTAX_DEPTH) {
        fail_node(r, SP_ERR_LIMIT, bn,
                  "bloc trop profond (limite %zu)", SP_MAX_SYNTAX_DEPTH);
        return false;
    }
    /* paramètres (enfants PARAM, ordre source, sans doublon) */
    for (c = first_child( bn); c != SP_NODE_INVALID;
         c = next_child(r, bn, c)) {
        SpAstNode *cn = node_at(r, c);
        uint32_t sym = 0;
        size_t j;

        if (r->failed) {
            return false;
        }
        if (cn == NULL) {
            return false;
        }
        if (cn->kind == SP_NODE_PARAM) {
            if (!intern_name(r, cn, &sym)) {
                return false;
            }
            for (j = 0; j < param_count; j++) {
                if (param_syms[j] == sym) {
                    char pb[33];

                    sym_of(r->prog, sym, pb, sizeof(pb));
                    fail_node(r, SP_ERR_RESOLVE, cn,
                              "parametre de bloc '%s' duplique", pb);
                    return false;
                }
            }
            if (!push_local(r, &param_syms, &param_count, &param_cap,
                            sym, cn)) {
                return false;
            }
        } else if (cn->kind == SP_NODE_BLOCK) {
            body = c;
        }
    }
    if (body == SP_NODE_INVALID) {
        fail_node(r, SP_ERR_INTERNAL, bn, "bloc sans corps");
        return false;
    }
    /* locales internes au corps uniquement (collect_assigned ne descend
     * pas dans les BLOCK_LIT imbriqués) */
    if (!collect_assigned(r, body, &local_syms, &local_count, &local_cap,
                          0)) {
        return false;
    }
    sc.param_syms = param_syms;
    sc.param_count = param_count;
    sc.local_syms = local_syms;
    sc.local_count = local_count;
    sc.local_offset = param_count;
    bn->op = (uint32_t)param_count;
    bn->ival = (int64_t)local_count;
    /* corps : in_method = false et in_block = true -> return/break/next
     * refusés (aucun flux de contrôle ne sort d'un bloc) */
    return walk_block(r, body, &sc, owner_class, false, 0, depth + 1,
                      true);
}

int32_t sp_resolve_find_method(const SpProgram *p, int32_t klass,
                               uint32_t name, int32_t *def_class)
{
    int32_t c;
    size_t guard;

    if (p == NULL || klass < 0 || (size_t)klass >= p->class_count) {
        return -1;
    }
    c = klass;
    for (guard = 0; guard <= p->class_count && c >= 0; guard++) {
        const SpClassInfo *ci = &p->classes[(size_t)c];
        size_t m;

        for (m = 0; m < ci->method_count; m++) {
            const SpMethodInfo *mi =
                &p->methods[ci->method_first + m];

            if (mi->name == name) {
                if (def_class != NULL) {
                    *def_class = c;
                }
                return (int32_t)(ci->method_first + m);
            }
        }
        if (ci->super < 0) {
            break;
        }
        c = ci->super;
    }
    return -1;
}

/* La première définition ancêtre de `name` qui porte des contrats
 * require/ensure (même au-delà d'une redéfinition intermédiaire sans
 * contrat) impose son arité : *ancestor_params la reçoit. */
static bool ancestor_contract_arity(SpResolver *r, int32_t owner,
                                    uint32_t name,
                                    size_t *ancestor_params)
{
    const SpClassInfo *ci;
    int32_t sup;

    if (owner < 0 || (size_t)owner >= r->prog->class_count) {
        return false;
    }
    ci = &r->prog->classes[(size_t)owner];
    sup = ci->super;
    while (sup >= 0) {
        const SpClassInfo *sc = &r->prog->classes[(size_t)sup];
        size_t m;

        for (m = 0; m < sc->method_count; m++) {
            const SpMethodInfo *ami =
                &r->prog->methods[sc->method_first + m];
            SpAstNode *mn;
            SpNodeId k;
            bool has = false;

            if (ami->name != name) {
                continue;
            }
            mn = node_at(r, ami->node);
            if (mn == NULL) {
                return false;
            }
            for (k = first_child( mn); k != SP_NODE_INVALID;
                 k = next_child(r, mn, k)) {
                SpAstNode *kn = node_at(r, k);

                if (r->failed) {
                    return false;
                }
                if (kn != NULL && kn->kind == SP_NODE_CONTRACT &&
                    (kn->op == (uint32_t)SP_TOK_KW_REQUIRE ||
                     kn->op == (uint32_t)SP_TOK_KW_ENSURE)) {
                    has = true;
                    break;
                }
            }
            if (has) {
                /* la première définition qui porte des contrats (même
                 * au-delà d'une redéfinition intermédiaire sans
                 * contrat) impose son arité positionnelle : c'est
                 * elle que la redéfinition hérite (docs/contracts.md
                 * §1). */
                *ancestor_params = ami->param_count;
                return true;
            }
        }
        sup = sc->super;
    }
    return false;
}

static bool resolve_method_body(SpResolver *r, int32_t owner,
                                SpNodeId mnode, uint32_t name_sym,
                                size_t slot)
{
    SpAstNode *mn = node_at(r, mnode);
    SpMethodInfo mi;
    uint32_t *param_syms = NULL;
    uint32_t *local_syms = NULL;
    size_t param_count = 0;
    size_t assigned_count = 0;
    size_t local_cap = 0;
    SpScope sc;
    SpNodeId k;
    bool in_initialize;
    char nb[33];

    if (mn == NULL) {
        return false;
    }
    memset(&mi, 0, sizeof(mi));
    sym_of(r->prog, name_sym, nb, sizeof(nb));
    in_initialize = is_initialize(mn);
    mi.name = name_sym;
    mi.owner = owner;
    mi.node = mnode;
    mi.ast = r->ast; /* CP-74 */

    /* paramètres (enfants PARAM, ordre source) */
    for (k = first_child( mn); k != SP_NODE_INVALID;
         k = next_child(r, mn, k)) {
        SpAstNode *kn = node_at(r, k);

        if (r->failed) {
            return false;
        }
        if (kn == NULL || kn->kind != SP_NODE_PARAM) {
            continue;
        }
        param_count++;
    }
    mi.param_count = param_count;
    param_syms = sp_arena_alloc_array(r->arena, param_count > 0
                                                     ? param_count
                                                     : 1,
                                      sizeof(uint32_t));
    if (param_syms == NULL) {
        fail_node(r, SP_ERR_OUT_OF_MEMORY, mn,
                  "arene saturee (parametres)");
        return false;
    }
    {
        size_t pi = 0;

        for (k = first_child( mn); k != SP_NODE_INVALID;
             k = next_child(r, mn, k)) {
            SpAstNode *kn = node_at(r, k);
            uint32_t psym = 0;
            size_t j;

            if (r->failed) {
                return false;
            }
            if (kn == NULL || kn->kind != SP_NODE_PARAM) {
                continue;
            }
            if (!intern_name(r, kn, &psym)) {
                return false;
            }
            for (j = 0; j < pi; j++) {
                if (param_syms[j] == psym) {
                    char pb[33];

                    sym_of(r->prog, psym, pb, sizeof(pb));
                    fail_node(r, SP_ERR_RESOLVE, kn,
                              "parametre '%s' duplique", pb);
                    return false;
                }
            }
            param_syms[pi++] = psym;
        }
    }

    /* locales : tableau à croissance dynamique (une affectation
     * imbriquée dans une seule instruction peut en déclarer
     * plusieurs) */
    for (k = first_child( mn); k != SP_NODE_INVALID;
         k = next_child(r, mn, k)) {
        SpAstNode *kn = node_at(r, k);

        if (r->failed) {
            return false;
        }
        if (kn == NULL || kn->kind == SP_NODE_PARAM ||
            kn->kind == SP_NODE_CONTRACT) {
            continue;
        }
        if (!collect_assigned(r, k, &local_syms, &assigned_count,
                              &local_cap, 0)) {
            return false;
        }
        if (r->failed) {
            return false;
        }
    }
    mi.local_count = assigned_count;
    sc.param_syms = param_syms;
    sc.param_count = mi.param_count;
    sc.local_syms = local_syms;
    sc.local_count = assigned_count;
    sc.local_offset = mi.param_count;

    /* arité héritée : l'ancêtre le plus proche avec contrats impose la
     * même arité positionnelle (docs/contracts.md §1) */
    {
        size_t ancestor_params = 0;

        if (ancestor_contract_arity(r, owner, name_sym,
                                    &ancestor_params) &&
            ancestor_params != mi.param_count) {
            fail_node(r, SP_ERR_RESOLVE, mn,
                      "methode '%s' : arite %zu, l'ancetre en impose "
                      "%zu (contrats herites)",
                      nb, mi.param_count, ancestor_params);
            return false;
        }
    }

    /* contrats puis corps, dans l'ordre source ; `result` est interdit
     * partout dans initialize (contrat ou corps) */
    for (k = first_child( mn); k != SP_NODE_INVALID;
         k = next_child(r, mn, k)) {
        SpAstNode *kn = node_at(r, k);

        if (r->failed) {
            return false;
        }
        if (kn == NULL) {
            return false;
        }
        if (kn->kind == SP_NODE_CONTRACT) {
            /* check_contract_clause refuse `result` dans tout
             * initialize (allow_result = is_ensure && !in_initialize)
             * et walk_stmt refuse un `result` nu dans le corps. */
            if (!check_contract_clause(r, k, &sc, in_initialize)) {
                return false;
            }
        } else if (kn->kind != SP_NODE_PARAM) {
            if (!walk_stmt(r, k, &sc, owner, true, 0, 0, false)) {
                return false;
            }
            if (r->failed) {
                return false;
            }
        }
    }
    if (r->failed) {
        return false;
    }
    /* met à jour l'entrée pré-enregistrée (placeholder de la passe 1) */
    r->prog->methods[slot].param_count = mi.param_count;
    r->prog->methods[slot].local_count = mi.local_count;
    /* CP-80 : inférence de types par slot (--infer) */
    if (g_infer) {
        size_t ns = mi.param_count + mi.local_count;
        uint8_t *st = sp_arena_alloc_array(r->arena, ns > 0 ? ns : 1,
                                           sizeof(uint8_t));

        if (st == NULL) {
            fail_node(r, SP_ERR_OUT_OF_MEMORY, mn,
                      "arene saturee (infer slot_types)");
            return false;
        }
        memset(st, SP_ST_UNK, ns);
        infer_pass(r, mnode, st, ns);
        infer_pass(r, mnode, st, ns);
        r->prog->methods[slot].slot_types = st;
    }
    return true;
}

/* CP-80 : type statique d'une expression (inférence locale). */
static uint8_t static_type(SpResolver *r, SpNodeId id, const uint8_t *st,
                           size_t ns)
{
    SpAstNode *n = node_at(r, id);

    if (n == NULL) {
        return SP_ST_OTHER;
    }
    switch (n->kind) {
    case SP_NODE_INT_LIT:
        return SP_ST_INT;
    case SP_NODE_FLOAT_LIT:
        return SP_ST_DBL;
    case SP_NODE_DEC_LIT:
        return SP_ST_DEC;
    case SP_NODE_STR_LIT:
        return SP_ST_STR;
    case SP_NODE_NAME:
        if ((n->op == (uint32_t)SP_RSLT_LOCAL ||
             n->op == (uint32_t)SP_RSLT_PARAM) && (size_t)n->ival < ns) {
            uint8_t t = st[n->ival];

            return t == SP_ST_UNK ? SP_ST_OTHER : t;
        }
        return SP_ST_OTHER;
    case SP_NODE_UNARY:
        return static_type(r, n->first_child, st, ns);
    case SP_NODE_BINARY: {
        uint8_t a = static_type(r, n->first_child, st, ns);
        SpNodeId bid = n->first_child;
        uint8_t b = static_type(r, node_at(r, bid)->next_sibling, st, ns);

        if (a == SP_ST_OTHER || b == SP_ST_OTHER) {
            return SP_ST_OTHER;
        }
        if (a == SP_ST_DEC || b == SP_ST_DEC) {
            return SP_ST_DEC;
        }
        if (a == SP_ST_DBL || b == SP_ST_DBL) {
            return SP_ST_DBL;
        }
        return SP_ST_INT;
    }
    case SP_NODE_METHOD_CALL:
        if ((n->text_len == 6 && memcmp(n->text, "length", 6) == 0) ||
            (n->text_len == 4 && memcmp(n->text, "size", 4) == 0)) {
            return SP_ST_INT;
        }
        return SP_ST_OTHER;
    default:
        return SP_ST_OTHER;
    }
}

static void infer_pass(SpResolver *r, SpNodeId id, uint8_t *st, size_t ns)
{
    SpAstNode *n = node_at(r, id);
    SpNodeId k;

    if (n == NULL) {
        return;
    }
    if (n->kind == SP_NODE_ASSIGN) {
        SpAstNode *t = node_at(r, n->first_child);
        SpNodeId vid = n->first_child;

        if (t != NULL && t->kind == SP_NODE_NAME &&
            (t->op == (uint32_t)SP_RSLT_LOCAL ||
             t->op == (uint32_t)SP_RSLT_PARAM) && (size_t)t->ival < ns) {
            uint8_t vt = static_type(r, node_at(r, vid)->next_sibling, st,
                                     ns);
            uint8_t cur = st[t->ival];

            if (cur == SP_ST_UNK) {
                st[t->ival] = vt;
            } else if (cur == SP_ST_OTHER || vt == SP_ST_OTHER) {
                st[t->ival] = SP_ST_OTHER;
            } else if (cur != vt) {
                if (cur == SP_ST_STR || vt == SP_ST_STR) {
                    st[t->ival] = SP_ST_OTHER;
                } else {
                    /* conflit numérique -> promotion la plus large */
                    uint8_t rank[6] = {0, 1, 3, 4, 0, 0};

                    st[t->ival] = rank[cur] > rank[vt] ? cur : vt;
                }
            }
        }
    }
    for (k = n->first_child; k != SP_NODE_INVALID;
         k = node_at(r, k)->next_sibling) {
        infer_pass(r, k, st, ns);
    }
}

/* ---------------------------------------------------------------- */
/* Corps de classe + code de niveau programme                        */
/* ---------------------------------------------------------------- */

static bool resolve_class_body(SpResolver *r, size_t ci_index)
{
    SpClassInfo *ci = &r->prog->classes[ci_index];
    SpAstNode *cn = node_at(r, ci->node);
    SpNodeId k;

    if (cn == NULL) {
        return false;
    }
    ci->method_first = r->prog->method_count;
    /* passe 1 : enregistrer tous les noms de méthodes de la classe
     * (unicité + placeholders), pour autoriser les références avant
     * entre méthodes de la même classe (helper défini plus bas) */
    for (k = first_child( cn); k != SP_NODE_INVALID;
         k = next_child(r, cn, k)) {
        SpAstNode *kn = node_at(r, k);
        uint32_t sym = 0;
        SpMethodInfo placeholder;
        const SpClassInfo *cichk;
        size_t m;
        char nb2[33];

        if (r->failed) {
            return false;
        }
        if (kn == NULL || kn->kind != SP_NODE_METHOD_DEF) {
            continue;
        }
        if (!intern_name(r, kn, &sym)) {
            return false;
        }
        cichk = &r->prog->classes[ci_index];
        for (m = 0; m < cichk->method_count; m++) {
            if (r->prog->methods[cichk->method_first + m].name == sym) {
                sym_of(r->prog, sym, nb2, sizeof(nb2));
                fail_node(r, SP_ERR_RESOLVE, kn,
                          "methode '%s' deja definie dans la classe",
                          nb2);
                return false;
            }
        }
        memset(&placeholder, 0, sizeof(placeholder));
        placeholder.name = sym;
        placeholder.owner = (int32_t)ci_index;
        placeholder.node = k;
        placeholder.ast = r->ast; /* CP-74 */
        if (!push_semantic(r, r->prog->method_count, &r->mcap,
                           sizeof(SpMethodInfo), "methodes",
                           (void **)&r->prog->methods,
                           &placeholder)) {
            return false;
        }
        r->prog->method_count++;
        ci->method_count++;
    }
    /* passe 2 : corps, contrats, locales (les cibles des appels nus
     * existent désormais toutes) */
    {
        size_t slot = ci->method_first;

        for (k = first_child( cn); k != SP_NODE_INVALID;
             k = next_child(r, cn, k)) {
            SpAstNode *kn = node_at(r, k);

            if (r->failed) {
                return false;
            }
            if (kn == NULL || kn->kind != SP_NODE_METHOD_DEF) {
                continue;
            }
            if (!resolve_method_body(r, (int32_t)ci_index, k,
                                     r->prog->methods[slot].name,
                                     slot)) {
                return false;
            }
            slot++;
        }
    }
    return true;
}

/* Locales de premier niveau : une passe de collecte sur toutes les
 * instructions, puis résolution (portée programme entière). */
static bool resolve_top_level(SpResolver *r, SpNodeId program)
{
    SpAstNode *prog = node_at(r, program);
    uint32_t *local_syms = NULL;
    size_t local_cap = 0;
    size_t assigned_count = 0;
    SpScope sc;
    SpNodeId c;

    if (prog == NULL) {
        return false;
    }
    /* les corps de classes d'abord (les classes précèdent le code) */
    for (c = first_child( prog); c != SP_NODE_INVALID;
         c = next_child(r, prog, c)) {
        SpAstNode *cn = node_at(r, c);

        if (r->failed) {
            return false;
        }
        if (cn == NULL) {
            return false;
        }
        if (cn->kind == SP_NODE_CLASS_DEF) {
            uint32_t sym = 0;
            int32_t idx;

            if (!intern_name(r, cn, &sym)) {
                return false;
            }
            idx = sp_resolve_class_by_name(r->prog, sym);
            if (idx < 0) {
                fail_node(r, SP_ERR_INTERNAL, cn,
                          "classe non enregistree (interne)");
                return false;
            }
            if (!resolve_class_body(r, (size_t)idx)) {
                return false;
            }
            continue;
        }
    }
    /* collecte des locales de premier niveau (croissance dynamique) */
    for (c = first_child( prog); c != SP_NODE_INVALID;
         c = next_child(r, prog, c)) {
        SpAstNode *cn = node_at(r, c);

        if (r->failed) {
            return false;
        }
        if (cn == NULL || cn->kind == SP_NODE_CLASS_DEF) {
            continue;
        }
        if (!collect_assigned(r, c, &local_syms, &assigned_count,
                              &local_cap, 0)) {
            return false;
        }
        if (r->failed) {
            return false;
        }
    }
    sc.param_syms = NULL;
    sc.param_count = 0;
    sc.local_offset = 0;
    sc.local_syms = local_syms;
    sc.local_count = assigned_count;
    /* CP-74 : max, pas écrasement — un fichier require résolu avant le
     * programme principal ne doit pas réduire le frame racine. */
    if (assigned_count > r->prog->top_local_count) {
        r->prog->top_local_count = assigned_count; /* frame racine CP-08 */
    }
    /* résolution des instructions de premier niveau */
    for (c = first_child( prog); c != SP_NODE_INVALID;
         c = next_child(r, prog, c)) {
        SpAstNode *cn = node_at(r, c);

        if (r->failed) {
            return false;
        }
        if (cn == NULL || cn->kind == SP_NODE_CLASS_DEF) {
            continue;
        }
        if (!walk_stmt(r, c, &sc, -1, false, 0, 0, false)) {
            return false;
        }
        if (r->failed) {
            return false;
        }
    }
    return !r->failed;
}

/* ---------------------------------------------------------------- */
/* Entrée                                                            */
/* ---------------------------------------------------------------- */

int32_t sp_resolve_class_by_name(const SpProgram *p, uint32_t name)
{
    size_t i;

    if (p == NULL) {
        return -1;
    }
    for (i = 0; i < p->class_count; i++) {
        if (p->classes[i].name == name) {
            return (int32_t)i;
        }
    }
    return -1;
}

bool sp_resolve(SpArena *arena, SpDiag *diag, SpAst *ast,
                SpNodeId program, SpProgram *out)
{
    SpResolver r;
    SpProgram tmp;
    const SpAstNode *prog;

    if (out == NULL) {
        return false;
    }
    memset(&tmp, 0, sizeof(tmp));
    if (arena == NULL || diag == NULL || ast == NULL ||
        !sp_intern_init(&tmp.names)) {
        return false;
    }
    memset(&r, 0, sizeof(r));
    r.arena = arena;
    r.diag = diag;
    r.ast = ast;
    r.prog = &tmp; /* publié seulement après succès complet */
    prog = sp_ast_get(ast, program);
    if (prog == NULL || prog->kind != SP_NODE_PROGRAM) {
        fail_at(&r, SP_ERR_INTERNAL, 0, 0,
                "programme absent ou invalide");
        return false;
    }
    tmp.program_node = program;
    if (!register_classes(&r, program) || r.failed) {
        return false;
    }
    if (!resolve_top_level(&r, program)) {
        return false;
    }
    if (r.failed) {
        return false;
    }
    *out = tmp;
    return true;
}

/* CP-74 (require) : résout un fichier supplémentaire DANS le
 * SpProgram existant (internage partagé, classes/méthodes ajoutées en
 * fin de table). program_node est restauré après l'appel. */
bool sp_resolve_into(SpArena *arena, SpDiag *diag, SpAst *ast,
                     SpNodeId program, SpProgram *prog)
{
    SpResolver r;
    SpNodeId saved;
    const SpAstNode *pn;

    if (arena == NULL || diag == NULL || ast == NULL || prog == NULL) {
        return false;
    }
    pn = sp_ast_get(ast, program);
    if (pn == NULL || pn->kind != SP_NODE_PROGRAM) {
        return false;
    }
    memset(&r, 0, sizeof(r));
    r.arena = arena;
    r.diag = diag;
    r.ast = ast;
    r.prog = prog;
    /* CP-74 : capacités de croissance calées sur l'existant (append) */
    if (prog->class_cap < prog->class_count) {
        prog->class_cap = prog->class_count;
    }
    if (prog->invariant_cap < prog->invariant_count) {
        prog->invariant_cap = prog->invariant_count;
    }
    r.mcap = prog->method_count;
    saved = prog->program_node;
    prog->program_node = program;
    if (!register_classes(&r, program) || r.failed) {
        prog->program_node = saved;
        return false;
    }
    if (!resolve_top_level(&r, program) || r.failed) {
        prog->program_node = saved;
        return false;
    }
    prog->program_node = saved;
    return true;
}
