/* parser.c — descente récursive + précédence -> AST (CP-06).
 * Voir parser.h pour les décisions et la politique d'erreurs. */
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>

#include "parser.h"

#include "decimal.h"

/* ---------------------------------------------------------------- */
/* Gestion des tokens                                                */
/* ---------------------------------------------------------------- */

/* Consomme le token courant. À EOF, `cur` reste EOF (terminal, jamais
 * dépassé : garantis l'absence de boucle infinie dans le parser). */
static bool advance(SpParser *p)
{
    if (p->failed) {
        return false;
    }
    if (p->cur.kind == SP_TOK_EOF) {
        return true;
    }
    p->end_off = p->cur.offset + p->cur.len;
    if (p->has_pending) {
        p->cur = p->pending;
        p->has_pending = false;
        return true;
    }
    if (!sp_lexer_next(&p->lx, &p->cur)) {
        p->failed = true;
        return false;
    }
    return true;
}

/* Un token d'avance (pour distinguer `label:` d'une expression). */
static bool peek1(SpParser *p, SpToken *out)
{
    if (p->failed) {
        return false;
    }
    if (!p->has_pending) {
        if (!sp_lexer_next(&p->lx, &p->pending)) {
            p->failed = true;
            return false;
        }
        p->has_pending = true;
    }
    *out = p->pending;
    return true;
}

static const char *tok_desc(const SpToken *t)
{
    return (t->kind == SP_TOK_EOF) ? "fin de fichier"
                                   : sp_token_kind_name(t->kind);
}

/* ---------------------------------------------------------------- */
/* Diagnostics                                                       */
/* ---------------------------------------------------------------- */

static void fail(SpParser *p, SpErrorCode code, const SpToken *tok,
                 const char *fmt, ...)
{
    va_list ap;

    if (p->failed) {
        return;
    }
    p->failed = true;
    va_start(ap, fmt);
    sp_diag_set_v(p->diag, code, tok->line, tok->col, fmt, ap);
    va_end(ap);
}

/* ---------------------------------------------------------------- */
/* Fabrique de noeuds                                                */
/* ---------------------------------------------------------------- */

static SpNodeId node_new(SpParser *p, SpNodeKind kind, const SpToken *t)
{
    SpNodeId id = sp_ast_new(p->ast, kind, t->line, t->col, t->offset);

    if (id == SP_NODE_INVALID && !p->failed) {
        if (sp_ast_node_count(p->ast) >= SP_MAX_NODES) {
            fail(p, SP_ERR_LIMIT, t, "limite de noeuds AST atteinte");
        } else {
            fail(p, SP_ERR_OUT_OF_MEMORY, t,
                 "arene saturee pendant le parsing");
        }
    }
    return id;
}

/* Fige le span : fin = fin du dernier token consommé. */
static void finish(SpParser *p, SpNodeId id, size_t start_off)
{
    if (p->end_off >= start_off) {
        sp_ast_set_len(p->ast, id, p->end_off - start_off);
    }
}

static bool add_kid(SpParser *p, SpNodeId parent, SpNodeId child,
                    const SpToken *tok)
{
    if (child == SP_NODE_INVALID) {
        return false;
    }
    if (!sp_ast_add_child(p->ast, parent, child)) {
        if (!p->failed) {
            fail(p, SP_ERR_INTERNAL, tok, "ajout d'enfant impossible");
        }
        return false;
    }
    return true;
}

static void set_name(SpParser *p, SpNodeId id, const SpToken *t)
{
    sp_ast_set_text(p->ast, id, p->lx.src + t->offset, t->len);
}

/* `super` est un mot réservé sans production (docs/grammar.md §7) mais
 * n'a pas de token dédié : l'enum du lexer (gelé en CP-05) n'en contient
 * pas. Refus explicite partout où un identifiant est consommé comme nom
 * (expression, méthode, paramètre, label, appel pointé). */
static bool name_reserved(SpParser *p, const SpToken *t)
{
    if (t->kind == SP_TOK_IDENT && t->len == 5 &&
        memcmp(p->lx.src + t->offset, "super", 5) == 0) {
        fail(p, SP_ERR_SYNTAX, t, "mot reserve 'super' sans production");
        return true;
    }
    return false;
}

/* Profondeur syntaxique : chaque niveau de descente récursive
 * consomme un crédit ; dépassement -> SP_ERR_LIMIT (jamais un stack
 * overflow, porte de sortie CP-06). */
static bool enter(SpParser *p)
{
    if (p->failed) {
        return false;
    }
    p->depth++;
    if (p->depth > SP_MAX_SYNTAX_DEPTH) {
        fail(p, SP_ERR_LIMIT, &p->cur,
             "profondeur syntaxique maximale atteinte");
        return false;
    }
    return true;
}

static void leave(SpParser *p)
{
    if (p->depth > 0) {
        p->depth--;
    }
}

/* Un littéral de magnitude 2^63 (SP_NODEFLAG_PEND) ne peut être ancré
 * que par un moins unaire direct ; tout autre ancrage -> erreur
 * SP_ERR_INTEGER_OVERFLOW (docs/grammar.md §5). Le diagnostic pointe
 * le littéral lui-même (et non le token qui le suit). */
static bool check_pending(SpParser *p, SpNodeId e)
{
    SpAstNode *n;

    if (e == SP_NODE_INVALID || p->failed) {
        return false;
    }
    n = sp_ast_get(p->ast, e);
    if (n != NULL && n->kind == SP_NODE_INT_LIT &&
        (n->flags & (uint8_t)SP_NODEFLAG_PEND) != 0) {
        SpToken at;

        at.kind = SP_TOK_INTEGER;
        at.line = n->line;
        at.col = n->col;
        at.offset = n->offset;
        at.len = n->len;
        at.text = NULL;
        at.text_len = 0;
        fail(p, SP_ERR_INTEGER_OVERFLOW, &at,
             "litteral 9223372036854775808 hors moins unaire");
        return false;
    }
    return true;
}

/* ---------------------------------------------------------------- */
/* Expressions                                                       */
/* ---------------------------------------------------------------- */

/* Convertit la magnitude décimale (sans `_`) avec le plafond 2^63 :
 * au-delà -> SP_ERR_INTEGER_OVERFLOW ; exactement 2^63 -> noeud en
 * attente d'un moins unaire. */
static SpNodeId parse_int_tok(SpParser *p, const SpToken *t)
{
    const uint64_t limit = 9223372036854775808ULL; /* 2^63 */
    uint64_t v = 0;
    size_t i;
    SpNodeId id;

    for (i = 0; i < t->text_len; i++) {
        unsigned d = (unsigned)(t->text[i] - '0');

        if (v > limit / 10 ||
            (v == limit / 10 && (uint64_t)d > limit % 10)) {
            fail(p, SP_ERR_INTEGER_OVERFLOW, t,
                 "litteral entier trop grand pour int64_t");
            return SP_NODE_INVALID;
        }
        v = v * 10 + d;
    }
    id = node_new(p, SP_NODE_INT_LIT, t);
    if (id == SP_NODE_INVALID) {
        return SP_NODE_INVALID;
    }
    if (v == limit) {
        SpAstNode *n = sp_ast_get(p->ast, id);

        n->flags |= (uint8_t)SP_NODEFLAG_PEND;
    } else {
        sp_ast_get(p->ast, id)->ival = (int64_t)v;
    }
    finish(p, id, t->offset);
    return id;
}

/* CP-48 — littéral décimal : texte "int.frac" (chiffres sans `_`).
 * mantissa = int * 10^9 + frac complétée à 9 chiffres, calculée en
 * __int128 puis validée contre int64. */
static SpNodeId parse_dec_tok(SpParser *p, const SpToken *t)
{
    __int128 v = 0;
    size_t i;
    size_t dot = t->text_len; /* position du '.' */
    SpNodeId id;

    for (i = 0; i < t->text_len; i++) {
        if (t->text[i] == '.') {
            dot = i;
            break;
        }
    }
    for (i = 0; i < t->text_len; i++) {
        if (i == dot) {
            continue;
        }
        v = v * 10 + (t->text[i] - '0');
    }
    /* complète la partie fractionnaire à 9 chiffres */
    {
        size_t frac = t->text_len - dot - 1;

        if (frac > SP_DEC_SCALE_DIGITS) {
            fail(p, SP_ERR_LIMIT, t,
                 "litteral decimal avec plus de %d chiffres apres la virgule",
                 SP_DEC_SCALE_DIGITS);
            return SP_NODE_INVALID;
        }
        while (frac < SP_DEC_SCALE_DIGITS) {
            v *= 10;
            frac++;
        }
    }
    if (v > (__int128)INT64_MAX) {
        fail(p, SP_ERR_INTEGER_OVERFLOW, t,
             "litteral decimal trop grand pour la mantissa int64");
        return SP_NODE_INVALID;
    }
    id = node_new(p, SP_NODE_DEC_LIT, t);
    if (id == SP_NODE_INVALID) {
        return SP_NODE_INVALID;
    }
    sp_ast_get(p->ast, id)->ival = (int64_t)v;
    finish(p, id, t->offset);
    return id;
}

/* CP-60 : littéral float (suffixe f ou exposant) -> IEEE 754 binary64
 * via strtod sur une copie NUL-terminée (le texte du token ne l'est
 * pas). */
static SpNodeId parse_float_tok(SpParser *p, const SpToken *t)
{
    /* Tampon borné (64 o) : un littéral binary64 tient en ~25 caractères.
     * Un tampon de SP_MAX_TOKEN_BYTES ici gonflerait la frame de
     * parse_primary (inlining à -O2) et épuiserait la pile sur les
     * imbrications profondes (test_depth_limit). */
    char buf[64 + 1];
    char *end = NULL;
    double d;
    SpNodeId id;

    if (t->text_len > 64) {
        fail(p, SP_ERR_LIMIT, t, "litteral float trop long");
        return SP_NODE_INVALID;
    }
    memcpy(buf, t->text, t->text_len);
    buf[t->text_len] = '\0';
    d = strtod(buf, &end);
    if (end == buf || *end != '\0') {
        fail(p, SP_ERR_SYNTAX, t, "litteral float invalide");
        return SP_NODE_INVALID;
    }
    id = node_new(p, SP_NODE_FLOAT_LIT, t);
    if (id == SP_NODE_INVALID) {
        return SP_NODE_INVALID;
    }
    sp_ast_get(p->ast, id)->fval = d;
    finish(p, id, t->offset);
    return id;
}

static SpNodeId parse_expr(SpParser *p);
static SpNodeId parse_statement(SpParser *p);
/* CP-23 — blocs (DISCOVERY.md §16) : déclarations anticipées. */
static SpNodeId parse_block_until(SpParser *p, const SpTokenKind *stops,
                                  size_t nstops);
static bool skip_newlines(SpParser *p);
static SpNodeId parse_block_lit(SpParser *p);
static bool attach_trailing_block(SpParser *p, SpNodeId call);

/* arg_list jusqu'au fermant (consommé). */
static bool parse_args(SpParser *p, SpNodeId owner, SpTokenKind close,
                       const SpToken *open)
{
    if (p->cur.kind == close) {
        return advance(p);
    }
    for (;;) {
        SpNodeId e;

        if (p->failed) {
            return false;
        }
        e = parse_expr(p);
        if (e == SP_NODE_INVALID || !check_pending(p, e)) {
            return false;
        }
        if (!add_kid(p, owner, e, open)) {
            return false;
        }
        if (p->cur.kind != SP_TOK_COMMA) {
            break;
        }
        if (!advance(p)) {
            return false;
        }
    }
    if (p->cur.kind != close) {
        fail(p, SP_ERR_SYNTAX, &p->cur, "'%s' attendu",
             sp_token_kind_name(close));
        return false;
    }
    return advance(p);
}

/* CP-23 — littéral de bloc : `{ |x, y| corps }`, `{ corps }` ou
 * `{|| corps }` (zéro paramètre). Le '{' courant est consommé ici.
 * Produit un noeud SP_NODE_BLOCK_LIT : enfants PARAM* (ordre source)
 * puis un unique BLOCK (corps). */
/* CP-49 — `{` en position d'expression : hash littéral si la première
 * paire contient `=>` (ou hash vide `{}`), bloc sinon. Scan spéculatif
 * avec restauration complète de l'état lexer/parser. */
static SpNodeId parse_brace_lit(SpParser *p)
{
    SpLexer saved_lx = p->lx;
    SpToken saved_cur = p->cur;
    SpToken saved_pend = p->pending;
    bool saved_has = p->has_pending;
    size_t saved_end = p->end_off;
    bool saved_failed = p->failed;
    SpDiag saved_diag = *p->diag;
    SpToken t = p->cur; /* '{' */
    SpNodeId id;

    if (!advance(p)) {
        return SP_NODE_INVALID;
    }
    if (!skip_newlines(p)) {
        return SP_NODE_INVALID;
    }
    if (p->cur.kind == SP_TOK_RBRACE) {
        /* `{}` : hash vide (convention Ruby) */
        if (!advance(p)) {
            return SP_NODE_INVALID;
        }
        id = node_new(p, SP_NODE_HASH_LIT, &t);
        if (id == SP_NODE_INVALID) {
            return SP_NODE_INVALID;
        }
        finish(p, id, t.offset);
        return id;
    }
    {
        SpNodeId key = parse_expr(p);

        if (key == SP_NODE_INVALID || !check_pending(p, key)) {
            goto restore_block;
        }
        if (p->cur.kind == SP_TOK_FATARROW) {
            /* littéral de hash : paires clé => valeur */
            id = node_new(p, SP_NODE_HASH_LIT, &t);
            if (id == SP_NODE_INVALID) {
                return SP_NODE_INVALID;
            }
            if (!advance(p)) { /* consomme '=>' */
                return SP_NODE_INVALID;
            }
            {
                SpNodeId val = parse_expr(p);

                if (val == SP_NODE_INVALID || !check_pending(p, val) ||
                    !add_kid(p, id, key, &t) || !add_kid(p, id, val, &t)) {
                    return SP_NODE_INVALID;
                }
            }
            for (;;) {
                if (!skip_newlines(p)) {
                    return SP_NODE_INVALID;
                }
                if (p->cur.kind != SP_TOK_COMMA) {
                    break;
                }
                if (!advance(p) || !skip_newlines(p)) {
                    return SP_NODE_INVALID;
                }
                {
                    SpNodeId k2 = parse_expr(p);
                    SpNodeId v2;

                    if (k2 == SP_NODE_INVALID || !check_pending(p, k2)) {
                        return SP_NODE_INVALID;
                    }
                    if (p->cur.kind != SP_TOK_FATARROW) {
                        fail(p, SP_ERR_SYNTAX, &p->cur,
                             "'=>' attendu dans un littéral de hash");
                        return SP_NODE_INVALID;
                    }
                    if (!advance(p)) {
                        return SP_NODE_INVALID;
                    }
                    v2 = parse_expr(p);
                    if (v2 == SP_NODE_INVALID || !check_pending(p, v2) ||
                        !add_kid(p, id, k2, &t) ||
                        !add_kid(p, id, v2, &t)) {
                        return SP_NODE_INVALID;
                    }
                }
            }
            if (!skip_newlines(p)) {
                return SP_NODE_INVALID;
            }
            if (p->cur.kind != SP_TOK_RBRACE) {
                fail(p, SP_ERR_SYNTAX, &p->cur,
                     "'}' attendu à la fin d'un littéral de hash");
                return SP_NODE_INVALID;
            }
            if (!advance(p)) {
                return SP_NODE_INVALID;
            }
            finish(p, id, t.offset);
            return id;
        }
    }
restore_block:
    /* pas un hash : restaurer et parser comme bloc (CP-23) */
    p->lx = saved_lx;
    p->cur = saved_cur;
    p->pending = saved_pend;
    p->has_pending = saved_has;
    p->end_off = saved_end;
    p->failed = saved_failed;
    *p->diag = saved_diag;
    return parse_block_lit(p);
}

static SpNodeId parse_block_lit(SpParser *p)
{
    SpToken t = p->cur; /* '{' */
    SpNodeId id;

    if (!advance(p)) {
        return SP_NODE_INVALID;
    }
    id = node_new(p, SP_NODE_BLOCK_LIT, &t);
    if (id == SP_NODE_INVALID) {
        return SP_NODE_INVALID;
    }
    if (p->cur.kind == SP_TOK_PIPE) {
        if (!advance(p)) {
            return SP_NODE_INVALID;
        }
        if (p->cur.kind != SP_TOK_PIPE) {
            for (;;) {
                SpToken name;
                SpNodeId pn;

                if (p->cur.kind != SP_TOK_IDENT) {
                    fail(p, SP_ERR_SYNTAX, &p->cur,
                         "nom de parametre de bloc attendu");
                    return SP_NODE_INVALID;
                }
                name = p->cur;
                if (name_reserved(p, &name)) {
                    return SP_NODE_INVALID;
                }
                if (!advance(p)) {
                    return SP_NODE_INVALID;
                }
                pn = node_new(p, SP_NODE_PARAM, &name);
                if (pn == SP_NODE_INVALID) {
                    return SP_NODE_INVALID;
                }
                set_name(p, pn, &name);
                finish(p, pn, name.offset);
                if (!add_kid(p, id, pn, &name)) {
                    return SP_NODE_INVALID;
                }
                if (p->cur.kind != SP_TOK_COMMA) {
                    break;
                }
                if (!advance(p)) {
                    return SP_NODE_INVALID;
                }
            }
        }
        if (p->cur.kind != SP_TOK_PIPE) {
            fail(p, SP_ERR_SYNTAX, &p->cur,
                 "'|' fermant attendu apres les parametres du bloc");
            return SP_NODE_INVALID;
        }
        if (!advance(p)) {
            return SP_NODE_INVALID;
        }
    }
    if (!skip_newlines(p)) {
        return SP_NODE_INVALID;
    }
    {
        static const SpTokenKind stops[] = { SP_TOK_RBRACE };
        SpNodeId body = parse_block_until(p, stops, 1);

        if (body == SP_NODE_INVALID) {
            return SP_NODE_INVALID;
        }
        if (!add_kid(p, id, body, &t)) {
            return SP_NODE_INVALID;
        }
    }
    if (p->cur.kind != SP_TOK_RBRACE) {
        fail(p, SP_ERR_SYNTAX, &p->cur, "'}' attendu en fin de bloc");
        return SP_NODE_INVALID;
    }
    if (!advance(p)) {
        return SP_NODE_INVALID;
    }
    finish(p, id, t.offset);
    return id;
}

/* CP-23 — bloc attaché en fin d'appel : si le token courant est '{',
 * parse un littéral de bloc et le pose dans le champ `block` du noeud
 * d'appel (jamais dans la liste d'enfants). */
static bool attach_trailing_block(SpParser *p, SpNodeId call)
{
    if (p->cur.kind == SP_TOK_LBRACE) {
        SpNodeId bl = parse_block_lit(p);
        SpAstNode *n;

        if (bl == SP_NODE_INVALID) {
            return false;
        }
        n = sp_ast_get(p->ast, call);
        if (n == NULL) {
            fail(p, SP_ERR_INTERNAL, &p->cur, "table AST incoherente");
            return false;
        }
        n->block = bl;
    }
    return true;
}

static SpNodeId parse_primary(SpParser *p)
{
    SpToken t = p->cur;
    SpNodeId id;

    switch (t.kind) {
    case SP_TOK_LBRACE:
        /* CP-23 : littéral de bloc en position d'expression.
         * CP-49 : `{ "k" => v }` est un littéral de hash — désambiguation
         * par scan spéculatif (lookahead `=>`), restauration sinon. */
        return parse_brace_lit(p);
    case SP_TOK_INTEGER:
        if (!advance(p)) {
            return SP_NODE_INVALID;
        }
        return parse_int_tok(p, &t);
    case SP_TOK_DECIMAL: /* CP-48 : décimal fixe façon COBOL */
        if (!advance(p)) {
            return SP_NODE_INVALID;
        }
        return parse_dec_tok(p, &t);
    case SP_TOK_FLOAT: /* CP-60 : IEEE 754 binary64 */
        if (!advance(p)) {
            return SP_NODE_INVALID;
        }
        return parse_float_tok(p, &t);
    case SP_TOK_STRING:
        if (!advance(p)) {
            return SP_NODE_INVALID;
        }
        id = node_new(p, SP_NODE_STR_LIT, &t);
        if (id == SP_NODE_INVALID) {
            return SP_NODE_INVALID;
        }
        sp_ast_set_text(p->ast, id, t.text, t.text_len);
        finish(p, id, t.offset);
        return id;
    case SP_TOK_KW_NIL:
    case SP_TOK_KW_TRUE:
    case SP_TOK_KW_FALSE:
    case SP_TOK_KW_SELF: {
        SpNodeKind k = SP_NODE_NIL_LIT;

        if (t.kind == SP_TOK_KW_TRUE) {
            k = SP_NODE_TRUE_LIT;
        } else if (t.kind == SP_TOK_KW_FALSE) {
            k = SP_NODE_FALSE_LIT;
        } else if (t.kind == SP_TOK_KW_SELF) {
            k = SP_NODE_SELF;
        }
        if (!advance(p)) {
            return SP_NODE_INVALID;
        }
        id = node_new(p, k, &t);
        if (id == SP_NODE_INVALID) {
            return SP_NODE_INVALID;
        }
        finish(p, id, t.offset);
        return id;
    }
    case SP_TOK_KW_RESULT:
        if (!advance(p)) {
            return SP_NODE_INVALID;
        }
        id = node_new(p, SP_NODE_RESULT, &t);
        if (id == SP_NODE_INVALID) {
            return SP_NODE_INVALID;
        }
        finish(p, id, t.offset);
        return id;
    case SP_TOK_KW_OLD: {
        SpNodeId e;

        if (!advance(p)) {
            return SP_NODE_INVALID;
        }
        id = node_new(p, SP_NODE_OLD, &t);
        if (id == SP_NODE_INVALID) {
            return SP_NODE_INVALID;
        }
        if (p->cur.kind != SP_TOK_LPAREN) {
            fail(p, SP_ERR_SYNTAX, &p->cur,
                 "'(' attendu apres old");
            return SP_NODE_INVALID;
        }
        if (!advance(p)) {
            return SP_NODE_INVALID;
        }
        e = parse_expr(p);
        if (e == SP_NODE_INVALID || !check_pending(p, e)) {
            return SP_NODE_INVALID;
        }
        if (!add_kid(p, id, e, &t)) {
            return SP_NODE_INVALID;
        }
        if (p->cur.kind != SP_TOK_RPAREN) {
            fail(p, SP_ERR_SYNTAX, &p->cur, "')' attendu apres old(...)");
            return SP_NODE_INVALID;
        }
        if (!advance(p)) {
            return SP_NODE_INVALID;
        }
        finish(p, id, t.offset);
        return id;
    }
    case SP_TOK_IVAR:
    case SP_TOK_CLASS_NAME:
        if (!advance(p)) {
            return SP_NODE_INVALID;
        }
        id = node_new(p, (t.kind == SP_TOK_IVAR) ? SP_NODE_IVAR_REF
                                                 : SP_NODE_CLASS_REF,
                       &t);
        if (id == SP_NODE_INVALID) {
            return SP_NODE_INVALID;
        }
        set_name(p, id, &t);
        finish(p, id, t.offset);
        return id;
    case SP_TOK_IDENT:
        if (name_reserved(p, &t)) {
            return SP_NODE_INVALID;
        }
        if (!advance(p)) {
            return SP_NODE_INVALID;
        }
        if (p->cur.kind == SP_TOK_LPAREN) {
            /* appel explicite name(args) */
            if (!advance(p)) {
                return SP_NODE_INVALID;
            }
            id = node_new(p, SP_NODE_CALL, &t);
            if (id == SP_NODE_INVALID) {
                return SP_NODE_INVALID;
            }
            set_name(p, id, &t);
            if (!parse_args(p, id, SP_TOK_RPAREN, &t)) {
                return SP_NODE_INVALID;
            }
        } else if (p->cur.kind == SP_TOK_LBRACE) {
            /* CP-23 : `m { ... }` = appel zéro argument avec bloc
             * attaché (et non une référence nue suivie d'un bloc). */
            id = node_new(p, SP_NODE_CALL, &t);
            if (id == SP_NODE_INVALID) {
                return SP_NODE_INVALID;
            }
            set_name(p, id, &t);
        } else {
            id = node_new(p, SP_NODE_NAME, &t);
            if (id == SP_NODE_INVALID) {
                return SP_NODE_INVALID;
            }
            set_name(p, id, &t);
        }
        finish(p, id, t.offset);
        /* CP-23 : bloc attaché en fin d'appel, ex. `m(args) { |x| }`. */
        if (!attach_trailing_block(p, id)) {
            return SP_NODE_INVALID;
        }
        return id;
    case SP_TOK_LPAREN: {
        /* parenthèses transparentes ; marque l'expression pour
         * l'interdiction de cible parenthésée (grammar.md §3). */
        SpNodeId e;

        if (!advance(p)) {
            return SP_NODE_INVALID;
        }
        e = parse_expr(p);
        if (e == SP_NODE_INVALID) {
            return SP_NODE_INVALID;
        }
        if (p->cur.kind != SP_TOK_RPAREN) {
            fail(p, SP_ERR_SYNTAX, &p->cur, "')' attendu");
            return SP_NODE_INVALID;
        }
        if (!advance(p)) {
            return SP_NODE_INVALID;
        }
        {
            SpAstNode *n = sp_ast_get(p->ast, e);

            if (n != NULL) {
                n->flags |= (uint8_t)SP_NODEFLAG_PAREN;
            }
        }
        return e;
    }
    case SP_TOK_LBRACKET: {
        /* littéral de tableau [a, b, c] ou [] */
        if (!advance(p)) {
            return SP_NODE_INVALID;
        }
        id = node_new(p, SP_NODE_ARRAY_LIT, &t);
        if (id == SP_NODE_INVALID) {
            return SP_NODE_INVALID;
        }
        if (!parse_args(p, id, SP_TOK_RBRACKET, &t)) {
            return SP_NODE_INVALID;
        }
        finish(p, id, t.offset);
        return id;
    }
    default:
        fail(p, SP_ERR_SYNTAX, &t, "expression attendue, %s trouve",
             tok_desc(&t));
        return SP_NODE_INVALID;
    }
}

static SpNodeId parse_postfix(SpParser *p)
{
    SpToken t = p->cur;
    SpNodeId e;

    if (!enter(p)) {
        return SP_NODE_INVALID;
    }
    e = parse_primary(p);
    while (!p->failed && e != SP_NODE_INVALID) {
        if (p->cur.kind == SP_TOK_LBRACKET) {
            SpToken lb = p->cur;
            SpNodeId idx;

            if (!check_pending(p, e)) {
                e = SP_NODE_INVALID;
                break;
            }
            if (!advance(p)) {
                e = SP_NODE_INVALID;
                break;
            }
            idx = parse_expr(p);
            if (idx == SP_NODE_INVALID ||
                !check_pending(p, idx)) {
                e = SP_NODE_INVALID;
                break;
            }
            if (p->cur.kind != SP_TOK_RBRACKET) {
                fail(p, SP_ERR_SYNTAX, &p->cur, "']' attendu");
                e = SP_NODE_INVALID;
                break;
            }
            if (!advance(p)) {
                e = SP_NODE_INVALID;
                break;
            }
            {
                SpNodeId n = node_new(p, SP_NODE_INDEX, &t);

                if (n == SP_NODE_INVALID ||
                    !add_kid(p, n, e, &t) || !add_kid(p, n, idx, &lb)) {
                    e = SP_NODE_INVALID;
                    break;
                }
                finish(p, n, t.offset);
                e = n;
            }
        } else if (p->cur.kind == SP_TOK_DOT) {
            SpToken dot = p->cur;
            SpToken mname;
            SpNodeId n;

            if (!advance(p)) {
                e = SP_NODE_INVALID;
                break;
            }
            if (p->cur.kind != SP_TOK_IDENT) {
                fail(p, SP_ERR_SYNTAX, &p->cur,
                     "nom de methode attendu apres '.'");
                e = SP_NODE_INVALID;
                break;
            }
            if (name_reserved(p, &p->cur)) {
                e = SP_NODE_INVALID;
                break;
            }
            mname = p->cur;
            if (!advance(p)) {
                e = SP_NODE_INVALID;
                break;
            }
            if (!check_pending(p, e)) {
                e = SP_NODE_INVALID;
                break;
            }
            n = node_new(p, SP_NODE_METHOD_CALL, &mname);
            if (n == SP_NODE_INVALID) {
                e = SP_NODE_INVALID;
                break;
            }
            set_name(p, n, &mname);
            if (!add_kid(p, n, e, &dot)) {
                e = SP_NODE_INVALID;
                break;
            }
            if (p->cur.kind == SP_TOK_LPAREN) {
                if (!advance(p)) {
                    e = SP_NODE_INVALID;
                    break;
                }
                if (!parse_args(p, n, SP_TOK_RPAREN, &mname)) {
                    e = SP_NODE_INVALID;
                    break;
                }
            }
            finish(p, n, t.offset);
            /* CP-23 : bloc attaché, ex. `a.each { |x| ... }` ou
             * `a.each() { |x| ... }`. */
            if (!attach_trailing_block(p, n)) {
                e = SP_NODE_INVALID;
                break;
            }
            e = n;
        } else {
            break;
        }
    }
    leave(p);
    return e;
}

static int bin_prec(SpTokenKind k)
{
    switch (k) {
    case SP_TOK_OR_OR:
        return 1;
    case SP_TOK_AND_AND:
        return 2;
    case SP_TOK_EQ:
    case SP_TOK_NEQ:
        return 3;
    case SP_TOK_LT:
    case SP_TOK_LE:
    case SP_TOK_GT:
    case SP_TOK_GE:
        return 4;
    case SP_TOK_PLUS:
    case SP_TOK_MINUS:
        return 5;
    case SP_TOK_STAR:
    case SP_TOK_SLASH:
    case SP_TOK_PERCENT:
        return 6;
    default:
        return 0;
    }
}

static SpNodeId make_unary(SpParser *p, const SpToken *t, SpTokenKind op,
                           SpNodeId operand)
{
    SpNodeId n = node_new(p, SP_NODE_UNARY, t);

    if (n == SP_NODE_INVALID) {
        return SP_NODE_INVALID;
    }
    sp_ast_get(p->ast, n)->op = (uint32_t)op;
    if (!add_kid(p, n, operand, t)) {
        return SP_NODE_INVALID;
    }
    finish(p, n, t->offset);
    return n;
}

static SpNodeId parse_unary(SpParser *p)
{
    SpToken t = p->cur;
    SpNodeId result;

    if (!enter(p)) {
        return SP_NODE_INVALID;
    }
    if (t.kind == SP_TOK_MINUS || t.kind == SP_TOK_BANG) {
        SpNodeId operand;

        if (!advance(p)) {
            leave(p);
            return SP_NODE_INVALID;
        }
        if (t.kind == SP_TOK_MINUS) {
            /* Pliage direct du cas unique `- 2^63` (grammar.md §5),
             * parenthésage transparent accepté : scan spéculatif
             * `- ( ( LIT ) )` — le `-` est déjà consommé — restauré
             * si le motif ne colle pas. */
            SpLexer saved_lx = p->lx;
            SpToken saved_cur = p->cur;
            SpToken saved_pend = p->pending;
            bool saved_has = p->has_pending;
            size_t saved_end = p->end_off;
            bool saved_failed = p->failed;
            SpDiag saved_diag = *p->diag;
            size_t parens = 0;

            while (p->cur.kind == SP_TOK_LPAREN && !p->failed) {
                parens++;
                if (!advance(p)) {
                    break;
                }
            }
            if (!p->failed && p->cur.kind == SP_TOK_INTEGER &&
                p->cur.text_len == 19 &&
                memcmp(p->cur.text, "9223372036854775808", 19) == 0) {
                SpToken lit = p->cur;

                if (advance(p)) {
                    bool closed = true;
                    size_t i;

                    for (i = 0; i < parens && closed; i++) {
                        if (p->cur.kind == SP_TOK_RPAREN) {
                            if (!advance(p)) {
                                closed = false;
                            }
                        } else {
                            closed = false;
                        }
                    }
                    /* un suffixe (index, appel) sur la constante
                     * retombe dans le chemin général (refus) */
                    if (closed && p->cur.kind != SP_TOK_DOT &&
                        p->cur.kind != SP_TOK_LBRACKET) {
                        SpNodeId n = node_new(p, SP_NODE_INT_LIT, &lit);

                        if (n == SP_NODE_INVALID) {
                            leave(p);
                            return SP_NODE_INVALID;
                        }
                        sp_ast_get(p->ast, n)->flags |=
                            (uint8_t)SP_NODEFLAG_FOLDED;
                        sp_ast_get(p->ast, n)->ival = INT64_MIN;
                        finish(p, n, lit.offset);
                        leave(p);
                        return n;
                    }
                }
            }
            /* motif non reconnu : restaure lexer et diagnostic */
            p->lx = saved_lx;
            p->cur = saved_cur;
            p->pending = saved_pend;
            p->has_pending = saved_has;
            p->end_off = saved_end;
            p->failed = saved_failed;
            *p->diag = saved_diag;

            operand = parse_unary(p);
            if (operand == SP_NODE_INVALID) {
                leave(p);
                return SP_NODE_INVALID;
            }
            {
                SpAstNode *on = sp_ast_get(p->ast, operand);

                if (on != NULL && on->kind == SP_NODE_INT_LIT &&
                    (on->flags & (uint8_t)SP_NODEFLAG_PEND) != 0) {
                    /* Pliage de secours (littéral directement sous
                     * le moins, sans parenthèse consommée ci-dessus).
                     * Inatteignable en pratique : le scan spéculatif
                     * traite déjà ce cas. */
                    on->flags &= (uint8_t)~SP_NODEFLAG_PEND;
                    on->flags |= (uint8_t)SP_NODEFLAG_FOLDED;
                    on->ival = INT64_MIN;
                    leave(p);
                    return operand;
                }
                if (on != NULL && on->kind == SP_NODE_INT_LIT &&
                    (on->flags & (uint8_t)SP_NODEFLAG_FOLDED) != 0) {
                    fail(p, SP_ERR_INTEGER_OVERFLOW, &t,
                         "double negation de 9223372036854775808");
                    leave(p);
                    return SP_NODE_INVALID;
                }
            }
            result = make_unary(p, &t, SP_TOK_MINUS, operand);
        } else {
            /* le `!` est déjà consommé par l'avance partagée */
            operand = parse_unary(p);
            if (operand == SP_NODE_INVALID) {
                leave(p);
                return SP_NODE_INVALID;
            }
            if (!check_pending(p, operand)) {
                leave(p);
                return SP_NODE_INVALID;
            }
            result = make_unary(p, &t, SP_TOK_BANG, operand);
        }
    } else {
        result = parse_postfix(p);
    }
    leave(p);
    return result;
}

static SpNodeId make_binary(SpParser *p, const SpToken *t, SpTokenKind op,
                            SpNodeId l, SpNodeId r)
{
    SpNodeId n = node_new(p, SP_NODE_BINARY, t);

    if (n == SP_NODE_INVALID) {
        return SP_NODE_INVALID;
    }
    sp_ast_get(p->ast, n)->op = (uint32_t)op;
    if (!add_kid(p, n, l, t) || !add_kid(p, n, r, t)) {
        return SP_NODE_INVALID;
    }
    finish(p, n, t->offset);
    return n;
}

/* Précédence montante (Pratt) : tous les opérateurs binaires de la
 * grammaire sont associatifs à gauche. */
static SpNodeId parse_binary(SpParser *p, int min_prec)
{
    SpNodeId left;

    if (!enter(p)) {
        return SP_NODE_INVALID;
    }
    left = parse_unary(p);
    if (left != SP_NODE_INVALID && !p->failed &&
        !check_pending(p, left)) {
        left = SP_NODE_INVALID;
    }
    while (!p->failed && left != SP_NODE_INVALID) {
        int prec = bin_prec(p->cur.kind);
        SpToken op;
        SpNodeId right;

        if (prec == 0 || prec < min_prec) {
            break;
        }
        op = p->cur;
        if (!advance(p)) {
            left = SP_NODE_INVALID;
            break;
        }
        right = parse_binary(p, prec + 1);
        if (right == SP_NODE_INVALID ||
            !check_pending(p, right)) {
            left = SP_NODE_INVALID;
            break;
        }
        left = make_binary(p, &op, op.kind, left, right);
    }
    leave(p);
    return left;
}

/* ---------------------------------------------------------------- */
/* Cibles d'affectation (docs/grammar.md §3)                         */
/* ---------------------------------------------------------------- */

static bool validate_target(SpParser *p, SpNodeId lhs, bool root,
                            const SpToken *tok)
{
    SpAstNode *n;

    if (lhs == SP_NODE_INVALID || p->failed) {
        return false;
    }
    n = sp_ast_get(p->ast, lhs);
    if (n == NULL) {
        return false;
    }
    if ((n->flags & (uint8_t)SP_NODEFLAG_PAREN) != 0) {
        fail(p, SP_ERR_SYNTAX, tok,
             "expression parenthesee interdite en cible");
        return false;
    }
    switch (n->kind) {
    case SP_NODE_NAME:
    case SP_NODE_IVAR_REF:
        return true;
    case SP_NODE_SELF:
        if (root) {
            fail(p, SP_ERR_SYNTAX, tok,
                 "self n'est pas une cible d'affectation directe");
            return false;
        }
        return true;
    case SP_NODE_INDEX:
        /* enfant 0 = recepteur ; la cible reste le noeud INDEX */
        return validate_target(p, sp_ast_child(p->ast, n, 0), false,
                               tok);
    case SP_NODE_METHOD_CALL:
        if (root) {
            fail(p, SP_ERR_SYNTAX, tok,
                 "appel de methode interdit en cible d'affectation");
            return false;
        }
        if (sp_ast_child(p->ast, n, 1) != SP_NODE_INVALID) {
            fail(p, SP_ERR_SYNTAX, tok,
                 "appel avec arguments interdit dans une chaine d'acces");
            return false;
        }
        return validate_target(p, sp_ast_child(p->ast, n, 0), false,
                               tok);
    default:
        fail(p, SP_ERR_SYNTAX, tok, "cible d'affectation illegale");
        return false;
    }
}

static SpNodeId parse_assign(SpParser *p)
{
    SpToken t = p->cur;
    SpNodeId left;
    SpTokenKind opk;

    if (!enter(p)) {
        return SP_NODE_INVALID;
    }
    left = parse_binary(p, 1);
    if (left == SP_NODE_INVALID) {
        leave(p);
        return SP_NODE_INVALID;
    }
    if (p->cur.kind != SP_TOK_ASSIGN &&
        p->cur.kind != SP_TOK_PLUS_ASSIGN &&
        p->cur.kind != SP_TOK_MINUS_ASSIGN) {
        leave(p);
        return left;
    }
    opk = p->cur.kind;
    if (!advance(p)) {
        leave(p);
        return SP_NODE_INVALID;
    }
    {
        SpNodeId value = parse_assign(p); /* associatif a droite */
        SpNodeId n;

        if (value == SP_NODE_INVALID ||
            !check_pending(p, value) ||
            !validate_target(p, left, true, &t)) {
            leave(p);
            return SP_NODE_INVALID;
        }
        n = node_new(p, (opk == SP_TOK_ASSIGN) ? SP_NODE_ASSIGN
                                               : SP_NODE_OP_ASSIGN,
                     &t);
        if (n == SP_NODE_INVALID) {
            leave(p);
            return SP_NODE_INVALID;
        }
        sp_ast_get(p->ast, n)->op = (uint32_t)opk;
        if (!add_kid(p, n, left, &t) || !add_kid(p, n, value, &t)) {
            leave(p);
            return SP_NODE_INVALID;
        }
        finish(p, n, t.offset);
        leave(p);
        return n;
    }
}

static SpNodeId parse_expr(SpParser *p)
{
    return parse_assign(p);
}

/* ---------------------------------------------------------------- */
/* Instructions                                                      */
/* ---------------------------------------------------------------- */

static bool expect_terminator(SpParser *p)
{
    if (p->failed) {
        return false;
    }
    if (p->cur.kind == SP_TOK_NEWLINE) {
        return advance(p);
    }
    if (p->cur.kind == SP_TOK_EOF) {
        return true;
    }
    if (p->cur.kind == SP_TOK_RBRACE) {
        /* CP-23 : '}' termine aussi une instruction (corps de bloc
         * sur une seule ligne, ex. `{ |x| p(x) }`). */
        return true;
    }
    fail(p, SP_ERR_SYNTAX, &p->cur,
         "fin de ligne attendue, %s trouve", tok_desc(&p->cur));
    return false;
}

/* Série d'instructions jusqu'à l'un des tokens d'arrêt (non consommé).
 * EOF arrête aussi : l'appelant produira l'erreur « end manquant ». */
static SpNodeId parse_block_until(SpParser *p, const SpTokenKind *stops,
                                  size_t nstops)
{
    SpToken t = p->cur;
    SpNodeId block = node_new(p, SP_NODE_BLOCK, &t);

    if (block == SP_NODE_INVALID) {
        return SP_NODE_INVALID;
    }
    while (!p->failed) {
        size_t i;
        bool stop = false;
        SpNodeId st;

        /* ISS-056 : ignorer les NEWLINE (lignes vides / commentaires)
         * entre les instructions d'un bloc. */
        if (!skip_newlines(p)) {
            return SP_NODE_INVALID;
        }
        if (p->cur.kind == SP_TOK_EOF) {
            break;
        }
        for (i = 0; i < nstops; i++) {
            if (p->cur.kind == stops[i]) {
                stop = true;
                break;
            }
        }
        if (stop) {
            break;
        }
        st = parse_statement(p);
        if (st == SP_NODE_INVALID) {
            return SP_NODE_INVALID;
        }
        if (!add_kid(p, block, st, &t)) {
            return SP_NODE_INVALID;
        }
    }
    return p->failed ? SP_NODE_INVALID : block;
}

static bool skip_newlines(SpParser *p)
{
    while (!p->failed && p->cur.kind == SP_TOK_NEWLINE) {
        if (!advance(p)) {
            return false;
        }
    }
    return !p->failed;
}

/* Corps d'un if/elsif : `start` = token `if`/`elsif` DEJA consommé.
 * `top` : le if ferme lui-même le `end` partagé ; un elsif imbriqué
 * (top == false) laisse le `end` à son appelant (un seul `end` pour
 * toute la chaîne if/elsif/else, comme en Ruby). */
static SpNodeId parse_if_tail(SpParser *p, const SpToken *start, bool top)
{
    static const SpTokenKind body_stops[] = {
        SP_TOK_KW_ELSIF, SP_TOK_KW_ELSE, SP_TOK_KW_END
    };
    SpNodeId n = node_new(p, SP_NODE_IF, start);
    SpNodeId cond;
    SpNodeId then_block;

    if (!enter(p) || n == SP_NODE_INVALID) {
        leave(p);
        return SP_NODE_INVALID;
    }
    cond = parse_expr(p);
    if (cond == SP_NODE_INVALID || !check_pending(p, cond)) {
        leave(p);
        return SP_NODE_INVALID;
    }
    if (p->cur.kind != SP_TOK_NEWLINE) {
        fail(p, SP_ERR_SYNTAX, &p->cur,
             "fin de ligne attendue apres la condition du if");
        leave(p);
        return SP_NODE_INVALID;
    }
    if (!advance(p)) {
        leave(p);
        return SP_NODE_INVALID;
    }
    then_block = parse_block_until(p, body_stops, 3);
    if (then_block == SP_NODE_INVALID ||
        !add_kid(p, n, cond, start) ||
        !add_kid(p, n, then_block, start)) {
        leave(p);
        return SP_NODE_INVALID;
    }
    if (p->cur.kind == SP_TOK_KW_ELSIF) {
        SpToken et = p->cur;
        SpNodeId elsif_node;

        if (!advance(p)) {
            leave(p);
            return SP_NODE_INVALID;
        }
        /* elsif = un if imbriqué dans la branche sinon ; il laisse
         * le `end` partagé à ce niveau */
        elsif_node = parse_if_tail(p, &et, false);
        if (elsif_node == SP_NODE_INVALID ||
            !add_kid(p, n, elsif_node, &et)) {
            leave(p);
            return SP_NODE_INVALID;
        }
    } else if (p->cur.kind == SP_TOK_KW_ELSE) {
        static const SpTokenKind else_stops[] = { SP_TOK_KW_END };
        SpNodeId else_block;

        if (!advance(p)) {
            leave(p);
            return SP_NODE_INVALID;
        }
        if (p->cur.kind != SP_TOK_NEWLINE) {
            fail(p, SP_ERR_SYNTAX, &p->cur,
                 "fin de ligne attendue apres else");
            leave(p);
            return SP_NODE_INVALID;
        }
        if (!advance(p)) {
            leave(p);
            return SP_NODE_INVALID;
        }
        else_block = parse_block_until(p, else_stops, 1);
        if (else_block == SP_NODE_INVALID ||
            !add_kid(p, n, else_block, start)) {
            leave(p);
            return SP_NODE_INVALID;
        }
    }
    if (!top) {
        /* elsif : le `end` partagé est consommé par le if englobant */
        finish(p, n, start->offset);
        leave(p);
        return n;
    }
    if (p->cur.kind != SP_TOK_KW_END) {
        fail(p, SP_ERR_SYNTAX, &p->cur,
             "'end' attendu pour fermer le if ouvert ligne %u",
             start->line);
        leave(p);
        return SP_NODE_INVALID;
    }
    if (!advance(p)) {
        leave(p);
        return SP_NODE_INVALID;
    }
    finish(p, n, start->offset); /* span : jusqu'au `end`, sans le saut */
    if (!expect_terminator(p)) {
        leave(p);
        return SP_NODE_INVALID;
    }
    leave(p);
    return n;
}

static SpNodeId parse_if(SpParser *p)
{
    SpToken t = p->cur;

    if (!advance(p)) {
        return SP_NODE_INVALID;
    }
    return parse_if_tail(p, &t, true);
}

static SpNodeId parse_while(SpParser *p)
{
    static const SpTokenKind body_stops[] = { SP_TOK_KW_END };
    SpToken t = p->cur;
    SpNodeId n;
    SpNodeId cond;
    SpNodeId body;

    if (!advance(p)) {
        return SP_NODE_INVALID;
    }
    n = node_new(p, SP_NODE_WHILE, &t);
    if (n == SP_NODE_INVALID) {
        return SP_NODE_INVALID;
    }
    cond = parse_expr(p);
    if (cond == SP_NODE_INVALID || !check_pending(p, cond)) {
        return SP_NODE_INVALID;
    }
    if (p->cur.kind != SP_TOK_NEWLINE) {
        fail(p, SP_ERR_SYNTAX, &p->cur,
             "fin de ligne attendue apres la condition du while");
        return SP_NODE_INVALID;
    }
    if (!advance(p)) {
        return SP_NODE_INVALID;
    }
    body = parse_block_until(p, body_stops, 1);
    if (body == SP_NODE_INVALID || !add_kid(p, n, cond, &t) ||
        !add_kid(p, n, body, &t)) {
        return SP_NODE_INVALID;
    }
    if (p->cur.kind != SP_TOK_KW_END) {
        fail(p, SP_ERR_SYNTAX, &p->cur,
             "'end' attendu pour fermer le while ouvert ligne %u",
             t.line);
        return SP_NODE_INVALID;
    }
    if (!advance(p)) {
        return SP_NODE_INVALID;
    }
    finish(p, n, t.offset); /* span : jusqu'au `end`, sans le saut */
    if (!expect_terminator(p)) {
        return SP_NODE_INVALID;
    }
    return n;
}

static SpNodeId parse_contract(SpParser *p)
{
    SpToken t = p->cur; /* require / ensure / invariant */
    SpNodeId n;

    if (!advance(p)) {
        return SP_NODE_INVALID;
    }
    n = node_new(p, SP_NODE_CONTRACT, &t);
    if (n == SP_NODE_INVALID) {
        return SP_NODE_INVALID;
    }
    sp_ast_get(p->ast, n)->op = (uint32_t)t.kind;
    if (p->cur.kind == SP_TOK_IDENT) {
        SpToken la;

        if (peek1(p, &la) && la.kind == SP_TOK_COLON) {
            if (name_reserved(p, &p->cur)) {
                return SP_NODE_INVALID;
            }
            set_name(p, n, &p->cur); /* label */
            if (!advance(p) || !advance(p)) {
                return SP_NODE_INVALID;
            }
        }
    }
    /* L'exemple de reference (examples/account.rb) place l'expression
     * d'une clause `ensure` sur la ligne suivante : les newlines entre
     * le mot-cle (ou le label) et l'expression sont ignores ;
     * l'expression s'arrete a la premiere fin de ligne suivante. */
    if (!skip_newlines(p)) {
        return SP_NODE_INVALID;
    }
    {
        SpNodeId e = parse_expr(p);

        if (e == SP_NODE_INVALID || !check_pending(p, e)) {
            return SP_NODE_INVALID;
        }
        if (!add_kid(p, n, e, &t)) {
            return SP_NODE_INVALID;
        }
    }
    finish(p, n, t.offset);
    if (!expect_terminator(p)) {
        return SP_NODE_INVALID;
    }
    return n;
}

static SpNodeId parse_method(SpParser *p)
{
    SpToken t = p->cur; /* def */
    SpNodeId n;

    if (!advance(p)) {
        return SP_NODE_INVALID;
    }
    n = node_new(p, SP_NODE_METHOD_DEF, &t);
    if (n == SP_NODE_INVALID) {
        return SP_NODE_INVALID;
    }
    if (p->cur.kind != SP_TOK_IDENT) {
        fail(p, SP_ERR_SYNTAX, &p->cur,
             "nom de methode attendu apres def");
        return SP_NODE_INVALID;
    }
    if (name_reserved(p, &p->cur)) {
        return SP_NODE_INVALID;
    }
    set_name(p, n, &p->cur);
    if (!advance(p)) {
        return SP_NODE_INVALID;
    }
    if (p->cur.kind == SP_TOK_LPAREN) {
        if (!advance(p)) {
            return SP_NODE_INVALID;
        }
        if (p->cur.kind != SP_TOK_RPAREN) {
            for (;;) {
                SpToken pt = p->cur;
                SpNodeId param;

                if (pt.kind != SP_TOK_IDENT) {
                    fail(p, SP_ERR_SYNTAX, &pt,
                         "nom de parametre attendu");
                    return SP_NODE_INVALID;
                }
                if (name_reserved(p, &pt)) {
                    return SP_NODE_INVALID;
                }
                param = node_new(p, SP_NODE_PARAM, &pt);
                if (param == SP_NODE_INVALID) {
                    return SP_NODE_INVALID;
                }
                set_name(p, param, &pt);
                if (!add_kid(p, n, param, &pt) || !advance(p)) {
                    return SP_NODE_INVALID;
                }
                if (p->cur.kind != SP_TOK_COMMA) {
                    break;
                }
                if (!advance(p)) {
                    return SP_NODE_INVALID;
                }
            }
        }
        if (p->cur.kind != SP_TOK_RPAREN) {
            fail(p, SP_ERR_SYNTAX, &p->cur, "')' attendu");
            return SP_NODE_INVALID;
        }
        if (!advance(p)) {
            return SP_NODE_INVALID;
        }
    }
    if (p->cur.kind != SP_TOK_NEWLINE) {
        fail(p, SP_ERR_SYNTAX, &p->cur,
             "fin de ligne attendue apres l'en-tete de def");
        return SP_NODE_INVALID;
    }
    if (!advance(p)) {
        return SP_NODE_INVALID;
    }
    /* prologue : contrats uniquement */
    for (;;) {
        SpNodeId c;

        if (!skip_newlines(p)) {
            return SP_NODE_INVALID;
        }
        if (p->cur.kind != SP_TOK_KW_REQUIRE &&
            p->cur.kind != SP_TOK_KW_ENSURE) {
            break;
        }
        c = parse_contract(p);
        if (c == SP_NODE_INVALID || !add_kid(p, n, c, &t)) {
            return SP_NODE_INVALID;
        }
    }
    /* corps ; les clauses require/ensure restent acceptées ici :
     * l'exemple de référence (examples/account.rb, grammar.md §7)
     * place les `ensure` après les instructions. L'ordre source est
     * conservé ; le resolver (CP-07) vérifie le contexte. */
    while (!p->failed && p->cur.kind != SP_TOK_KW_END &&
           p->cur.kind != SP_TOK_EOF) {
        SpNodeId st;

        if (p->cur.kind == SP_TOK_KW_REQUIRE ||
            p->cur.kind == SP_TOK_KW_ENSURE) {
            st = parse_contract(p);
        } else {
            st = parse_statement(p);
        }
        if (st == SP_NODE_INVALID || !add_kid(p, n, st, &t)) {
            return SP_NODE_INVALID;
        }
        if (!skip_newlines(p)) {
            return SP_NODE_INVALID;
        }
    }
    if (p->cur.kind != SP_TOK_KW_END) {
        SpAstNode *mn = sp_ast_get(p->ast, n);

        fail(p, SP_ERR_SYNTAX, &p->cur,
             "'end' attendu pour fermer la methode '%.*s' ouverte ligne "
             "%u",
             mn != NULL ? (int)mn->text_len : 0,
             mn != NULL ? mn->text : "", t.line);
        return SP_NODE_INVALID;
    }
    if (!advance(p)) {
        return SP_NODE_INVALID;
    }
    finish(p, n, t.offset); /* span : jusqu'au `end`, sans le saut */
    if (!expect_terminator(p)) {
        return SP_NODE_INVALID;
    }
    return n;
}

static SpNodeId parse_class(SpParser *p)
{
    SpToken t = p->cur; /* class */
    SpNodeId n;

    if (!advance(p)) {
        return SP_NODE_INVALID;
    }
    n = node_new(p, SP_NODE_CLASS_DEF, &t);
    if (n == SP_NODE_INVALID) {
        return SP_NODE_INVALID;
    }
    if (p->cur.kind != SP_TOK_CLASS_NAME) {
        fail(p, SP_ERR_SYNTAX, &p->cur,
             "nom de classe attendu apres class");
        return SP_NODE_INVALID;
    }
    set_name(p, n, &p->cur);
    if (!advance(p)) {
        return SP_NODE_INVALID;
    }
    if (p->cur.kind == SP_TOK_LT) {
        SpToken pt;
        SpNodeId parent;

        if (!advance(p)) {
            return SP_NODE_INVALID;
        }
        if (p->cur.kind != SP_TOK_CLASS_NAME) {
            fail(p, SP_ERR_SYNTAX, &p->cur,
                 "nom de classe parent attendu apres '<'");
            return SP_NODE_INVALID;
        }
        pt = p->cur;
        parent = node_new(p, SP_NODE_CLASS_REF, &pt);
        if (parent == SP_NODE_INVALID) {
            return SP_NODE_INVALID;
        }
        set_name(p, parent, &pt);
        if (!add_kid(p, n, parent, &pt) || !advance(p)) {
            return SP_NODE_INVALID;
        }
    }
    if (p->cur.kind != SP_TOK_NEWLINE) {
        fail(p, SP_ERR_SYNTAX, &p->cur,
             "fin de ligne attendue apres l'en-tete de class");
        return SP_NODE_INVALID;
    }
    if (!advance(p)) {
        return SP_NODE_INVALID;
    }
    for (;;) {
        SpAstNode *cn;

        if (p->failed) {
            return SP_NODE_INVALID;
        }
        if (!skip_newlines(p)) {
            return SP_NODE_INVALID;
        }
        if (p->cur.kind == SP_TOK_KW_END) {
            break;
        }
        if (p->cur.kind == SP_TOK_EOF) {
            cn = sp_ast_get(p->ast, n);
            fail(p, SP_ERR_SYNTAX, &p->cur,
                 "'end' attendu pour fermer la classe '%.*s' ouverte "
                 "ligne %u",
                 cn != NULL ? (int)cn->text_len : 0,
                 cn != NULL ? cn->text : "", t.line);
            return SP_NODE_INVALID;
        }
        if (p->cur.kind == SP_TOK_KW_INVARIANT) {
            SpNodeId c = parse_contract(p);

            if (c == SP_NODE_INVALID || !add_kid(p, n, c, &t)) {
                return SP_NODE_INVALID;
            }
        } else if (p->cur.kind == SP_TOK_KW_DEF) {
            SpNodeId m = parse_method(p);

            if (m == SP_NODE_INVALID || !add_kid(p, n, m, &t)) {
                return SP_NODE_INVALID;
            }
        } else if (p->cur.kind == SP_TOK_KW_CLASS) {
            fail(p, SP_ERR_SYNTAX, &p->cur,
                 "class imbriquee interdite");
            return SP_NODE_INVALID;
        } else {
            fail(p, SP_ERR_SYNTAX, &p->cur,
                 "methode ou invariant attendu dans la classe, %s trouve",
                 tok_desc(&p->cur));
            return SP_NODE_INVALID;
        }
    }
    if (!advance(p)) {
        return SP_NODE_INVALID;
    }
    finish(p, n, t.offset); /* span : jusqu'au `end`, sans le saut */
    if (!expect_terminator(p)) {
        return SP_NODE_INVALID;
    }
    return n;
}

static SpNodeId parse_statement(SpParser *p)
{
    SpToken t = p->cur;
    SpNodeId n;

    if (p->failed) {
        return SP_NODE_INVALID;
    }
    switch (t.kind) {
    case SP_TOK_KW_IF:
        return parse_if(p);
    case SP_TOK_KW_WHILE:
        return parse_while(p);
    case SP_TOK_KW_RETURN:
        if (!advance(p)) {
            return SP_NODE_INVALID;
        }
        n = node_new(p, SP_NODE_RETURN, &t);
        if (n == SP_NODE_INVALID) {
            return SP_NODE_INVALID;
        }
        if (p->cur.kind != SP_TOK_NEWLINE &&
            p->cur.kind != SP_TOK_EOF) {
            SpNodeId v = parse_expr(p);

            if (v == SP_NODE_INVALID || !check_pending(p, v) ||
                !add_kid(p, n, v, &t)) {
                return SP_NODE_INVALID;
            }
        }
        finish(p, n, t.offset);
        if (!expect_terminator(p)) {
            return SP_NODE_INVALID;
        }
        return n;
    case SP_TOK_KW_BREAK:
    case SP_TOK_KW_NEXT:
        if (!advance(p)) {
            return SP_NODE_INVALID;
        }
        n = node_new(p, (t.kind == SP_TOK_KW_BREAK) ? SP_NODE_BREAK
                                                    : SP_NODE_NEXT,
                      &t);
        if (n == SP_NODE_INVALID) {
            return SP_NODE_INVALID;
        }
        finish(p, n, t.offset);
        if (!expect_terminator(p)) {
            return SP_NODE_INVALID;
        }
        return n;
    case SP_TOK_KW_CLASS:
        fail(p, SP_ERR_SYNTAX, &t,
             "class n'est autorise qu'au niveau programme");
        return SP_NODE_INVALID;
    case SP_TOK_KW_DEF:
        fail(p, SP_ERR_SYNTAX, &t,
             "def interdit ici (methodes dans les classes uniquement)");
        return SP_NODE_INVALID;
    case SP_TOK_KW_END:
        fail(p, SP_ERR_SYNTAX, &t, "'end' inattendu");
        return SP_NODE_INVALID;
    case SP_TOK_KW_ELSIF:
    case SP_TOK_KW_ELSE:
        fail(p, SP_ERR_SYNTAX, &t, "'%s' hors d'un if",
             sp_token_kind_name(t.kind));
        return SP_NODE_INVALID;
    case SP_TOK_KW_REQUIRE:
    case SP_TOK_KW_ENSURE:
    case SP_TOK_KW_INVARIANT:
        fail(p, SP_ERR_SYNTAX, &t,
             "clause de contrat hors prologue");
        return SP_NODE_INVALID;
    case SP_TOK_KW_AND:
    case SP_TOK_KW_OR:
    case SP_TOK_KW_NOT:
        /* mots reserves sans production dans la grammaire gelee :
         * refus explicite (decision CP-06, voir issues.md). */
        fail(p, SP_ERR_SYNTAX, &t,
             "mot reserve '%s' sans production (utiliser &&, || ou !)",
             sp_token_kind_name(t.kind));
        return SP_NODE_INVALID;
    default: {
        SpNodeId e = parse_expr(p);

        if (e == SP_NODE_INVALID) {
            return SP_NODE_INVALID;
        }
        if (!check_pending(p, e)) {
            return SP_NODE_INVALID;
        }
        n = node_new(p, SP_NODE_EXPR_STMT, &t);
        if (n == SP_NODE_INVALID) {
            return SP_NODE_INVALID;
        }
        if (!add_kid(p, n, e, &t)) {
            return SP_NODE_INVALID;
        }
        finish(p, n, t.offset);
        if (!expect_terminator(p)) {
            return SP_NODE_INVALID;
        }
        return n;
    }
    }
}

bool sp_parser_run(SpParser *p, SpNodeId *program_out)
{
    SpToken t;
    SpNodeId prog;

    if (p == NULL || p->ast == NULL || p->diag == NULL ||
        program_out == NULL) {
        return false;
    }
    t.kind = SP_TOK_EOF;
    t.line = 1;
    t.col = 1;
    t.offset = 0;
    t.len = 0;
    t.text = NULL;
    t.text_len = 0;
    prog = node_new(p, SP_NODE_PROGRAM, &t);
    if (prog == SP_NODE_INVALID) {
        return false;
    }
    while (!p->failed) {
        SpNodeId st;

        if (!skip_newlines(p) || p->cur.kind == SP_TOK_EOF) {
            break;
        }
        if (p->cur.kind == SP_TOK_KW_CLASS) {
            SpNodeId c;

            /* toutes les classes precedent la premiere instruction
             * executable (grammar.md §2, contraintes). */
            if (p->saw_exec) {
                fail(p, SP_ERR_SYNTAX, &p->cur,
                     "class apres du code executable (classes en tete "
                     "du fichier uniquement)");
                break;
            }
            c = parse_class(p);
            if (c == SP_NODE_INVALID || !add_kid(p, prog, c, &t)) {
                break;
            }
        } else if (p->cur.kind == SP_TOK_KW_REQUIRE) {
            /* CP-74 : `require "path"` accepté au niveau programme */
            p->saw_exec = true;
            st = parse_contract(p);
            if (st == SP_NODE_INVALID ||
                !add_kid(p, prog, st, &t)) {
                break;
            }
        } else {
            p->saw_exec = true;
            st = parse_statement(p);
            if (st == SP_NODE_INVALID ||
                !add_kid(p, prog, st, &t)) {
                break;
            }
        }
    }
    if (p->failed) {
        return false;
    }
    finish(p, prog, 0);
    *program_out = prog;
    return true;
}

bool sp_parser_init(SpParser *p, const char *src, size_t len,
                    SpArena *arena, SpDiag *diag, SpAst *ast)
{
    if (p == NULL || ast == NULL) {
        return false;
    }
    memset(p, 0, sizeof(*p));
    p->ast = ast;
    p->diag = diag;
    p->cur.kind = SP_TOK_EOF;
    p->end_off = 0;
    if (!sp_lexer_init(&p->lx, src, len, arena, diag)) {
        return false;
    }
    if (!sp_lexer_next(&p->lx, &p->cur)) {
        return false;
    }
    return true;
}
