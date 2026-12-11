/* resolve_test.c — CP-07 unit tests.
 *
 * Tables sémantiques (classes, méthodes, slots), résolution en place
 * des noeuds (param/loc/ivar/classe/appel), contexte des contrats
 * (result/old), pureté, contrôle de flux (return/break/next), unicité
 * (classes, méthodes, paramètres), parent avant enfant, arité héritée,
 * limites (profondeur), OOM, et parcours des fixtures
 * tests/errors de niveau resolver.
 */
#include <stdio.h>
#include <string.h>

#include "parser.h"
#include "resolve.h"
#include "test.h"

int sp_test_failures = 0;

/* Parse + résout ; true si les deux réussissent. */
static bool resolve_str(SpArena *a, SpDiag *diag, const char *src,
                        SpAst *ast, SpNodeId *prog, SpProgram *rp)
{
    SpParser p;

    if (!sp_ast_init(ast, a)) {
        return false;
    }
    if (!sp_parser_init(&p, src, strlen(src), a, diag, ast)) {
        return false;
    }
    if (!sp_parser_run(&p, prog)) {
        return false;
    }
    return sp_resolve(a, diag, ast, *prog, rp);
}

/* Comme resolve_str mais retourne false sur échec de parse seul
 * (pour distinguer les attendus). */
static bool parse_only(SpArena *a, SpDiag *diag, const char *src,
                       SpAst *ast, SpNodeId *prog)
{
    SpParser p;

    if (!sp_ast_init(ast, a) ||
        !sp_parser_init(&p, src, strlen(src), a, diag, ast)) {
        return false;
    }
    return sp_parser_run(&p, prog);
}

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
/* Tables sémantiques                                                */
/* ---------------------------------------------------------------- */

static void test_program_tables(void)
{
    SpArena a;
    SpDiag diag = {0};
    SpAst ast;
    SpNodeId prog = SP_NODE_INVALID;
    SpProgram rp;
    const char *src =
        "class Animal\n"
        "  def age\n"
        "    1\n"
        "  end\n"
        "  def name\n"
        "    \"rex\"\n"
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
    int32_t def_class = -1;
    int32_t mi;

    memset(&rp, 0, sizeof(rp));
    ASSERT_TRUE(sp_arena_init(&a, 1 << 20));
    if (!resolve_str(&a, &diag, src, &ast, &prog, &rp)) {
        printf("ECHEC %s:%d : resolve_str refuse : %s\n", __FILE__,
               __LINE__, diag.msg);
        sp_test_failures++;
        sp_arena_destroy(&a);
        return;
    }
    if (diag.has_error) {
        sp_arena_destroy(&a);
        return;
    }
    ASSERT_EQ(rp.class_count, 2);
    ASSERT_EQ(rp.method_count, 3);
    ASSERT_TRUE(sp_resolve_class_by_name(&rp, rp.classes[0].name) == 0);
    ASSERT_TRUE(sp_resolve_class_by_name(&rp, rp.classes[1].name) == 1);
    ASSERT_TRUE(sp_resolve_class_by_name(&rp, 99999) == -1);
    /* Dog#age vient de Animal (héritage) */
    mi = sp_resolve_find_method(&rp, 1, rp.classes[0].name, &def_class);
    (void)mi;
    /* recherche par symbole de méthode : méthode 'age' de Animal */
    mi = sp_resolve_find_method(&rp, 1, rp.methods[0].name, &def_class);
    ASSERT_TRUE(mi >= 0);
    ASSERT_EQ(def_class, 0);
    /* méthode inconnue */
    ASSERT_TRUE(sp_resolve_find_method(&rp, 1, 99999, &def_class) == -1);
    /* Dog a un parent, Animal non */
    ASSERT_EQ(rp.classes[0].super, -1);
    ASSERT_EQ(rp.classes[1].super, 0);
    sp_arena_destroy(&a);
}

/* Deux méthodes qui utilisent le même nom local obtiennent des slots
 * indépendants (porte de sortie CP-07). */
static void test_independent_local_slots(void)
{
    SpArena a;
    SpDiag diag = {0};
    SpAst ast;
    SpNodeId prog = SP_NODE_INVALID;
    SpProgram rp;
    const char *src =
        "class C\n"
        "  def f\n"
        "    x = 1\n"
        "    x\n"
        "  end\n"
        "\n"
        "  def g\n"
        "    x = 2\n"
        "    x\n"
        "  end\n"
        "end\n"
        "\n"
        "puts(C.new.f)\n";
    SpAstNode *mn_f;
    SpAstNode *mn_g;
    SpNodeId name_f;
    SpNodeId name_g;

    ASSERT_TRUE(sp_arena_init(&a, 1 << 20));
    if (!resolve_str(&a, &diag, src, &ast, &prog, &rp)) {
        printf("ECHEC %s:%d : resolve_str refuse : %s\n", __FILE__,
               __LINE__, diag.msg);
        sp_test_failures++;
        sp_arena_destroy(&a);
        return;
    }
    ASSERT_EQ(rp.method_count, 2);
    ASSERT_EQ(rp.methods[0].local_count, 1);
    ASSERT_EQ(rp.methods[1].local_count, 1);
    /* le noeud NAME 'x' de f et de g pointent le slot 0 de LEUR
     * méthode : même index, tables de slots différentes */
    mn_f = nodep(&ast, rp.methods[0].node);
    mn_g = nodep(&ast, rp.methods[1].node);
    ASSERT_TRUE(mn_f->first_child != SP_NODE_INVALID);
    ASSERT_TRUE(mn_g->first_child != SP_NODE_INVALID);
    /* corps : le statement expression porte le NAME ; on descend */
    {
        SpAstNode *stmt_f = nodep(&ast, mn_f->first_child);
        SpAstNode *stmt_g = nodep(&ast, mn_g->first_child);

        ASSERT_TRUE(stmt_f->first_child != SP_NODE_INVALID);
        ASSERT_TRUE(stmt_g->first_child != SP_NODE_INVALID);
        name_f = stmt_f->first_child; /* assign */
        name_g = stmt_g->first_child;
        {
            SpAstNode *as_f = nodep(&ast, name_f);
            SpAstNode *as_g = nodep(&ast, name_g);

            ASSERT_TRUE(as_f->kind == SP_NODE_ASSIGN);
            ASSERT_TRUE(as_g->kind == SP_NODE_ASSIGN);
            {
                SpAstNode *tgt_f = nodep(&ast, as_f->first_child);
                SpAstNode *tgt_g = nodep(&ast, as_g->first_child);

                ASSERT_TRUE(tgt_f->kind == SP_NODE_NAME);
                ASSERT_TRUE(tgt_g->kind == SP_NODE_NAME);
                ASSERT_EQ(tgt_f->op, (long long)SP_RSLT_LOCAL);
                ASSERT_EQ(tgt_g->op, (long long)SP_RSLT_LOCAL);
                ASSERT_EQ(tgt_f->ival, 0);
                ASSERT_EQ(tgt_g->ival, 0);
            }
        }
    }
    sp_arena_destroy(&a);
}

/* Résolution en place : param, ivar, classe, appel. */
static void test_resolution_marks(void)
{
    SpArena a;
    SpDiag diag = {0};
    SpAst ast;
    SpNodeId prog = SP_NODE_INVALID;
    SpProgram rp;
    const char *src =
        "class Point\n"
        "  def dist(other)\n"
        "    @x + other\n"
        "  end\n"
        "end\n"
        "\n"
        "p = Point.new\n"
        "puts(p.dist(1))\n";
    SpAstNode *mn;

    ASSERT_TRUE(sp_arena_init(&a, 1 << 20));
    if (!resolve_str(&a, &diag, src, &ast, &prog, &rp)) {
        printf("ECHEC %s:%d : resolve_str refuse : %s\n", __FILE__,
               __LINE__, diag.msg);
        sp_test_failures++;
        sp_arena_destroy(&a);
        return;
    }
    mn = nodep(&ast, rp.methods[0].node);
    /* corps = deuxième enfant après PARAM ; expression binaire */
    {
        SpAstNode *body = nodep(&ast, mn->last_child);
        SpAstNode *bin = nodep(&ast, body->first_child);
        SpAstNode *l = nodep(&ast, bin->first_child);
        SpAstNode *r = nodep(&ast, bin->last_child);

        ASSERT_TRUE(bin->kind == SP_NODE_BINARY);
        ASSERT_TRUE(l->kind == SP_NODE_IVAR_REF);
        ASSERT_EQ(l->op, (long long)SP_RSLT_IVAR);
        ASSERT_TRUE(l->ival >= 0);
        ASSERT_TRUE(r->kind == SP_NODE_NAME);
        ASSERT_EQ(r->op, (long long)SP_RSLT_PARAM);
        ASSERT_EQ(r->ival, 0);
    }
    sp_arena_destroy(&a);
}

/* ---------------------------------------------------------------- */
/* Contexte et pureté des contrats                                   */
/* ---------------------------------------------------------------- */

static void test_contract_context_ok(void)
{
    static const char *const ok_cases[] = {
        "class C\n"
        "  def f(n)\n"
        "    require pos: n > 0\n"
        "    @v = n\n"
        "  ensure\n"
        "    result == n\n"
        "  ensure\n"
        "    old(@v) == n\n"
        "  end\n"
        "end\n"
        "puts(C.new.f(1))\n",
        "class C\n"
        "  invariant non_neg: @v >= 0\n"
        "  def initialize(n)\n"
        "    @v = n\n"
        "  end\n"
        "end\n"
        "C.new(1)\n",
        "class C\n"
        "  def f(n)\n"
        "    require s: self == self && !false && -1 < 0\n"
        "    n\n"
        "  end\n"
        "end\n"
        "puts(C.new.f(1))\n",
        "class C\n"
        "  def f(a)\n"
        "    require len: a.length == 1\n"
        "    a\n"
        "  end\n"
        "end\n"
        "puts(C.new.f([1]))\n",
    };
    size_t i;

    for (i = 0; i < sizeof(ok_cases) / sizeof(ok_cases[0]); i++) {
        SpArena a;
        SpDiag diag = {0};
        SpAst ast;
        SpNodeId prog = SP_NODE_INVALID;
        SpProgram rp;

        memset(&rp, 0, sizeof(rp));

        ASSERT_TRUE(sp_arena_init(&a, 1 << 20));
        if (!resolve_str(&a, &diag, ok_cases[i], &ast, &prog, &rp)) {
            printf("ECHEC %s:%d : cas valide %zu refuse : %s\n",
                   __FILE__, __LINE__, i, diag.msg);
            sp_test_failures++;
            sp_arena_destroy(&a);
            continue;
        }
        sp_arena_destroy(&a);
    }
}

static void test_contract_context_bad(void)
{
    static const struct {
        const char *src;
        SpErrorCode code;
    } bad_cases[] = {
        /* result hors ensure */
        { "class C\n"
          "  def f(n)\n"
          "    require r: result == n\n"
          "    n\n"
          "  end\n"
          "end\n",
          SP_ERR_RESOLVE },
        /* old dans require */
        { "class C\n"
          "  def f(n)\n"
          "    require o: old(n) == n\n"
          "    n\n"
          "  end\n"
          "end\n",
          SP_ERR_RESOLVE },
        /* old(result) */
        { "class C\n"
          "  def f(n)\n"
          "    n\n"
          "  ensure\n"
          "    old(result) == n\n"
          "  end\n"
          "end\n",
          SP_ERR_RESOLVE },
        /* old imbriqué */
        { "class C\n"
          "  def f(n)\n"
          "    @v = n\n"
          "    n\n"
          "  ensure\n"
          "    old(old(@v)) == n\n"
          "  end\n"
          "end\n",
          SP_ERR_RESOLVE },
        /* result dans un invariant */
        { "class C\n"
          "  invariant r: result == 1\n"
          "  def f\n"
          "    1\n"
          "  end\n"
          "end\n",
          SP_ERR_RESOLVE },
        /* result dans initialize (même en ensure) */
        { "class C\n"
          "  def initialize(n)\n"
          "    @v = n\n"
          "  ensure\n"
          "    result == n\n"
          "  end\n"
        "end\n",
          SP_ERR_RESOLVE },
        /* result nu dans le corps */
        { "class C\n"
          "  def f(n)\n"
          "    result\n"
          "  end\n"
          "end\n",
          SP_ERR_RESOLVE },
        /* old dans le corps */
        { "class C\n"
          "  def f(n)\n"
          "    old(n)\n"
          "  end\n"
          "end\n",
          SP_ERR_RESOLVE },
        /* locale interdite dans un contrat */
        { "class C\n"
          "  def f(n)\n"
          "    x = 1\n"
          "    require loc: x > 0\n"
          "    n\n"
          "  end\n"
          "end\n",
          SP_ERR_RESOLVE },
        /* appel utilisateur dans un contrat */
        { "class C\n"
          "  def g\n"
          "    1\n"
          "  end\n"
          "  def f(n)\n"
          "    require user: g == 1\n"
          "    n\n"
          "  end\n"
          "end\n",
          SP_ERR_RESOLVE },
        /* appel avec recepteur non whitelisté dans un contrat */
        { "class C\n"
          "  def f(n)\n"
          "    require c: n.foo == 1\n"
          "    n\n"
          "  end\n"
          "end\n",
          SP_ERR_RESOLVE },
        /* length avec argument dans un contrat */
        { "class C\n"
          "  def f(a)\n"
          "    require len: a.length(1) == 1\n"
          "    a\n"
          "  end\n"
          "end\n",
          SP_ERR_RESOLVE },
        /* affectation dans un contrat */
        { "class C\n"
          "  def f(n)\n"
          "    require as: (@v = 1) == 1\n"
          "    n\n"
          "  end\n"
          "end\n",
          SP_ERR_RESOLVE },
        /* tableau dans un contrat */
        { "class C\n"
          "  def f(n)\n"
          "    require arr: [1] == [1]\n"
          "    n\n"
          "  end\n"
          "end\n",
          SP_ERR_RESOLVE },
        /* return dans un contrat */
        { "class C\n"
          "  def f(n)\n"
          "    require ret: return == 1\n"
          "    n\n"
          "  end\n"
          "end\n",
          SP_ERR_RESOLVE },
        /* break dans un contrat */
        { "class C\n"
          "  def f(n)\n"
          "    require brk: break == 1\n"
          "    n\n"
          "  end\n"
          "end\n",
          SP_ERR_RESOLVE },
    };
    size_t i;

    for (i = 0; i < sizeof(bad_cases) / sizeof(bad_cases[0]); i++) {
        SpArena a;
        SpDiag diag = {0};
        SpAst ast;
        SpNodeId prog = SP_NODE_INVALID;

        ASSERT_TRUE(sp_arena_init(&a, 1 << 20));
        if (!parse_only(&a, &diag, bad_cases[i].src, &ast, &prog)) {
            /* return/break n'ont pas de production d'expression :
             * refus au parse, ce qui satisfait aussi l'interdit */
            ASSERT_STATUS(diag.code, sp_exit_code(SP_ERR_SYNTAX));
        } else if (sp_resolve(&a, &diag, &ast, prog, &(SpProgram){0})) {
            printf("ECHEC %s:%d : cas %zu resolu alors qu'attendu %d\n",
                   __FILE__, __LINE__, i,
                   sp_exit_code(bad_cases[i].code));
            sp_test_failures++;
        } else {
            ASSERT_TRUE(diag.has_error);
            if (diag.has_error) {
                ASSERT_STATUS(diag.code,
                              sp_exit_code(bad_cases[i].code));
            }
        }
        sp_arena_destroy(&a);
    }
}

/* Réécriture des références de contrat : RESULT et OLD sont marqués
 * (CP-07 point 5), old(arg) marque son sous-arbre comme référence
 * d'ivar. */
static void test_contract_marks(void)
{
    SpArena a;
    SpDiag diag = {0};
    SpAst ast;
    SpNodeId prog = SP_NODE_INVALID;
    SpProgram rp;
    const char *src =
        "class C\n"
        "  def f(n)\n"
        "    @v = n\n"
        "    n\n"
        "  ensure\n"
        "    result == n\n"
        "  ensure\n"
        "    old(@v) == n\n"
        "  end\n"
        "end\n"
        "puts(C.new.f(1))\n";
    SpAstNode *mn;

    ASSERT_TRUE(sp_arena_init(&a, 1 << 20));
    if (!resolve_str(&a, &diag, src, &ast, &prog, &rp)) {
        printf("ECHEC %s:%d : resolve_str refuse : %s\n", __FILE__,
               __LINE__, diag.msg);
        sp_test_failures++;
        sp_arena_destroy(&a);
        return;
    }
    mn = nodep(&ast, rp.methods[0].node);
    {
        SpNodeId k = mn->first_child;
        int ensure_count = 0;

        while (k != SP_NODE_INVALID) {
            SpAstNode *kn = nodep(&ast, k);
            SpAstNode *knext = NULL;

            if (kn->kind == SP_NODE_CONTRACT &&
                kn->op == (long long)SP_TOK_KW_ENSURE) {
                SpAstNode *expr = nodep(&ast, kn->first_child);
                SpAstNode *lhs;

                ASSERT_TRUE(expr->kind == SP_NODE_BINARY);
                lhs = nodep(&ast, expr->first_child);
                if (ensure_count == 0) {
                    /* result == n : RESULT marqué */
                    ASSERT_TRUE(lhs->kind == SP_NODE_RESULT);
                    ASSERT_EQ(lhs->op, (long long)SP_RSLT_RESULT);
                } else {
                    /* old(@v) == n : OLD marqué, capture d'ivar marquée */
                    SpAstNode *capture;

                    ASSERT_TRUE(lhs->kind == SP_NODE_OLD);
                    ASSERT_EQ(lhs->op, (long long)SP_RSLT_OLD);
                    capture = nodep(&ast, lhs->first_child);
                    ASSERT_TRUE(capture->kind == SP_NODE_IVAR_REF);
                    ASSERT_EQ(capture->op, (long long)SP_RSLT_IVAR);
                    ASSERT_TRUE(capture->ival >= 0);
                }
                ensure_count++;
            }
            knext = sp_ast_get(&ast, k);
            k = knext != NULL ? knext->next_sibling : SP_NODE_INVALID;
        }
        ASSERT_EQ(ensure_count, 2);
    }
    sp_arena_destroy(&a);
}

/* ---------------------------------------------------------------- */
/* Contrôle de flux                                                  */
/* ---------------------------------------------------------------- */

static void test_control_flow_context(void)
{
    static const char *const ok_cases[] = {
        "class C\n"
        "  def f(n)\n"
        "    while n > 0\n"
        "      n = n - 1\n"
        "      break\n"
        "    end\n"
        "    n\n"
        "  end\n"
        "end\n"
        "puts(C.new.f(1))\n",
        "class C\n"
        "  def f(n)\n"
        "    while n > 0\n"
        "      n = n - 1\n"
        "      next\n"
        "    end\n"
        "    n\n"
        "  end\n"
        "end\n"
        "puts(C.new.f(1))\n",
        "class C\n"
        "  def f(n)\n"
        "    return n\n"
        "  end\n"
        "end\n"
        "puts(C.new.f(1))\n",
        "class C\n"
        "  def initialize\n"
        "    @v = 0\n"
        "    return\n"
        "  end\n"
        "end\n"
        "C.new\n",
        /* while de premier niveau : break/next légaux (boucle) */
        "n = 3\n"
        "while n > 0\n"
        "  n = n - 1\n"
        "  break\n"
        "end\n"
        "puts(n)\n",
        /* return imbriqué dans un if d'une méthode : légal */
        "class C\n"
        "  def f(n)\n"
        "    if n > 0\n"
        "      return 1\n"
        "    end\n"
        "    0\n"
        "  end\n"
        "end\n"
        "puts(C.new.f(1))\n",
    };
    static const struct {
        const char *src;
        SpErrorCode code;
    } bad_cases[] = {
        { "return 1\n", SP_ERR_RESOLVE },
        { "break\n", SP_ERR_RESOLVE },
        { "next\n", SP_ERR_RESOLVE },
        { "class C\n"
          "  def f(n)\n"
          "    break\n"
          "  end\n"
          "end\n",
          SP_ERR_RESOLVE },
        { "class C\n"
          "  def f(n)\n"
          "    if n > 0\n"
          "      break\n"
          "    end\n"
          "    n\n"
          "  end\n"
          "end\n",
          SP_ERR_RESOLVE },
        /* return dans un if de premier niveau : le bloc ne doit pas
         * faire croire à un contexte de méthode */
        { "if 1 == 1\n"
          "  return 1\n"
          "end\n",
          SP_ERR_RESOLVE },
        /* return dans un while de premier niveau */
        { "while 1 == 1\n"
          "  return 1\n"
          "end\n",
          SP_ERR_RESOLVE },
    };
    size_t i;

    for (i = 0; i < sizeof(ok_cases) / sizeof(ok_cases[0]); i++) {
        SpArena a;
        SpDiag diag = {0};
        SpAst ast;
        SpNodeId prog = SP_NODE_INVALID;
        SpProgram rp;

        memset(&rp, 0, sizeof(rp));

        ASSERT_TRUE(sp_arena_init(&a, 1 << 20));
        if (!resolve_str(&a, &diag, ok_cases[i], &ast, &prog,
                         &rp)) {
            printf("ECHEC %s:%d : cas valide %zu refuse : %s\n",
                   __FILE__, __LINE__, i, diag.msg);
            sp_test_failures++;
            sp_arena_destroy(&a);
            continue;
        }
        sp_arena_destroy(&a);
    }
    for (i = 0; i < sizeof(bad_cases) / sizeof(bad_cases[0]); i++) {
        SpArena a;
        SpDiag diag = {0};
        SpAst ast;
        SpNodeId prog = SP_NODE_INVALID;

        ASSERT_TRUE(sp_arena_init(&a, 1 << 20));
        if (!parse_only(&a, &diag, bad_cases[i].src, &ast, &prog)) {
            ASSERT_STATUS(diag.code, sp_exit_code(SP_ERR_SYNTAX));
        } else {
            ASSERT_TRUE(!sp_resolve(&a, &diag, &ast, prog,
                                    &(SpProgram){0}));
            ASSERT_TRUE(diag.has_error);
            if (diag.has_error) {
                ASSERT_STATUS(diag.code,
                              sp_exit_code(bad_cases[i].code));
            }
        }
        sp_arena_destroy(&a);
    }
}

/* ---------------------------------------------------------------- */
/* Unicité, héritage, arité                                          */
/* ---------------------------------------------------------------- */

static void test_uniqueness_and_inheritance(void)
{
    static const struct {
        const char *src;
        SpErrorCode code;
    } bad_cases[] = {
        /* réouverture de classe */
        { "class A\n"
          "  def f\n"
          "    1\n"
          "  end\n"
          "end\n"
          "class A\n"
          "end\n",
          SP_ERR_RESOLVE },
        /* méthode dupliquée */
        { "class A\n"
          "  def f\n"
          "    1\n"
          "  end\n"
          "  def f\n"
          "    2\n"
          "  end\n"
          "end\n",
          SP_ERR_RESOLVE },
        /* paramètre dupliqué */
        { "class A\n"
          "  def f(n, n)\n"
          "    n\n"
          "  end\n"
          "end\n",
          SP_ERR_RESOLVE },
        /* parent défini après l'enfant */
        { "class B < A\n"
          "  def f\n"
          "    1\n"
          "  end\n"
          "end\n"
          "class A\n"
          "end\n",
          SP_ERR_RESOLVE },
        /* parent inconnu */
        { "class B < Z\n"
          "  def f\n"
          "    1\n"
          "  end\n"
          "end\n",
          SP_ERR_RESOLVE },
        /* arité : l'ancêtre avec contrats impose la sienne */
        { "class A\n"
          "  def f(n)\n"
          "    require pos: n > 0\n"
          "    n\n"
          "  end\n"
          "end\n"
          "class B < A\n"
          "  def f(n, extra)\n"
          "    n\n"
          "  end\n"
          "end\n",
          SP_ERR_RESOLVE },
        /* arité à travers une redéfinition intermédiaire SANS
         * contrats : les contrats de A restent hérités par D */
        { "class A\n"
          "  def f(n)\n"
          "    require pos: n > 0\n"
          "    n\n"
          "  end\n"
          "end\n"
          "class B < A\n"
          "  def f(n)\n"
          "    n\n"
          "  end\n"
          "end\n"
          "class D < B\n"
          "  def f(n, m)\n"
          "    n\n"
          "  end\n"
          "end\n",
          SP_ERR_RESOLVE },
    };
    static const char *const ok_cases[] = {
        /* redéfinition SANS contrats dans l'ancêtre : arité libre */
        "class A\n"
        "  def f(n)\n"
        "    n\n"
        "  end\n"
        "end\n"
        "class B < A\n"
        "  def f(n, extra)\n"
        "    n\n"
        "  end\n"
        "end\n",
        /* arité respectée avec contrats hérités */
        "class A\n"
        "  def f(n)\n"
        "    require pos: n > 0\n"
        "    n\n"
        "  end\n"
        "end\n"
        "class B < A\n"
        "  def f(n)\n"
        "    n\n"
        "  end\n"
        "end\n",
        /* classe vide puis utilisation */
        "class A\n"
        "end\n"
        "class B < A\n"
        "  def f\n"
        "    1\n"
        "  end\n"
        "end\n"
        "puts(B.new.f)\n",
        /* arité 1 conservée sur 3 niveaux avec contrats */
        "class A\n"
        "  def f(n)\n"
        "    require pos: n > 0\n"
        "    n\n"
        "  end\n"
        "end\n"
        "class B < A\n"
        "  def f(n)\n"
        "    n\n"
        "  end\n"
        "end\n"
        "class D < B\n"
        "  def f(n)\n"
        "    n\n"
        "  end\n"
        "end\n"
        "puts(D.new.f(1))\n",
        /* aucun contrat dans la chaîne : arité libre */
        "class A\n"
        "  def f(n)\n"
        "    n\n"
        "  end\n"
        "end\n"
        "class B < A\n"
        "  def f(n)\n"
        "    n\n"
        "  end\n"
        "end\n"
        "class D < B\n"
        "  def f(n, m)\n"
        "    n\n"
        "  end\n"
        "end\n"
        "puts(D.new.f(1, 2))\n",
    };
    size_t i;

    for (i = 0; i < sizeof(bad_cases) / sizeof(bad_cases[0]); i++) {
        SpArena a;
        SpDiag diag = {0};
        SpAst ast;
        SpNodeId prog = SP_NODE_INVALID;

        ASSERT_TRUE(sp_arena_init(&a, 1 << 20));
        if (!parse_only(&a, &diag, bad_cases[i].src, &ast, &prog)) {
            ASSERT_STATUS(diag.code, sp_exit_code(SP_ERR_SYNTAX));
        } else {
            ASSERT_TRUE(!sp_resolve(&a, &diag, &ast, prog,
                                    &(SpProgram){0}));
            ASSERT_TRUE(diag.has_error);
            if (diag.has_error) {
                ASSERT_STATUS(diag.code,
                              sp_exit_code(bad_cases[i].code));
            }
        }
        sp_arena_destroy(&a);
    }
    for (i = 0; i < sizeof(ok_cases) / sizeof(ok_cases[0]); i++) {
        SpArena a;
        SpDiag diag = {0};
        SpAst ast;
        SpNodeId prog = SP_NODE_INVALID;
        SpProgram rp;

        memset(&rp, 0, sizeof(rp));

        ASSERT_TRUE(sp_arena_init(&a, 1 << 20));
        if (!resolve_str(&a, &diag, ok_cases[i], &ast, &prog,
                         &rp)) {
            printf("ECHEC %s:%d : cas valide %zu refuse : %s\n",
                   __FILE__, __LINE__, i, diag.msg);
            sp_test_failures++;
            sp_arena_destroy(&a);
            continue;
        }
        sp_arena_destroy(&a);
    }
}

/* Appels nus : helper de la même classe (même défini plus bas) et
 * héritage acceptés ; nom inconnu -> SP_ERR_NAME. */
static void test_bare_calls(void)
{
    SpArena a;
    SpDiag diag = {0};
    SpAst ast;
    SpNodeId prog = SP_NODE_INVALID;
    SpProgram rp;
    static const char *const ok_src =
        "class C\n"
        "  def f\n"
        "    helper\n"
        "  end\n"
        "\n"
        "  def helper\n"
        "    1\n"
        "  end\n"
        "end\n"
        "\n"
        "class D < C\n"
        "  def g\n"
        "    f\n"
        "  end\n"
        "end\n"
        "\n"
        "puts(D.new.g)\n"
        "puts\n"
        "print\n";
    static const struct {
        const char *src;
        SpErrorCode code;
    } bad_cases[] = {
        { "eval(\"1 + 1\")\n", SP_ERR_NAME },
        { "class C\n"
          "  def f\n"
          "    nosuch\n"
          "  end\n"
          "end\n",
          SP_ERR_NAME },
        { "class C\n"
          "  def f\n"
          "    nosuch(1)\n"
          "  end\n"
          "end\n",
          SP_ERR_NAME },
        /* classe inconnue dans une expression */
        { "puts(Z.new)\n", SP_ERR_NAME },
    };

    ASSERT_TRUE(sp_arena_init(&a, 1 << 20));
    if (!resolve_str(&a, &diag, ok_src, &ast, &prog, &rp)) {
        printf("ECHEC %s:%d : resolve_str refuse ok_src : %s\n",
               __FILE__, __LINE__, diag.msg);
        sp_test_failures++;
        sp_arena_destroy(&a);
        return;
    }
    sp_arena_destroy(&a);

    for (size_t i = 0; i < sizeof(bad_cases) / sizeof(bad_cases[0]);
         i++) {
        SpDiag diag2 = {0};

        ASSERT_TRUE(sp_arena_init(&a, 1 << 20));
        if (!parse_only(&a, &diag2, bad_cases[i].src, &ast, &prog)) {
            ASSERT_STATUS(diag2.code, sp_exit_code(SP_ERR_SYNTAX));
        } else {
            ASSERT_TRUE(!sp_resolve(&a, &diag2, &ast, prog,
                                    &(SpProgram){0}));
            ASSERT_TRUE(diag2.has_error);
            if (diag2.has_error) {
                ASSERT_STATUS(diag2.code,
                              sp_exit_code(bad_cases[i].code));
            }
        }
        sp_arena_destroy(&a);
    }
}

/* Régression : plusieurs locales déclarées par des affectations
 * imbriquées dans UNE seule instruction (capacité du tableau de
 * locales autrefois déduite du nombre d'enfants directs). */
static void test_nested_assign_locals(void)
{
    static const char *const cases[] = {
        "class C\n"
        "  def f(n)\n"
        "    a = (b = (c = (d = (e = n))))\n"
        "    a + b + c + d + e\n"
        "  end\n"
        "end\n"
        "puts(C.new.f(1))\n",
        "a = (b = (c = (d = (e = (f = 1)))))\n"
        "puts(a + b + c + d + e + f)\n",
    };
    size_t i;

    for (i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        SpArena a;
        SpDiag diag = {0};
        SpAst ast;
        SpNodeId prog = SP_NODE_INVALID;
        SpProgram rp;

        ASSERT_TRUE(sp_arena_init(&a, 1 << 20));
        if (!resolve_str(&a, &diag, cases[i], &ast, &prog, &rp)) {
            printf("ECHEC %s:%d : cas %zu refuse : %s\n", __FILE__,
                   __LINE__, i, diag.msg);
            sp_test_failures++;
            sp_arena_destroy(&a);
            continue;
        }
        if (i == 0) {
            ASSERT_EQ(rp.methods[0].local_count, 5);
        } else {
            (void)rp;
        }
        sp_arena_destroy(&a);
    }
}

/* ---------------------------------------------------------------- */
/* Limites et OOM                                                    */
/* ---------------------------------------------------------------- */

static void test_depth_limit(void)
{
    SpArena a;
    SpDiag diag = {0};
    SpAst ast;
    SpNodeId prog = SP_NODE_INVALID;
    static char big[8192];
    size_t off = 0;
    size_t i;

    /* 1000 additions imbriquées : au-delà de SP_MAX_SYNTAX_DEPTH */
    for (i = 0; i < 1000; i++) {
        big[off++] = '(';
    }
    big[off++] = '1';
    for (i = 0; i < 1000; i++) {
        big[off++] = ')';
    }
    big[off++] = '\n';
    big[off] = '\0';

    /* chaîne gauche de 600 termes : le parser la construit sans
     * récursion (AST profond), le resolver la refuse avec une
     * position précise (limite documentée, LIM-029) */
    {
        static char chain[8192];
        size_t coff = 0;

        coff += (size_t)snprintf(chain, sizeof(chain), "x = 1");
        for (i = 0; i < 599; i++) {
            coff += (size_t)snprintf(chain + coff, sizeof(chain) - coff,
                                     " + 1");
        }
        chain[coff++] = '\n';
        chain[coff] = '\0';
        ASSERT_TRUE(sp_arena_init(&a, 1 << 20));
        ASSERT_TRUE(parse_only(&a, &diag, chain, &ast, &prog));
        ASSERT_TRUE(!sp_resolve(&a, &diag, &ast, prog,
                                &(SpProgram){0}));
        ASSERT_TRUE(diag.has_error);
        ASSERT_STATUS(diag.code, sp_exit_code(SP_ERR_LIMIT));
        ASSERT_EQ(diag.line, 1);
        ASSERT_TRUE(diag.col > 0);
        sp_arena_destroy(&a);
    }

    ASSERT_TRUE(sp_arena_init(&a, 1 << 20));
    if (!parse_only(&a, &diag, big, &ast, &prog)) {
        /* refusé au parse : SP_MAX_SYNTAX_DEPTH du parser */
        ASSERT_STATUS(diag.code, sp_exit_code(SP_ERR_LIMIT));
    } else {
        /* sinon le resolver doit refuser à son tour */
        ASSERT_TRUE(!sp_resolve(&a, &diag, &ast, prog, &(SpProgram){0}));
        ASSERT_STATUS(diag.code, sp_exit_code(SP_ERR_LIMIT));
    }
    sp_arena_destroy(&a);
}

static void test_oom(void)
{
    static const char *const src =
        "class C\n"
        "  def f(n)\n"
        "    @v = n\n"
        "  end\n"
        "end\n"
        "puts(C.new.f(1))\n";
    size_t n;

    for (n = 1; n <= 40; n++) {
        SpArena a;
        SpDiag diag = {0};
        SpAst ast;
        SpNodeId prog = SP_NODE_INVALID;
        SpProgram rp;
        bool ok;

        ASSERT_TRUE(sp_arena_init(&a, 1 << 20));
        sp_arena_test_arm(n);
        ok = resolve_str(&a, &diag, src, &ast, &prog, &rp);
        sp_arena_test_arm(0); /* désarme si non consommé */
        if (ok) {
            /* le hook n'a pas été consommé : la résolution n'a pas
             * fait autant d'allocations */
        } else {
            ASSERT_TRUE(diag.has_error);
            ASSERT_STATUS(diag.code, sp_exit_code(SP_ERR_OUT_OF_MEMORY));
        }
        sp_arena_destroy(&a);
    }
}

/* ---------------------------------------------------------------- */
/* Fixtures tests/errors de niveau resolver                           */
/* ---------------------------------------------------------------- */

static void check_fixture(SpArena *a, const char *name,
                          SpErrorCode expected)
{
    char path[128];
    char src[4096];
    FILE *f;
    size_t got;
    SpDiag diag = {0};
    SpAst ast;
    SpNodeId prog = SP_NODE_INVALID;
    SpProgram rp;

    snprintf(path, sizeof(path), "tests/errors/%s.rb", name);
    f = fopen(path, "rb");
    if (f == NULL) {
        printf("ECHEC %s:%d : fixture introuvable %s\n", __FILE__,
               __LINE__, path);
        sp_test_failures++;
        return;
    }
    got = fread(src, 1, sizeof(src) - 1, f);
    fclose(f);
    src[got] = '\0';

    ASSERT_TRUE(sp_ast_init(&ast, a));
    {
        SpParser p;

        if (!sp_parser_init(&p, src, got, a, &diag, &ast)) {
            printf("ECHEC %s:%d : parse init %s\n", __FILE__, __LINE__,
                   name);
            sp_test_failures++;
            return;
        }
        if (!sp_parser_run(&p, &prog)) {
            printf("ECHEC %s:%d : parse %s (attendu : resolvable)\n",
                   __FILE__, __LINE__, name);
            sp_test_failures++;
            return;
        }
    }
    if (sp_resolve(a, &diag, &ast, prog, &rp)) {
        printf("ECHEC %s:%d : %s resolu (attendu %s)\n", __FILE__,
               __LINE__, name, sp_error_name(expected));
        sp_test_failures++;
        return;
    }
    ASSERT_TRUE(diag.has_error);
    if (diag.has_error) {
        if (sp_exit_code(diag.code) != sp_exit_code(expected)) {
            printf("ECHEC %s:%d : %s : diag='%s' (%d) attendu %d\n",
                   __FILE__, __LINE__, name, diag.msg,
                   sp_exit_code(diag.code), sp_exit_code(expected));
            sp_test_failures++;
        }
    }
}

static void test_resolve_fixtures(void)
{
    static const struct {
        const char *name;
        SpErrorCode code;
    } fixtures[] = {
        { "old_in_require", SP_ERR_RESOLVE },
        { "result_in_invariant", SP_ERR_RESOLVE },
        { "old_of_result", SP_ERR_RESOLVE },
        { "result_in_initialize", SP_ERR_RESOLVE },
        { "return_top_level", SP_ERR_RESOLVE },
        { "break_outside_loop", SP_ERR_RESOLVE },
        { "class_reopen", SP_ERR_RESOLVE },
        { "method_duplicate", SP_ERR_RESOLVE },
        { "parent_after_child", SP_ERR_RESOLVE },
        /* CP-74 : `require "fichier"` est désormais accepté (chargement
         * au runtime) — plus de fixture d'échec ici (ISS-014 clos). */
        { "unsupported_eval", SP_ERR_NAME },
    };
    size_t i;

    for (i = 0; i < sizeof(fixtures) / sizeof(fixtures[0]); i++) {
        SpArena a;

        ASSERT_TRUE(sp_arena_init(&a, 1 << 20));
        check_fixture(&a, fixtures[i].name, fixtures[i].code);
        sp_arena_destroy(&a);
    }
}

/* L'exemple de référence se résout (contrats d'Account valides). */
static void test_account_resolves(void)
{
    SpArena a;
    SpDiag diag = {0};
    SpAst ast;
    SpNodeId prog = SP_NODE_INVALID;
    SpProgram rp;
    char src[8192];
    FILE *f;
    size_t got;

    f = fopen("examples/account.rb", "rb");
    ASSERT_TRUE(f != NULL);
    if (f == NULL) {
        return;
    }
    got = fread(src, 1, sizeof(src) - 1, f);
    fclose(f);
    src[got] = '\0';

    ASSERT_TRUE(sp_arena_init(&a, 1 << 20));
    if (!resolve_str(&a, &diag, src, &ast, &prog, &rp)) {
        printf("ECHEC %s:%d : resolve_str refuse : %s\n", __FILE__,
               __LINE__, diag.msg);
        sp_test_failures++;
        sp_arena_destroy(&a);
        return;
    }
    ASSERT_TRUE(rp.class_count >= 1);
    sp_arena_destroy(&a);
}

/* Contrat d'API : sur échec, *out reste inchangé (les tables
 * partielles ne sont jamais publiées). */
static void test_out_untouched_on_error(void)
{
    SpArena a;
    SpDiag diag = {0};
    SpAst ast;
    SpNodeId prog = SP_NODE_INVALID;
    SpProgram sentinel;
    const char *src =
        "class A\n"
        "  def f\n"
        "    1\n"
        "  end\n"
        "end\n"
        "class A\n"
        "end\n";

    memset(&sentinel, 0x5A, sizeof(sentinel));
    ASSERT_TRUE(sp_arena_init(&a, 1 << 20));
    ASSERT_TRUE(parse_only(&a, &diag, src, &ast, &prog));
    ASSERT_TRUE(!sp_resolve(&a, &diag, &ast, prog, &sentinel));
    ASSERT_TRUE(diag.has_error);
    ASSERT_STATUS(diag.code, sp_exit_code(SP_ERR_RESOLVE));
    /* sentinelle intacte : aucune publication partielle */
    ASSERT_EQ(sentinel.program_node, (long long)0x5A5A5A5Au);
    sp_arena_destroy(&a);
}

/* Malformations internes : programme invalide. */
static void test_bad_program_node(void)
{
    SpArena a;
    SpDiag diag = {0};
    SpAst ast;

    ASSERT_TRUE(sp_arena_init(&a, 1 << 20));
    ASSERT_TRUE(sp_ast_init(&ast, &a));
    ASSERT_TRUE(!sp_resolve(&a, &diag, &ast, SP_NODE_INVALID,
                            &(SpProgram){0}));
    ASSERT_TRUE(diag.has_error);
    ASSERT_STATUS(diag.code, sp_exit_code(SP_ERR_INTERNAL));
    sp_arena_destroy(&a);
}

/* Slots de frame : les locales sont décalées APRÈS les paramètres
 * (bug de revue CP-09 : une locale indexée depuis 0 écrasait le
 * paramètre de même slot). `def f(a, b)` + locale `c` -> c = slot 2,
 * a = PARAM 0. */
static void test_local_slots_after_params(void)
{
    SpArena a;
    SpDiag diag = {0};
    SpAst ast;
    SpNodeId prog = SP_NODE_INVALID;
    SpProgram rp;
    const char *src =
        "class C\n"
        "  def f(a, b)\n"
        "    c = a + b\n"
        "    c + a\n"
        "  end\n"
        "end\n"
        "\n"
        "puts(C.new.f(1, 2))\n";
    SpAstNode *mn;

    ASSERT_TRUE(sp_arena_init(&a, 1 << 20));
    if (!resolve_str(&a, &diag, src, &ast, &prog, &rp)) {
        printf("ECHEC %s:%d : resolve_str refuse : %s\n", __FILE__,
               __LINE__, diag.msg);
        sp_test_failures++;
        sp_arena_destroy(&a);
        return;
    }
    ASSERT_EQ(rp.method_count, 1);
    ASSERT_EQ(rp.methods[0].param_count, 2);
    ASSERT_EQ(rp.methods[0].local_count, 1);
    mn = nodep(&ast, rp.methods[0].node);
    {
        /* corps : enfants PARAM, PARAM, puis instructions */
        SpNodeId body = SP_NODE_INVALID;
        SpNodeId c;
        SpAstNode *assign;
        SpAstNode *target;
        SpAstNode *rhs;
        SpAstNode *lparam;
        SpAstNode *rparam;

        for (c = mn->first_child; c != SP_NODE_INVALID;
             c = nodep(&ast, c)->next_sibling) {
            SpAstNode *cn = nodep(&ast, c);

            if (cn->kind != SP_NODE_PARAM && cn->kind != SP_NODE_CONTRACT) {
                body = c;
                break;
            }
        }
        ASSERT_TRUE(body != SP_NODE_INVALID);
        assign = nodep(&ast, nodep(&ast, body)->first_child);
        ASSERT_TRUE(assign->kind == SP_NODE_ASSIGN);
        target = nodep(&ast, assign->first_child);
        rhs = nodep(&ast, assign->last_child);
        ASSERT_TRUE(target->kind == SP_NODE_NAME);
        ASSERT_EQ(target->op, (long long)SP_RSLT_LOCAL);
        ASSERT_EQ(target->ival, 2); /* param_count + 0 */
        lparam = nodep(&ast, rhs->first_child);
        rparam = nodep(&ast, rhs->last_child);
        ASSERT_TRUE(lparam->kind == SP_NODE_NAME);
        ASSERT_EQ(lparam->op, (long long)SP_RSLT_PARAM);
        ASSERT_EQ(lparam->ival, 0);
        ASSERT_EQ(rparam->op, (long long)SP_RSLT_PARAM);
        ASSERT_EQ(rparam->ival, 1);
    }
    sp_arena_destroy(&a);
}

/* CP-24 — portées de blocs pures : paramètres du bloc + locales
 * internes uniquement ; return/break/next interdits ; le noeud
 * BLOCK_LIT porte op = param_count, ival = local_count. */
static void test_block_scopes(void)
{
    SpArena a;
    SpDiag diag = {0};
    SpAst ast;
    SpNodeId prog = SP_NODE_INVALID;
    SpProgram rp;

    ASSERT_TRUE(sp_arena_init(&a, 1 << 20));
    /* bloc valide : paramètre + locale interne résolus */
    ASSERT_TRUE(resolve_str(&a, &diag,
                            "a = [1]\na.each { |x| y = x + 1\np(y) }\n",
                            &ast, &prog, &rp));
    /* référence à une locale englobante -> SP_ERR_NAME (bloc pur) */
    memset(&diag, 0, sizeof(diag));
    ASSERT_TRUE(!resolve_str(&a, &diag,
                             "z = 5\na = [1]\na.each { |x| p(z) }\n",
                             &ast, &prog, &rp));
    ASSERT_STATUS(diag.code, sp_exit_code(SP_ERR_NAME));
    /* return dans un bloc -> SP_ERR_RESOLVE */
    memset(&diag, 0, sizeof(diag));
    ASSERT_TRUE(!resolve_str(&a, &diag,
                             "a = [1]\na.each { |x| return x }\n",
                             &ast, &prog, &rp));
    ASSERT_STATUS(diag.code, sp_exit_code(SP_ERR_RESOLVE));
    /* break dans un bloc -> SP_ERR_RESOLVE */
    memset(&diag, 0, sizeof(diag));
    ASSERT_TRUE(!resolve_str(&a, &diag,
                             "a = [1]\na.each { |x| break }\n",
                             &ast, &prog, &rp));
    ASSERT_STATUS(diag.code, sp_exit_code(SP_ERR_RESOLVE));
    /* paramètre dupliqué -> SP_ERR_RESOLVE */
    memset(&diag, 0, sizeof(diag));
    ASSERT_TRUE(!resolve_str(&a, &diag,
                             "a = [1]\na.each { |x, x| p(x) }\n",
                             &ast, &prog, &rp));
    ASSERT_STATUS(diag.code, sp_exit_code(SP_ERR_RESOLVE));
    /* op/ival du noeud BLOCK_LIT : 1 paramètre, 1 locale (y) */
    memset(&diag, 0, sizeof(diag));
    ASSERT_TRUE(resolve_str(&a, &diag, "b = {|x| y = x\np(y) }\n",
                            &ast, &prog, &rp));
    {
        SpAstNode *p = sp_ast_get(&ast, prog);
        SpNodeId s = sp_ast_child(&ast, p, 0);
        SpNodeId asg = sp_ast_child(&ast, sp_ast_get(&ast, s), 0);
        SpNodeId bl = sp_ast_child(&ast, sp_ast_get(&ast, asg), 1);
        SpAstNode *bn = sp_ast_get(&ast, bl);

        ASSERT_EQ(bn->kind, SP_NODE_BLOCK_LIT);
        ASSERT_EQ(bn->op, 1);
        ASSERT_EQ(bn->ival, 1);
    }
    sp_arena_destroy(&a);
}

int main(void)
{
    SP_TEST_BEGIN_RUN("resolve_test");
    test_program_tables();
    test_independent_local_slots();
    test_local_slots_after_params();
    test_resolution_marks();
    test_contract_context_ok();
    test_contract_marks();
    test_contract_context_bad();
    test_control_flow_context();
    test_uniqueness_and_inheritance();
    test_bare_calls();
    test_nested_assign_locals();
    test_depth_limit();
    test_oom();
    test_resolve_fixtures();
    test_account_resolves();
    test_out_untouched_on_error();
    test_bad_program_node();
    test_block_scopes();
    SP_TEST_END_RUN();
}
