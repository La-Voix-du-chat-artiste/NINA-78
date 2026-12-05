/* class_test.c — classes, objets, méthodes, héritage (CP-09).
 *
 * Vérifie par valeurs (pattern « erreur si faux ») :
 *  - dispatch dynamique : méthode de la classe réelle, surcharge,
 *    héritage parent -> enfant (profondeur > 1) ;
 *  - frames de méthode : paramètres liés par position, locales
 *    indépendantes entre méthodes et entre instances, self correct ;
 *  - ivars par objet, absente -> nil, top-level intact ;
 *  - Class#new : initialize appelé, valeur de retour ignorée, objet
 *    jamais publié en cas d'échec (arité, erreur dans le corps) ;
 *  - erreurs : méthode inconnue (SP_ERR_NAME), arité (SP_ERR_ARITY),
 *    initialize explicite (refusé au resolver et au runtime),
 *    méthode de classe autre que new (SP_ERR_NAME) ;
 *  - limites : récursion profonde -> SP_ERR_LIMIT, jamais de crash ;
 *  - pas de comptage : un programme classique termine sous budget.
 */
#include <stdio.h>
#include <string.h>

#include "eval.h"
#include "parser.h"
#include "resolve.h"
#include "test.h"

int sp_test_failures = 0;

static bool run_l(SpArena *a, SpDiag *diag, const char *src,
                  const SpEvalLimits *limits)
{
    SpParser p;
    SpAst ast;
    SpNodeId prog = SP_NODE_INVALID;
    SpProgram rp;

    if (!sp_ast_init(&ast, a) ||
        !sp_parser_init(&p, src, strlen(src), a, diag, &ast)) {
        return false;
    }
    if (!sp_parser_run(&p, &prog)) {
        return false;
    }
    if (!sp_resolve(a, diag, &ast, prog, &rp)) {
        return false;
    }
    return sp_eval_program(a, diag, &ast, &rp, limits);
}

static bool run(SpArena *a, SpDiag *diag, const char *src)
{
    return run_l(a, diag, src, NULL);
}

/* Le programme doit réussir. */
static void expect_ok(const char *what, const char *src)
{
    SpArena a;
    SpDiag diag = {0};

    ASSERT_TRUE(sp_arena_init(&a, 1 << 20));
    if (!run(&a, &diag, src)) {
        printf("ECHEC %s : %s\n", what,
               diag.has_error ? diag.msg : "(sans diagnostic)");
        sp_test_failures++;
    }
    sp_arena_destroy(&a);
}

/* Le programme doit échouer avec exactement ce code. */
static void expect_error(const char *what, const char *src,
                         SpErrorCode code)
{
    SpArena a;
    SpDiag diag = {0};

    ASSERT_TRUE(sp_arena_init(&a, 1 << 20));
    if (run(&a, &diag, src)) {
        printf("ECHEC %s : programme accepté\n", what);
        sp_test_failures++;
    } else {
        if (!diag.has_error) {
            printf("ECHEC %s : échec sans diagnostic\n", what);
            sp_test_failures++;
        }
        ASSERT_EQ(diag.code, code);
    }
    sp_arena_destroy(&a);
}

/* Si `expr` est fausse, le programme divise par zéro : réussir prouve
 * que l'expression vaut vrai. `setup` prépare l'état. */
static void expect_true(const char *what, const char *setup,
                        const char *expr)
{
    char src[2048];

    snprintf(src, sizeof(src),
             "%sif (%s)\n"
             "else\n"
             "  z = 1 / 0\n"
             "end\n",
             setup != NULL ? setup : "", expr);
    expect_ok(what, src);
}

/* ---------------------------------------------------------------- */

static void test_dispatch(void)
{
    /* méthode simple, valeur de retour explicite et implicite */
    expect_true("methode retour explicite",
                "class A\n"
                "  def double(x)\n"
                "    return x * 2\n"
                "  end\n"
                "end\n",
                "A.new().double(21) == 42");
    expect_true("methode retour implicite",
                "class A\n"
                "  def cinq\n"
                "    5\n"
                "  end\n"
                "end\n",
                "A.new().cinq == 5");
    expect_true("methode corps vide -> nil",
                "class A\n"
                "  def rien\n"
                "  end\n"
                "end\n",
                "A.new().rien == nil");
    /* surcharge choisie dynamiquement, même via self.m() */
    expect_true("surcharge dynamique",
                "class A\n"
                "  def qui\n"
                "    1\n"
                "  end\n"
                "  def via_self\n"
                "    self.qui()\n"
                "  end\n"
                "end\n"
                "class B < A\n"
                "  def qui\n"
                "    2\n"
                "  end\n"
                "end\n",
                "B.new().via_self() == 2 && A.new().via_self() == 1");
    /* héritage en profondeur : grand-parent -> parent -> enfant */
    expect_true("heritage profondeur 3",
                "class G\n"
                "  def g\n"
                "    7\n"
                "  end\n"
                "end\n"
                "class P < G\n"
                "  def p\n"
                "    g() + 1\n"
                "  end\n"
                "end\n"
                "class E < P\n"
                "end\n",
                "E.new().p() == 8 && E.new().g() == 7");
    /* méthode utilisateur prime sur un builtin homonyme */
    expect_true("methode prime sur builtin",
                "class A\n"
                "  def puts\n"
                "    99\n"
                "  end\n"
                "end\n",
                "A.new().puts() == 99");
    /* appel sans récepteur dans une méthode */
    expect_true("appel implicite",
                "class A\n"
                "  def un\n"
                "    1\n"
                "  end\n"
                "  def deux\n"
                "    un() + 1\n"
                "  end\n"
                "end\n",
                "A.new().deux() == 2");
    /* self et identité (affectations dans le setup : `=` lie moins
     * fort que `&&`) */
    expect_true("self identite",
                "class A\n"
                "  def me\n"
                "    self\n"
                "  end\n"
                "end\n"
                "a = A.new()\n",
                "a.me() == a");
    /* objet transmis en argument */
    expect_true("objet en argument",
                "class P\n"
                "  def initialize(v)\n"
                "    @v = v\n"
                "  end\n"
                "  def v\n"
                "    @v\n"
                "  end\n"
                "end\n"
                "class Q\n"
                "  def lire(p)\n"
                "    p.v()\n"
                "  end\n"
                "end\n",
                "Q.new().lire(P.new(42)) == 42");
    /* return traverse une boucle du corps */
    expect_true("return traverse boucle",
                "class A\n"
                "  def f\n"
                "    i = 0\n"
                "    while true\n"
                "      i += 1\n"
                "      if i == 3\n"
                "        return i * 10\n"
                "      end\n"
                "    end\n"
                "  end\n"
                "end\n",
                "A.new().f() == 30");
}

static void test_frames_and_ivars(void)
{
    /* locales indépendantes entre méthodes d'une même classe */
    expect_true("locales independantes",
                "class A\n"
                "  def a\n"
                "    x = 1\n"
                "    x\n"
                "  end\n"
                "  def b\n"
                "    x = 5\n"
                "    x\n"
                "  end\n"
                "end\n"
                "o = A.new()\n",
                "o.a() == 1 && o.b() == 5 && o.a() == 1");
    /* slots : paramètres en tête, locales APRÈS (une locale ne doit
     * jamais écraser un paramètre — bug de revue : y=7 écrasait x) */
    expect_true("param non ecrase par locale",
                "class A\n"
                "  def f(x)\n"
                "    y = 7\n"
                "    x + y\n"
                "  end\n"
                "end\n",
                "A.new().f(1) == 8");
    expect_true("deux params + locale",
                "class A\n"
                "  def f(a, b)\n"
                "    c = 100\n"
                "    a * 10 + b + c\n"
                "  end\n"
                "end\n",
                "A.new().f(1, 2) == 112");
    expect_true("locales multiples",
                "class A\n"
                "  def f(a, b)\n"
                "    c = a + b\n"
                "    d = c * 2\n"
                "    e = d - a\n"
                "    e\n"
                "  end\n"
                "end\n",
                "A.new().f(2, 3) == 8");
    /* un paramètre est une locale : réaffectation et += légaux */
    expect_true("param reassigne",
                "class A\n"
                "  def f(x)\n"
                "    x = x + 1\n"
                "    x\n"
                "  end\n"
                "end\n",
                "A.new().f(1) == 2");
    expect_true("param opassign",
                "class A\n"
                "  def f(x)\n"
                "    x += 5\n"
                "    x\n"
                "  end\n"
                "end\n",
                "A.new().f(1) == 6");
    /* accumulateur local + paramètre (récursion) */
    expect_true("accumulateur local",
                "class A\n"
                "  def somme(n)\n"
                "    acc = 0\n"
                "    if n > 0\n"
                "      acc = n + somme(n - 1)\n"
                "    end\n"
                "    acc\n"
                "  end\n"
                "end\n",
                "A.new().somme(10) == 55");
    /* récursion : chaque frame a ses paramètres et locales */
    expect_true("recursion frames",
                "class A\n"
                "  def somme(n)\n"
                "    if n <= 0\n"
                "      0\n"
                "    else\n"
                "      n + somme(n - 1)\n"
                "    end\n"
                "  end\n"
                "end\n",
                "A.new().somme(10) == 55");
    /* ivars par instance ; absente -> nil */
    expect_true("ivars par instance",
                "class A\n"
                "  def set(v)\n"
                "    @v = v\n"
                "  end\n"
                "  def get\n"
                "    @v\n"
                "  end\n"
                "end\n"
                "a = A.new()\n"
                "b = A.new()\n",
                "a.set(7) && b.get() == nil && a.get() == 7");
    /* les ivars de niveau programme restent sur le principal */
    expect_true("ivars top-level separees",
                "class A\n"
                "  def f\n"
                "    @y = 1\n"
                "  end\n"
                "end\n"
                "@x = 5\n"
                "A.new().f()\n",
                "@x == 5 && @y == nil");
}

static void test_class_new(void)
{
    expect_true("new appelle initialize",
                "class A\n"
                "  def initialize(v)\n"
                "    @v = v * 2\n"
                "  end\n"
                "  def v\n"
                "    @v\n"
                "  end\n"
                "end\n",
                "A.new(21).v() == 42");
    /* la valeur d'initialize est ignorée : new retourne l'objet, pas
     * 99 (un entier n'aurait pas de méthode f) */
    expect_true("valeur d'initialize ignoree",
                "class A\n"
                "  def initialize\n"
                "    return 99\n"
                "  end\n"
                "  def f\n"
                "    1\n"
                "  end\n"
                "end\n",
                "A.new().f() == 1");
    /* sans initialize : new sans argument seulement */
    expect_true("sans initialize zero arg",
                "class A\n"
                "end\n",
                "A.new() != nil");
    expect_error("sans initialize avec arg",
                 "class A\n"
                 "end\n"
                 "A.new(1)\n",
                 SP_ERR_ARITY);
    /* échec dans le constructeur : l'objet n'est jamais publié */
    expect_error("echec constructeur",
                 "class A\n"
                 "  def initialize\n"
                 "    x = 1 / 0\n"
                 "  end\n"
                 "end\n"
                 "A.new()\n",
                 SP_ERR_DIVIDE_BY_ZERO);
    /* l'erreur d'arité d'initialize arrive avant tout effet */
    expect_error("arite constructeur",
                 "class A\n"
                 "  def initialize(x)\n"
                 "  end\n"
                 "end\n"
                 "A.new()\n",
                 SP_ERR_ARITY);
    /* l'objet créé n'est pas publié si initialize échoue : rien ne
     * s'est affiché et le diagnostic est la cause initiale */
    expect_error("pas d'effet apres echec new",
                 "class A\n"
                 "  def initialize\n"
                 "    z = [1]\n"
                 "    z[9] = 2\n"
                 "  end\n"
                 "end\n"
                 "a = A.new()\n"
                 "puts(\"jamais atteint\")\n",
                 SP_ERR_INDEX);
}

static void test_errors(void)
{
    expect_error("methode inconnue objet",
                 "class A\n"
                 "end\n"
                 "A.new().foo()\n",
                 SP_ERR_NAME);
    expect_error("methode inconnue type",
                 "x = 1\n"
                 "x.foo()\n",
                 SP_ERR_NAME);
    expect_error("methode arite trop peu",
                 "class A\n"
                 "  def f(x, y)\n"
                 "  end\n"
                 "end\n"
                 "A.new().f(1)\n",
                 SP_ERR_ARITY);
    expect_error("methode arite trop",
                 "class A\n"
                 "  def f(x)\n"
                 "  end\n"
                 "end\n"
                 "A.new().f(1, 2)\n",
                 SP_ERR_ARITY);
    expect_error("methode de classe inconnue",
                 "class A\n"
                 "end\n"
                 "A.foo()\n",
                 SP_ERR_NAME);
    /* classe nue : pas une valeur (seulement Classe.new) */
    expect_error("valeur de classe",
                 "class A\n"
                 "end\n"
                 "x = A\n",
                 SP_ERR_UNSUPPORTED);
    /* méthodes natives String/Array : supportées depuis CP-10 */
    expect_true("methode String CP-10",
                "s = \"ab\"\n", "s.length() == 2");
    /* initialize explicite : refusé au resolver (bare et avec args) */
    expect_error("initialize explicite bare",
                 "class A\n"
                 "  def initialize\n"
                 "  end\n"
                 "  def f\n"
                 "    initialize\n"
                 "  end\n"
                 "end\n"
                 "A.new().f()\n",
                 SP_ERR_RESOLVE);
    /* new réussit (initialize sans paramètre), l'appel explicite est
     * refusé au runtime avec des arguments */
    expect_error("initialize explicite args",
                 "class A\n"
                 "  def initialize\n"
                 "  end\n"
                 "end\n"
                 "A.new().initialize(1)\n",
                 SP_ERR_NAME);
    /* break/next restent interdits hors boucle, même dans une méthode */
    expect_error("break hors boucle methode",
                 "class A\n"
                 "  def f\n"
                 "    break\n"
                 "  end\n"
                 "end\n"
                 "A.new().f()\n",
                 SP_ERR_RESOLVE);
}

static void test_limits(void)
{
    SpEvalLimits limits = {0};

    memset(&limits, 0, sizeof(limits));
    SpArena a;
    SpDiag diag = {0};

    /* récursion 10000 : borne par la profondeur d'évaluation (garde
     * combiné expressions + appels, garant de la pile C) */
    expect_error("recursion profonde",
                 "class A\n"
                 "  def f(n)\n"
                 "    if n > 0\n"
                 "      f(n - 1)\n"
                 "    end\n"
                 "  end\n"
                 "end\n"
                 "A.new().f(10000)\n",
                 SP_ERR_LIMIT);
    /* max_call_depth serré : la borne CLI prime */
    ASSERT_TRUE(sp_arena_init(&a, 1 << 20));
    limits.max_steps = 0;
    limits.max_call_depth = 8;
    {
        static const char *src =
            "class A\n"
            "  def f(n)\n"
            "    f(n - 1)\n"
            "  end\n"
            "end\n"
            "A.new().f(100)\n";

        ASSERT_TRUE(!run_l(&a, &diag, src, &limits));
        ASSERT_TRUE(diag.has_error);
        ASSERT_EQ(diag.code, SP_ERR_LIMIT);
    }
    sp_arena_destroy(&a);

    /* pas de comptage : un programme objet classique termine sous
     * budget strict (les objets n'alourdissent pas démesurément) */
    ASSERT_TRUE(sp_arena_init(&a, 1 << 20));
    limits.max_steps = 100000;
    limits.max_call_depth = 64;
    memset(&diag, 0, sizeof(diag)); /* diagnostic vierge (contrat) */
    {
        static const char *src =
            "class C\n"
            "  def initialize(n)\n"
            "    @n = n\n"
            "  end\n"
            "  def bump\n"
            "    @n += 1\n"
            "    self\n"
            "  end\n"
            "  def n\n"
            "    @n\n"
            "  end\n"
            "end\n"
            "c = C.new(0)\n"
            "i = 0\n"
            "while i < 50\n"
            "  c.bump()\n"
            "  i += 1\n"
            "end\n"
            "if c.n() != 50\n"
            "  z = 1 / 0\n"
            "end\n";

        {
            bool ok = run_l(&a, &diag, src, &limits);

            if (!ok) {
                printf("ECHEC budget objets : %s\n",
                       diag.has_error ? diag.msg : "(sans diagnostic)");
                sp_test_failures++;
            } else if (diag.has_error) {
                printf("ECHEC budget objets : diag sale\n");
                sp_test_failures++;
            }
        }
    }
    sp_arena_destroy(&a);
}

int main(void)
{
    SP_TEST_BEGIN_RUN("class_test");
    test_dispatch();
    test_frames_and_ivars();
    test_class_new();
    test_errors();
    test_limits();
    SP_TEST_END_RUN();
}
