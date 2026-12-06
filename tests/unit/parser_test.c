/* parser_test.c — CP-06 unit tests.
 *
 * Structure de l'AST (programme, classe, méthode, contrats), Pratt
 * (précédence/associativité), appels/index/tableaux, affectations et
 * cibles légales, pliage INT64_MIN (grammar.md §5), erreurs de
 * syntaxe avec ligne/colonne, limite de profondeur, OOM, et parcours
 * des fixtures tests/errors de niveau parser.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "parser.h"
#include "test.h"

int sp_test_failures = 0;

/* Parse un source ; retourne l'id du programme ou SP_NODE_INVALID. */
static SpNodeId parse_buf(SpArena *a, SpDiag *diag, const char *src,
                          size_t len, SpAst *ast)
{
    SpParser p;
    SpNodeId prog = SP_NODE_INVALID;

    if (!sp_ast_init(ast, a) || !sp_parser_init(&p, src, len, a, diag,
                                                ast)) {
        return SP_NODE_INVALID;
    }
    if (!sp_parser_run(&p, &prog)) {
        return SP_NODE_INVALID;
    }
    return prog;
}

static SpNodeId parse_str(SpArena *a, SpDiag *diag, const char *src,
                          SpAst *ast)
{
    return parse_buf(a, diag, src, strlen(src), ast);
}

/* Accès de noeud tolérant aux échecs : un AST inattendu (mutant, bug)
 * produit un ECHEC lisible plutôt qu'un déréférencement NULL. Le noeud
 * factice est vide et n'a aucun enfant. */
static SpAstNode *nodep(SpAst *ast, SpNodeId id)
{
    static SpAstNode dummy;
    static bool dummy_ready;
    SpAstNode *n = sp_ast_get(ast, id);

    if (!dummy_ready) {
        dummy.kind = SP_NODE_KIND_COUNT;
        dummy.flags = 0;
        dummy.first_child = SP_NODE_INVALID;
        dummy.last_child = SP_NODE_INVALID;
        dummy.next_sibling = SP_NODE_INVALID;
        dummy.text = NULL;
        dummy.text_len = 0;
        dummy_ready = true;
    }
    if (n == NULL) {
        printf("ECHEC %s:%d : noeud %u absent de l'AST\n", __FILE__,
               __LINE__, (unsigned)id);
        sp_test_failures++;
        return &dummy;
    }
    return n;
}

/* ---------------------------------------------------------------- */

static void test_program_and_class(void)
{
    SpArena a;
    SpDiag diag = {0};
    SpAst ast;
    SpNodeId prog;
    const char *src =
        "class Animal\n"
        "  invariant non_negative: @age >= 0\n"
        "  def age\n"
        "    @age\n"
        "  end\n"
        "end\n";

    ASSERT_TRUE(sp_arena_init(&a, 1 << 20));
    prog = parse_str(&a, &diag, src, &ast);
    ASSERT_TRUE(prog != SP_NODE_INVALID);
    if (prog != SP_NODE_INVALID) {
        SpAstNode *cls = nodep(&ast, sp_ast_child(&ast,
            nodep(&ast, prog), 0));
        SpAstNode *inv;
        SpAstNode *meth;

        ASSERT_TRUE(cls != NULL && cls->kind == SP_NODE_CLASS_DEF);
        ASSERT_EQ(cls->text_len, 6);
        ASSERT_TRUE(cls->text != NULL &&
                    memcmp(cls->text, "Animal", 6) == 0);
        inv = nodep(&ast, sp_ast_child(&ast, cls, 0));
        ASSERT_TRUE(inv != NULL && inv->kind == SP_NODE_CONTRACT);
        ASSERT_EQ(inv->op, SP_TOK_KW_INVARIANT);
        ASSERT_EQ(inv->text_len, 12); /* label non_negative */
        meth = nodep(&ast, sp_ast_child(&ast, cls, 1));
        ASSERT_TRUE(meth != NULL && meth->kind == SP_NODE_METHOD_DEF);
        ASSERT_EQ(meth->text_len, 3);
        ASSERT_EQ(sp_ast_node_count(&ast) > 8 ? 1 : 0, 1);
    }
    sp_arena_destroy(&a);
}

static void test_class_inheritance(void)
{
    SpArena a;
    SpDiag diag = {0};
    SpAst ast;
    SpNodeId prog;
    const char *src = "class Dog < Animal\n  def bark\n    1\n  end\nend\n";

    ASSERT_TRUE(sp_arena_init(&a, 1 << 20));
    prog = parse_str(&a, &diag, src, &ast);
    ASSERT_TRUE(prog != SP_NODE_INVALID);
    if (prog != SP_NODE_INVALID) {
        SpAstNode *cls = nodep(&ast, sp_ast_child(&ast,
            nodep(&ast, prog), 0));
        SpAstNode *parent = nodep(&ast, sp_ast_child(&ast, cls, 0));

        ASSERT_TRUE(parent != NULL && parent->kind == SP_NODE_CLASS_REF);
        ASSERT_EQ(parent->text_len, 6);
        ASSERT_TRUE(parent->text != NULL &&
                    memcmp(parent->text, "Animal", 6) == 0);
    }
    sp_arena_destroy(&a);
}

static void test_precedence_and_associativity(void)
{
    SpArena a;
    SpDiag diag = {0};
    SpAst ast;
    SpNodeId prog;
    SpAstNode *expr;
    SpAstNode *top;
    SpAstNode *l;
    SpAstNode *r;
    const char *src = "1 + 2 * 3 - 4\n";

    ASSERT_TRUE(sp_arena_init(&a, 1 << 20));
    prog = parse_str(&a, &diag, src, &ast);
    ASSERT_TRUE(prog != SP_NODE_INVALID);
    expr = nodep(&ast, sp_ast_child(&ast, nodep(&ast,
        sp_ast_child(&ast, nodep(&ast, prog), 0)), 0));
    ASSERT_TRUE(expr != NULL && expr->kind == SP_NODE_BINARY);
    /* (1 + 2*3) - 4 : la racine est un `-` */
    ASSERT_EQ(expr->op, SP_TOK_MINUS);
    l = nodep(&ast, sp_ast_child(&ast, expr, 0));
    r = nodep(&ast, sp_ast_child(&ast, expr, 1));
    ASSERT_TRUE(l != NULL && l->kind == SP_NODE_BINARY);
    ASSERT_EQ(l->op, SP_TOK_PLUS);
    ASSERT_TRUE(r != NULL && r->kind == SP_NODE_INT_LIT);
    ASSERT_EQ(r->ival, 4);
    /* 1 + (2*3) : le membre droit du `+` est un `*` */
    r = nodep(&ast, sp_ast_child(&ast, l, 1));
    ASSERT_TRUE(r != NULL && r->kind == SP_NODE_BINARY);
    ASSERT_EQ(r->op, SP_TOK_STAR);
    /* logique < comparaison < égalité */
    prog = parse_str(&a, &diag, "1 == 2 || 3 < 4 && 5 >= 5\n", &ast);
    ASSERT_TRUE(prog != SP_NODE_INVALID);
    top = nodep(&ast, sp_ast_child(&ast, nodep(&ast,
        sp_ast_child(&ast, nodep(&ast, prog), 0)), 0));
    ASSERT_TRUE(top != NULL && top->kind == SP_NODE_BINARY);
    ASSERT_EQ(top->op, SP_TOK_OR_OR);
    sp_arena_destroy(&a);
}

static void test_unary_and_parens(void)
{
    SpArena a;
    SpDiag diag = {0};
    SpAst ast;
    SpNodeId prog;
    SpAstNode *e;
    SpAstNode *o;

    ASSERT_TRUE(sp_arena_init(&a, 1 << 20));
    prog = parse_str(&a, &diag, "x = !(1 - -2)\n", &ast);
    ASSERT_TRUE(prog != SP_NODE_INVALID);
    e = nodep(&ast, sp_ast_child(&ast, nodep(&ast,
        sp_ast_child(&ast, nodep(&ast, prog), 0)), 0));
    ASSERT_TRUE(e != NULL && e->kind == SP_NODE_ASSIGN);
    o = nodep(&ast, sp_ast_child(&ast, e, 1));
    ASSERT_TRUE(o != NULL && o->kind == SP_NODE_UNARY);
    ASSERT_EQ(o->op, SP_TOK_BANG);
    /* - unaire imbriqué : -(-2) == 2 */
    o = nodep(&ast, sp_ast_child(&ast,
        nodep(&ast, sp_ast_child(&ast, o, 0)), 1));
    ASSERT_TRUE(o != NULL && o->kind == SP_NODE_UNARY);
    ASSERT_EQ(o->op, SP_TOK_MINUS);
    o = nodep(&ast, sp_ast_child(&ast, o, 0));
    ASSERT_TRUE(o != NULL && o->kind == SP_NODE_INT_LIT);
    ASSERT_EQ(o->ival, 2);
    sp_arena_destroy(&a);
}

static void test_calls_and_indexes(void)
{
    SpArena a;
    SpDiag diag = {0};
    SpAst ast;
    SpNodeId prog;
    SpAstNode *e;
    SpAstNode *c;
    const char *src =
        "a = [1, 2, 3]\n"
        "puts(a[0])\n"
        "puts(self.helper)\n"
        "f()\n";

    ASSERT_TRUE(sp_arena_init(&a, 1 << 20));
    prog = parse_str(&a, &diag, src, &ast);
    ASSERT_TRUE(prog != SP_NODE_INVALID);
    if (prog != SP_NODE_INVALID) {
        SpAstNode *stmt = nodep(&ast, sp_ast_child(&ast,
            nodep(&ast, prog), 1));

        /* puts(a[0]) : call -> method? non, call `puts` -> index */
        e = nodep(&ast, sp_ast_child(&ast, stmt, 0));
        ASSERT_TRUE(e != NULL && e->kind == SP_NODE_CALL);
        ASSERT_EQ(e->text_len, 4);
        c = nodep(&ast, sp_ast_child(&ast, e, 0));
        ASSERT_TRUE(c != NULL && c->kind == SP_NODE_INDEX);
        c = nodep(&ast, sp_ast_child(&ast, c, 0));
        ASSERT_TRUE(c != NULL && c->kind == SP_NODE_NAME);
        ASSERT_EQ(c->text_len, 1);

        /* self.helper sans parenthèses : method_call zéro arg */
        stmt = nodep(&ast, sp_ast_child(&ast,
            nodep(&ast, prog), 2));
        e = nodep(&ast, sp_ast_child(&ast, stmt, 0));
        ASSERT_TRUE(e != NULL && e->kind == SP_NODE_CALL);
        c = nodep(&ast, sp_ast_child(&ast, e, 0));
        ASSERT_TRUE(c != NULL && c->kind == SP_NODE_METHOD_CALL);
        ASSERT_EQ(c->text_len, 6);
        ASSERT_TRUE(c->text != NULL &&
                    memcmp(c->text, "helper", 6) == 0);
        ASSERT_EQ(sp_ast_child(&ast, c, 1), SP_NODE_INVALID);

        /* f() : appel explicite zéro argument */
        stmt = nodep(&ast, sp_ast_child(&ast,
            nodep(&ast, prog), 3));
        e = nodep(&ast, sp_ast_child(&ast, stmt, 0));
        ASSERT_TRUE(e != NULL && e->kind == SP_NODE_CALL);
        ASSERT_EQ(sp_ast_child(&ast, e, 0), SP_NODE_INVALID);

        /* tableau littéral : 3 éléments */
        stmt = nodep(&ast, sp_ast_child(&ast,
            nodep(&ast, prog), 0));
        e = nodep(&ast, sp_ast_child(&ast,
            nodep(&ast, sp_ast_child(&ast, stmt, 0)), 1));
        ASSERT_TRUE(e != NULL && e->kind == SP_NODE_ARRAY_LIT);
        ASSERT_EQ(sp_ast_child(&ast, e, 2) != SP_NODE_INVALID ? 1 : 0, 1);
        ASSERT_EQ(sp_ast_child(&ast, e, 3), SP_NODE_INVALID);
    }
    sp_arena_destroy(&a);
}

static void test_assignments_and_targets(void)
{
    SpArena a;
    SpDiag diag = {0};
    SpAst ast;
    SpNodeId prog;
    SpAstNode *e;

    ASSERT_TRUE(sp_arena_init(&a, 1 << 20));
    /* cibles légales */
    prog = parse_str(&a, &diag,
                     "x = 1\n@v += 2\na[0] -= 3\nt = self\n", &ast);
    ASSERT_TRUE(prog != SP_NODE_INVALID);
    if (prog != SP_NODE_INVALID) {
        SpAstNode *stmt = nodep(&ast, sp_ast_child(&ast,
            nodep(&ast, prog), 2));

        e = nodep(&ast, sp_ast_child(&ast, stmt, 0));
        ASSERT_TRUE(e != NULL && e->kind == SP_NODE_OP_ASSIGN);
        ASSERT_EQ(e->op, SP_TOK_MINUS_ASSIGN);
    }
    sp_arena_destroy(&a);
}

static void test_illegal_targets(void)
{
    static const struct {
        const char *src;
    } bad[] = {
        { "a = [1]\n(a[0] + 1) = 5\n" },
        { "def f(n)\n  result = n\n  n\nend\n" },
        { "f(1)[0] = 2\n" },
        { "self = 1\n" },
        { "\"str\" = 1\n" },
        { "old(x) = 1\n" },
        { "@a.b = 1\n" },
    };
    size_t i;

    for (i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
        SpArena a;
        SpDiag diag = {0};
        SpAst ast;

        ASSERT_TRUE(sp_arena_init(&a, 1 << 20));
        ASSERT_TRUE(parse_str(&a, &diag, bad[i].src, &ast) ==
                    SP_NODE_INVALID);
        ASSERT_TRUE(diag.has_error);
        if (diag.has_error) {
            ASSERT_STATUS(diag.code, sp_exit_code(SP_ERR_SYNTAX));
        }
        sp_arena_destroy(&a);
    }
}

static void test_int64_min_folding(void)
{
    SpArena a;
    SpDiag diag = {0};
    SpAst ast;
    SpNodeId prog;
    SpAstNode *e;

    ASSERT_TRUE(sp_arena_init(&a, 1 << 20));
    /* cas légaux : -2^63 et -(2^63) -> INT64_MIN */
    prog = parse_str(&a, &diag, "x = -9223372036854775808\n", &ast);
    ASSERT_TRUE(prog != SP_NODE_INVALID);
    e = nodep(&ast, sp_ast_child(&ast,
        nodep(&ast, sp_ast_child(&ast,
            nodep(&ast, sp_ast_child(&ast,
                nodep(&ast, prog), 0)), 0)), 1));
    ASSERT_TRUE(e != NULL && e->kind == SP_NODE_INT_LIT);
    ASSERT_EQ(e->ival, INT64_MIN);

    prog = parse_str(&a, &diag, "x = -(9223372036854775808)\n", &ast);
    ASSERT_TRUE(prog != SP_NODE_INVALID);
    ASSERT_TRUE(diag.code == SP_ERR_NONE);

    /* cas refusés : nu, double négation, trop grand */
    prog = parse_str(&a, &diag, "x = 9223372036854775808\n", &ast);
    ASSERT_TRUE(prog == SP_NODE_INVALID && diag.has_error);
    ASSERT_STATUS(diag.code, sp_exit_code(SP_ERR_INTEGER_OVERFLOW));

    memset(&diag, 0, sizeof(diag));
    prog = parse_str(&a, &diag, "x = - -9223372036854775808\n", &ast);
    ASSERT_TRUE(prog == SP_NODE_INVALID && diag.has_error);
    ASSERT_STATUS(diag.code, sp_exit_code(SP_ERR_INTEGER_OVERFLOW));

    memset(&diag, 0, sizeof(diag));
    prog = parse_str(&a, &diag, "x = 1 + 9223372036854775808\n", &ast);
    ASSERT_TRUE(prog == SP_NODE_INVALID && diag.has_error);
    ASSERT_STATUS(diag.code, sp_exit_code(SP_ERR_INTEGER_OVERFLOW));

    memset(&diag, 0, sizeof(diag));
    prog = parse_str(&a, &diag, "x = 92233720368547758080\n", &ast);
    ASSERT_TRUE(prog == SP_NODE_INVALID && diag.has_error);
    ASSERT_STATUS(diag.code, sp_exit_code(SP_ERR_INTEGER_OVERFLOW));
    sp_arena_destroy(&a);
}

static void test_control_flow_shapes(void)
{
    SpArena a;
    SpDiag diag = {0};
    SpAst ast;
    SpNodeId prog;
    const char *src =
        "i = 0\n"
        "while i < 3\n"
        "  if i == 1\n"
        "    i += 1\n"
        "    next\n"
        "  elsif i == 2\n"
        "    break\n"
        "  else\n"
        "    i += 1\n"
        "  end\n"
        "end\n"
        "return i\n";

    ASSERT_TRUE(sp_arena_init(&a, 1 << 20));
    prog = parse_str(&a, &diag, src, &ast);
    ASSERT_TRUE(prog != SP_NODE_INVALID);
    if (prog != SP_NODE_INVALID) {
        SpAstNode *w = nodep(&ast, sp_ast_child(&ast,
            nodep(&ast, prog), 1));
        SpAstNode *iff;

        ASSERT_TRUE(w != NULL && w->kind == SP_NODE_WHILE);
        ASSERT_EQ(sp_ast_child(&ast, w, 1) != SP_NODE_INVALID ? 1 : 0,
                  1);
        iff = nodep(&ast, sp_ast_child(&ast,
            nodep(&ast, sp_ast_child(&ast, w, 1)), 0));
        ASSERT_TRUE(iff != NULL && iff->kind == SP_NODE_IF);
        /* elsif : branche sinon = un autre IF */
        {
            SpAstNode *els = nodep(&ast, sp_ast_child(&ast, iff,
                2));

            ASSERT_TRUE(els != NULL && els->kind == SP_NODE_IF);
            els = nodep(&ast, sp_ast_child(&ast, els, 2));
            ASSERT_TRUE(els != NULL && els->kind == SP_NODE_BLOCK);
        }
        /* return avec valeur */
        {
            SpAstNode *ret = nodep(&ast, sp_ast_child(&ast,
                nodep(&ast, prog), 2));

            ASSERT_TRUE(ret != NULL && ret->kind == SP_NODE_RETURN);
            ASSERT_TRUE(sp_ast_child(&ast, ret, 0) != SP_NODE_INVALID);
        }
    }
    /* return sans valeur (dans une méthode) */
    prog = parse_str(&a, &diag,
                     "class C\n  def f\n    return\n    1\n  end\nend\n",
                     &ast);
    ASSERT_TRUE(prog != SP_NODE_INVALID);
    sp_arena_destroy(&a);
}

static void test_syntax_errors_with_positions(void)
{
    static const struct {
        const char *src;
        uint32_t line;
        uint32_t col;
    } cases[] = {
        { "x = \n", 1, 5 },              /* expression attendue */
        { "x = 1 y = 2\n", 1, 7 },       /* fin de ligne attendue */
        { "if x\n  1\n", 3, 1 },         /* end manquant (EOF) */
        { "end\n", 1, 1 },               /* end inattendu */
        { "class A\n  def f\n    1\n", 4, 1 },
        { "x = 1.\n2\n", 1, 7 },          /* nom de methode attendu */
        { "class C\n  def f(a,)\n    1\n  end\nend\n", 2, 11 },

        { "x = (1\n", 1, 7 },            /* ')' attendu */
        { "foo.bar 1\n", 1, 9 },         /* fin de ligne attendue */
        { "x = 1 and 2\n", 1, 7 },       /* reserve sans production */
        { "class A\n  1\nend\n", 2, 3 }, /* methode attendue */
        { "x = 1\ny = 2\nclass B\nend\n", 3, 1 },
        { "class C\n  def f\n    require ok: 1\n    2\n"
          "    ensure ok2: 3\n  end\nend\n", 0, 0 },
    };
    size_t i;

    for (i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        SpArena a;
        SpDiag diag = {0};
        SpAst ast;
        SpNodeId prog;

        ASSERT_TRUE(sp_arena_init(&a, 1 << 20));
        prog = parse_str(&a, &diag, cases[i].src, &ast);

        if (cases[i].line == 0) {
            /* cas valide : clauses require/ensure entrelacees */
            ASSERT_TRUE(prog != SP_NODE_INVALID);
        } else {
            ASSERT_TRUE(prog == SP_NODE_INVALID);
            ASSERT_TRUE(diag.has_error);
            if (diag.has_error) {
                ASSERT_STATUS(diag.code, sp_exit_code(SP_ERR_SYNTAX));
                if (diag.line != cases[i].line ||
                    diag.col != cases[i].col) {
                    printf("ECHEC %s:%d : position %u:%u != %u:%u "
                           "(%s)\n",
                           __FILE__, __LINE__, diag.line, diag.col,
                           cases[i].line, cases[i].col, diag.msg);
                    sp_test_failures++;
                }
            }
        }
        sp_arena_destroy(&a);
    }
}

static void test_depth_limit(void)
{
    SpArena a;
    SpDiag diag = {0};
    SpAst ast;
    size_t n = 600; /* > SP_MAX_SYNTAX_DEPTH / frames par parenthèse */
    char *src = malloc(2 * n + 8);
    size_t i;
    SpNodeId prog;

    ASSERT_TRUE(src != NULL);
    if (!src) {
        return;
    }
    for (i = 0; i < n; i++) {
        src[i] = '(';
        src[2 * n - 1 - i] = ')';
    }
    src[n] = '1';
    src[2 * n] = '\n';
    src[2 * n + 1] = '\0';
    ASSERT_TRUE(sp_arena_init(&a, 4 << 20));
    prog = parse_str(&a, &diag, src, &ast);
    ASSERT_TRUE(prog == SP_NODE_INVALID);
    ASSERT_TRUE(diag.has_error);
    if (diag.has_error) {
        ASSERT_STATUS(diag.code, sp_exit_code(SP_ERR_LIMIT));
    }
    sp_arena_destroy(&a);
    free(src);
}

static void test_oom_arm(void)
{
    SpArena a;
    SpDiag diag = {0};
    SpAst ast;

    ASSERT_TRUE(sp_arena_init(&a, 1 << 20));
    sp_arena_test_arm(1);
    ASSERT_TRUE(parse_str(&a, &diag, "x = 1\n", &ast) ==
                SP_NODE_INVALID);
    ASSERT_TRUE(diag.has_error);
    if (diag.has_error) {
        ASSERT_STATUS(diag.code, sp_exit_code(SP_ERR_OUT_OF_MEMORY));
    }
    sp_arena_destroy(&a);
}

static void test_account_example(void)
{
    FILE *f;
    SpArena a;
    SpDiag diag = {0};
    SpAst ast;
    char *src;
    long sz;
    size_t got;
    SpNodeId prog;

    f = fopen("examples/account.rb", "rb");
    ASSERT_TRUE(f != NULL);
    if (!f) {
        return;
    }
    fseek(f, 0, SEEK_END);
    sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    ASSERT_TRUE(sp_arena_init(&a, 1 << 20));
    src = sp_arena_alloc_array(&a, (size_t)sz + 1, sizeof(char));
    got = src ? fread(src, 1, (size_t)sz, f) : 0;
    fclose(f);
    ASSERT_TRUE(src != NULL && got == (size_t)sz);
    if (!src || got != (size_t)sz) {
        sp_arena_destroy(&a);
        return;
    }
    prog = parse_buf(&a, &diag, src, got, &ast);
    ASSERT_TRUE(prog != SP_NODE_INVALID);
    if (prog != SP_NODE_INVALID) {
        SpAstNode *pnode = nodep(&ast, prog);
        SpAstNode *cls;
        SpAstNode *meth;
        SpNodeId m;

        ASSERT_TRUE(pnode != NULL && pnode->kind == SP_NODE_PROGRAM);
        cls = nodep(&ast, sp_ast_child(&ast, pnode, 0));
        ASSERT_TRUE(cls != NULL && cls->kind == SP_NODE_CLASS_DEF);
        /* 4 méthodes : initialize, deposit, withdraw, balance */
        meth = nodep(&ast, sp_ast_child(&ast, cls, 1));
        ASSERT_TRUE(meth != NULL && meth->kind == SP_NODE_METHOD_DEF);
        m = sp_ast_child(&ast, cls, 4);
        ASSERT_TRUE(m != SP_NODE_INVALID);
        ASSERT_EQ(nodep(&ast, m)->text_len, 7); /* balance */
        ASSERT_EQ(sp_ast_child(&ast, cls, 5), SP_NODE_INVALID);
    }
    sp_arena_destroy(&a);
}

static void test_dump_bounded(void)
{
    SpArena a;
    SpDiag diag = {0};
    SpAst ast;
    SpNodeId prog;
    FILE *out = fopen("/dev/null", "w");
    size_t lines;

    if (out == NULL) {
        printf("ECHEC %s:%d : tmpfile() a echoue\n", __FILE__, __LINE__);
        sp_test_failures++;
        return;
    }
    ASSERT_TRUE(sp_arena_init(&a, 1 << 20));
    prog = parse_str(&a, &diag, "x = 1 + 2\n", &ast);
    ASSERT_TRUE(prog != SP_NODE_INVALID);
    lines = sp_ast_dump(&ast, out, 2);
    ASSERT_EQ(lines, 2);
    lines = sp_ast_dump(&ast, out, 1000);
    ASSERT_TRUE(lines >= 5);
    fclose(out);
    sp_arena_destroy(&a);
}

/* --- Fixtures tests/errors de niveau parser ----------------------- */

static void check_fixture(const char *name, SpErrorCode expected)
{
    char path[128];
    FILE *f;
    SpArena a;
    SpDiag diag = {0};
    SpAst ast;
    char *src;
    long sz;
    size_t got;

    snprintf(path, sizeof(path), "tests/errors/%s.rb", name);
    f = fopen(path, "rb");
    ASSERT_TRUE(f != NULL);
    if (!f) {
        return;
    }
    fseek(f, 0, SEEK_END);
    sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    ASSERT_TRUE(sp_arena_init(&a, 4 << 20));
    src = sp_arena_alloc_array(&a, (size_t)sz + 1, sizeof(char));
    got = src ? fread(src, 1, (size_t)sz, f) : 0;
    fclose(f);
    ASSERT_TRUE(src != NULL && got == (size_t)sz);
    if (!src || got != (size_t)sz) {
        sp_arena_destroy(&a);
        return;
    }
    ASSERT_TRUE(parse_buf(&a, &diag, src, got, &ast) == SP_NODE_INVALID);
    ASSERT_TRUE(diag.has_error);
    if (diag.has_error) {
        ASSERT_STATUS(diag.code, sp_exit_code(expected));
    }
    sp_arena_destroy(&a);
}

static void test_parser_fixtures(void)
{
    static const char *const syntax_fixtures[] = {
        "syntax_missing_end",
        "syntax_missing_terminator",
        "syntax_unexpected_end",
        "syntax_class_nested",
        "syntax_class_after_code",
        "syntax_def_top_level",
        "syntax_def_in_if",
        "syntax_dot_no_method",
        "syntax_unclosed_paren",
        "syntax_arg_without_parens",
        "syntax_reserved_and",
        "syntax_reserved_not",
        "syntax_else_without_if",
        "syntax_call_target",
        "syntax_chain_call_target",
        "syntax_paren_target",
        "syntax_string_target",
        "syntax_invariant_in_method",
        "syntax_contract_label_bad",
        "syntax_old_without_parens",
        "syntax_trailing_comma_params",
        "syntax_array_unclosed",
        "syntax_missing_operand",
    };
    size_t i;

    for (i = 0; i < sizeof(syntax_fixtures) / sizeof(syntax_fixtures[0]);
         i++) {
        check_fixture(syntax_fixtures[i], SP_ERR_SYNTAX);
    }
    check_fixture("assignment_bad_target", SP_ERR_SYNTAX);
    check_fixture("assignment_result_target", SP_ERR_SYNTAX);
    check_fixture("int_literal_too_large", SP_ERR_INTEGER_OVERFLOW);
    check_fixture("int64_min_negated", SP_ERR_INTEGER_OVERFLOW);
    check_fixture("unsupported_super", SP_ERR_SYNTAX);
    /* CP-48 : les littéraux décimaux sont désormais supportés
     * (décimal fixe COBOL) ; plus de fixture d'erreur associée. */
    /* CP-23 : '{' et '|' lexient désormais (blocs) ; ces sources
     * échouent au PARSE (pas de production hash / '|' binaire). */
    /* CP-49 : '{' est un littéral de hash valide ; plus de fixture
     * d'erreur lex_brace. */
    check_fixture("lex_pipe", SP_ERR_SYNTAX);
}

/* Deux classes avec des corps de méthodes : le premier corps ne doit
 * PAS être vu comme « code exécutable » (régression CP-06). */
static void test_multi_class_program(void)
{
    SpArena a;
    SpDiag diag = {0};
    SpAst ast;
    SpNodeId prog;
    const char *src =
        "class Animal\n"
        "  def age\n"
        "    1\n"
        "  end\n"
        "end\n"
        "\n"
        "class Dog < Animal\n"
        "  def bark\n"
        "    2\n"
        "  end\n"
        "end\n"
        "\n"
        "d = Dog.new\n"
        "puts(d.bark)\n";

    ASSERT_TRUE(sp_arena_init(&a, 1 << 20));
    prog = parse_str(&a, &diag, src, &ast);
    ASSERT_TRUE(prog != SP_NODE_INVALID);
    if (prog != SP_NODE_INVALID) {
        SpAstNode *pnode = nodep(&ast, prog);

        ASSERT_TRUE(pnode != NULL);
        ASSERT_TRUE(sp_ast_child(&ast, pnode, 0) != SP_NODE_INVALID);
        ASSERT_TRUE(sp_ast_child(&ast, pnode, 1) != SP_NODE_INVALID);
        ASSERT_EQ(nodep(&ast, sp_ast_child(&ast, pnode, 1))->kind,
                  SP_NODE_CLASS_DEF);
    }
    /* mais une classe APRÈS du code reste refusée */
    memset(&diag, 0, sizeof(diag));
    ASSERT_TRUE(parse_str(&a, &diag, "x = 1\nclass B\nend\n", &ast) ==
                SP_NODE_INVALID);
    ASSERT_STATUS(diag.code, sp_exit_code(SP_ERR_SYNTAX));
    sp_arena_destroy(&a);
}

/* Les spans excluent le terminateur (newline/EOF). */
static void test_node_spans(void)
{
    SpArena a;
    SpDiag diag = {0};
    SpAst ast;
    SpNodeId prog;
    SpAstNode *stmt;
    SpAstNode *as;
    SpAstNode *cls;

    ASSERT_TRUE(sp_arena_init(&a, 1 << 20));
    prog = parse_str(&a, &diag, "x = 1 + 2\n", &ast);
    ASSERT_TRUE(prog != SP_NODE_INVALID);
    stmt = nodep(&ast, sp_ast_child(&ast, nodep(&ast, prog), 0));
    ASSERT_TRUE(stmt != NULL && stmt->kind == SP_NODE_EXPR_STMT);
    ASSERT_EQ(stmt->offset, 0);
    ASSERT_EQ(stmt->len, 9); /* "x = 1 + 2" sans le newline */
    as = nodep(&ast, sp_ast_child(&ast, stmt, 0));
    ASSERT_TRUE(as != NULL && as->kind == SP_NODE_ASSIGN);
    ASSERT_EQ(as->offset, 0);
    ASSERT_EQ(as->len, 9);

    prog = parse_str(&a, &diag, "class C\nend\n", &ast);
    ASSERT_TRUE(prog != SP_NODE_INVALID);
    cls = nodep(&ast, sp_ast_child(&ast, nodep(&ast, prog), 0));
    ASSERT_TRUE(cls != NULL && cls->kind == SP_NODE_CLASS_DEF);
    ASSERT_EQ(cls->offset, 0);
    ASSERT_EQ(cls->len, 11); /* "class C\nend" sans le newline final */
    sp_arena_destroy(&a);
}

/* Un littéral 2^63 refusé pointe sa propre position, pas le token
 * suivant. */
static void test_pending_literal_position(void)
{
    SpArena a;
    SpDiag diag = {0};
    SpAst ast;

    ASSERT_TRUE(sp_arena_init(&a, 1 << 20));
    ASSERT_TRUE(parse_str(&a, &diag, "x = 9223372036854775808\n", &ast) ==
                SP_NODE_INVALID);
    ASSERT_TRUE(diag.has_error);
    ASSERT_EQ(diag.line, 1);
    ASSERT_EQ(diag.col, 5);
    ASSERT_STATUS(diag.code, sp_exit_code(SP_ERR_INTEGER_OVERFLOW));

    memset(&diag, 0, sizeof(diag));
    ASSERT_TRUE(parse_str(&a, &diag, "x = 1 + 9223372036854775808\n",
                          &ast) == SP_NODE_INVALID);
    ASSERT_EQ(diag.col, 9);

    /* `-` unaire reste légal */
    memset(&diag, 0, sizeof(diag));
    ASSERT_TRUE(parse_str(&a, &diag, "x = - 9223372036854775808\n",
                          &ast) != SP_NODE_INVALID);
    sp_arena_destroy(&a);
}

/* `super` est réservé sans production (grammar.md §7) : refusé partout
 * où un nom est attendu, même si le lexer n'a pas de token dédié. */
static void test_super_reserved(void)
{
    static const char *const cases[] = {
        "super\n",
        "x = super\n",
        "x = super(1)\n",
        "x = @a.super\n",
        "class C\n  def super\n    1\n  end\nend\n",
        "class C\n  def f(super)\n    1\n  end\nend\n",
        "class C\n  def f\n    require super: 1 > 0\n  end\nend\n",
    };
    size_t i;

    for (i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        SpArena a;
        SpDiag diag = {0};
        SpAst ast;

        ASSERT_TRUE(sp_arena_init(&a, 1 << 20));
        ASSERT_TRUE(parse_str(&a, &diag, cases[i], &ast) ==
                    SP_NODE_INVALID);
        ASSERT_TRUE(diag.has_error);
        if (diag.has_error) {
            ASSERT_STATUS(diag.code, sp_exit_code(SP_ERR_SYNTAX));
        }
        sp_arena_destroy(&a);
    }
}

/* Un `!` lie plus fort que `==`. */
static void test_bang_precedence(void)
{
    SpArena a;
    SpDiag diag = {0};
    SpAst ast;
    SpNodeId prog;
    SpAstNode *top;

    ASSERT_TRUE(sp_arena_init(&a, 1 << 20));
    prog = parse_str(&a, &diag, "!a == b\n", &ast);
    ASSERT_TRUE(prog != SP_NODE_INVALID);
    top = nodep(&ast, sp_ast_child(&ast, nodep(&ast,
        sp_ast_child(&ast, nodep(&ast, prog), 0)), 0));
    ASSERT_TRUE(top != NULL && top->kind == SP_NODE_BINARY);
    ASSERT_EQ(top->op, SP_TOK_EQ);
    ASSERT_EQ(nodep(&ast, sp_ast_child(&ast, top, 0))->kind,
              SP_NODE_UNARY);
    sp_arena_destroy(&a);
}

/* CP-23 — littéraux de bloc et blocs attachés à un appel. */
static void test_block_literals(void)
{
    SpArena a;
    SpDiag diag = {0};
    SpAst ast;
    SpNodeId prog;
    const char *src =
        "a = [1, 2]\n"
        "a.each { |x| puts(x) }\n"
        "b = {|i| puts(i)}\n"
        "c = { puts(1) }\n"
        "a.each() { |x, i| puts(x) }\n"
        "foo(1) { |x| puts(x) }\n";

    ASSERT_TRUE(sp_arena_init(&a, 1 << 20));
    prog = parse_str(&a, &diag, src, &ast);
    ASSERT_TRUE(prog != SP_NODE_INVALID);
    if (prog != SP_NODE_INVALID) {
        SpAstNode *p = nodep(&ast, prog);
        size_t n = 0;
        SpNodeId c;

        for (c = p->first_child; c != SP_NODE_INVALID;
             c = nodep(&ast, c)->next_sibling) {
            n++;
        }
        ASSERT_EQ(n, 6); /* 6 instructions de premier niveau */
        /* stmt 1 : method_call each avec bloc attaché (1 param) */
        {
            SpNodeId s1 = sp_ast_child(&ast, p, 1);
            SpAstNode *mc = nodep(&ast, sp_ast_child(&ast, nodep(&ast, s1), 0));
            SpAstNode *bl;

            ASSERT_EQ(mc->kind, SP_NODE_METHOD_CALL);
            ASSERT_TRUE(mc->block != SP_NODE_INVALID);
            bl = nodep(&ast, mc->block);
            ASSERT_EQ(bl->kind, SP_NODE_BLOCK_LIT);
            ASSERT_EQ(nodep(&ast, bl->first_child)->kind, SP_NODE_PARAM);
            /* le bloc n'est PAS un enfant de l'appel (args = 0) */
            ASSERT_EQ(sp_ast_child(&ast, mc, 1), SP_NODE_INVALID);
        }
        /* stmt 2 : assign avec littéral de bloc en valeur */
        {
            SpNodeId s2 = sp_ast_child(&ast, p, 2);
            SpNodeId asg = sp_ast_child(&ast, nodep(&ast, s2), 0);
            SpNodeId bl = sp_ast_child(&ast, nodep(&ast, asg), 1);

            ASSERT_EQ(nodep(&ast, asg)->kind, SP_NODE_ASSIGN);
            ASSERT_EQ(nodep(&ast, bl)->kind, SP_NODE_BLOCK_LIT);
        }
        /* stmt 3 : bloc sans paramètre (corps = seul enfant BLOCK) */
        {
            SpNodeId s3 = sp_ast_child(&ast, p, 3);
            SpNodeId asg = sp_ast_child(&ast, nodep(&ast, s3), 0);
            SpNodeId bl = sp_ast_child(&ast, nodep(&ast, asg), 1);
            SpAstNode *bn = nodep(&ast, bl);

            ASSERT_EQ(bn->kind, SP_NODE_BLOCK_LIT);
            ASSERT_EQ(nodep(&ast, bn->first_child)->kind, SP_NODE_BLOCK);
        }
        /* stmt 4 : each() avec bloc à 2 paramètres */
        {
            SpNodeId s4 = sp_ast_child(&ast, p, 4);
            SpAstNode *mc = nodep(&ast, sp_ast_child(&ast, nodep(&ast, s4), 0));
            SpAstNode *bl = nodep(&ast, mc->block);
            size_t params = 0;
            SpNodeId k;

            ASSERT_EQ(mc->kind, SP_NODE_METHOD_CALL);
            for (k = bl->first_child; k != SP_NODE_INVALID;
                 k = nodep(&ast, k)->next_sibling) {
                if (nodep(&ast, k)->kind == SP_NODE_PARAM) {
                    params++;
                }
            }
            ASSERT_EQ(params, 2);
        }
        /* stmt 5 : appel sans récepteur avec bloc attaché */
        {
            SpNodeId s5 = sp_ast_child(&ast, p, 5);
            SpAstNode *call = nodep(&ast, sp_ast_child(&ast, nodep(&ast, s5), 0));

            ASSERT_EQ(call->kind, SP_NODE_CALL);
            ASSERT_TRUE(call->block != SP_NODE_INVALID);
            ASSERT_EQ(nodep(&ast, call->block)->kind, SP_NODE_BLOCK_LIT);
        }
    }
    /* erreurs de syntaxe de blocs */
    memset(&diag, 0, sizeof(diag));
    ASSERT_TRUE(parse_str(&a, &diag, "a = { |x puts(x) }\n", &ast) ==
                SP_NODE_INVALID);
    ASSERT_STATUS(diag.code, sp_exit_code(SP_ERR_SYNTAX));
    memset(&diag, 0, sizeof(diag));
    ASSERT_TRUE(parse_str(&a, &diag, "a = { |x| puts(x)\n", &ast) ==
                SP_NODE_INVALID);
    ASSERT_STATUS(diag.code, sp_exit_code(SP_ERR_SYNTAX));
    sp_arena_destroy(&a);
}

int main(void)
{
    SP_TEST_BEGIN_RUN("parser_test");
    test_program_and_class();
    test_class_inheritance();
    test_precedence_and_associativity();
    test_unary_and_parens();
    test_calls_and_indexes();
    test_assignments_and_targets();
    test_illegal_targets();
    test_int64_min_folding();
    test_control_flow_shapes();
    test_syntax_errors_with_positions();
    test_depth_limit();
    test_oom_arm();
    test_account_example();
    test_dump_bounded();
    test_multi_class_program();
    test_node_spans();
    test_pending_literal_position();
    test_super_reserved();
    test_bang_precedence();
    test_block_literals();
    test_parser_fixtures();
    SP_TEST_END_RUN();
}
