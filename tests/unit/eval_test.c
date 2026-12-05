/* eval_test.c — CP-08 unit tests.
 *
 * Exécution de programmes résolus : littéraux, arithmétique contrôlée
 * (overflow, division par zéro, division/modulo Ruby), affectations
 * (locale, ivar, élément, +=/-=), court-circuit &&/||, vérité Ruby,
 * if/elsif/else, while/break/next, tableaux (lecture hors bornes ->
 * nil, écriture -> SP_ERR_INDEX), ordre d'évaluation grammar.md §3,
 * builtins puts/print, limites (pas d'évaluation), OOM, première
 * erreur gagne et arrêt immédiat.
 *
 * La sémantique fine des valeurs calculées est vérifiée par les
 * fixtures golden tests/golden/core_* (sortie CLI comparée) ; ici on
 * teste les chemins d'erreur et de succès de l'API.
 */
#include <stdio.h>
#include <string.h>

#include "eval.h"
#include "parser.h"
#include "resolve.h"
#include "test.h"

int sp_test_failures = 0;

/* Parse + résout + exécute ; true si tout réussit. limits peut être
 * NULL (défauts). */
static bool eval_str(SpArena *a, SpDiag *diag, const char *src,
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

/* Comme eval_str mais le programme doit échouer avec le code attendu. */
static void expect_error(const char *what, const char *src,
                         SpErrorCode code)
{
    SpArena a;
    SpDiag diag = {0};

    ASSERT_TRUE(sp_arena_init(&a, 1 << 20));
    if (eval_str(&a, &diag, src, NULL)) {
        printf("ECHEC %s : programme accepté : %s\n", what, src);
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

static void expect_ok(const char *what, const char *src)
{
    SpArena a;
    SpDiag diag = {0};

    ASSERT_TRUE(sp_arena_init(&a, 1 << 20));
    if (!eval_str(&a, &diag, src, NULL)) {
        printf("ECHEC %s : %s\n", what,
               diag.has_error ? diag.msg : "(sans diagnostic)");
        sp_test_failures++;
    }
    sp_arena_destroy(&a);
}

/* ---------------------------------------------------------------- */
/* Succès                                                            */
/* ---------------------------------------------------------------- */

static void test_ok_programs(void)
{
    /* arithmétique : précédence, division/modulo Ruby, négatifs */
    expect_ok("arith",
              "puts(1 + 2 * 3)\n"
              "puts((1 + 2) * 3)\n"
              "puts(7 / 2)\n"
              "puts(-7 / 2)\n"
              "puts(7 % -2)\n"
              "puts(-7 % 2)\n"
              "puts(-9223372036854775808)\n"
              "puts(0)\n");
    /* vérité Ruby et court-circuit (valeur = opérande) */
    expect_ok("truthiness",
              "puts(1 && 2)\n"
              "puts(nil || 5)\n"
              "puts(false || nil)\n"
              "puts(!nil)\n"
              "puts(!0)\n"
              "puts(0 && 1)\n"
              "puts(\"\" && 1)\n");
    /* court-circuit réel : le RHS avec erreur n'est pas évalué */
    expect_ok("short-circuit-guard",
              "x = false && (1 / 0)\n"
              "y = true || (1 / 0)\n"
              "z = nil && (1 / 0)\n"
              "w = 5 || (1 / 0)\n"
              "puts(\"ok\")\n");
    /* égalité par valeur / identité ; nil != false */
    expect_ok("equality",
              "puts(1 == 1)\n"
              "puts(1 == 2)\n"
              "puts(nil == false)\n"
              "puts(\"a\" == \"a\")\n"
              "puts([1] == [1])\n"
              "puts(1 != 2)\n");
    /* comparaisons d'entiers */
    expect_ok("comparisons",
              "puts(1 < 2)\n"
              "puts(2 <= 2)\n"
              "puts(3 > 2)\n"
              "puts(2 >= 3)\n"
              "puts(-1 < 0)\n");
    /* if / elsif / else */
    expect_ok("if-elsif-else",
              "x = 2\n"
              "if x > 3\n"
              "  puts(\"gt\")\n"
              "elsif x > 1\n"
              "  puts(\"mid\")\n"
              "else\n"
              "  puts(\"lt\")\n"
              "end\n");
    /* while, break, next, imbrication */
    expect_ok("while-break-next",
              "i = 0\n"
              "n = 0\n"
              "while i < 10\n"
              "  i += 1\n"
              "  if i == 2\n"
              "    next\n"
              "  end\n"
              "  if i == 8\n"
              "    break\n"
              "  end\n"
              "  n += i\n"
              "end\n"
              "puts(n)\n");
    /* locales : initialisées à nil, portée entière (ISS-002) */
    expect_ok("locals-nil-init",
              "if false\n"
              "  x = 1\n"
              "end\n"
              "puts(x)\n");
    /* affectation imbriquée (expression) et valeur d'affectation */
    expect_ok("nested-assign",
              "a = (b = 2)\n"
              "puts(a + b)\n"
              "c = d = 7\n"
              "puts(c + d)\n");
    /* tableaux : littéral, lecture, écriture, op-assign */
    expect_ok("arrays",
              "a = [1, 2, 3]\n"
              "puts(a[0] + a[-1])\n"
              "a[1] = 20\n"
              "puts(a[1])\n"
              "a[0] += 5\n"
              "puts(a[0])\n"
              "a[2] -= 1\n"
              "puts(a[2])\n");
    /* ordre d'évaluation grammar.md §3 : index évalué une fois,
     * effet de bord visible */
    expect_ok("assign-order",
              "a = [1, 2]\n"
              "i = 0\n"
              "a[i = 1] = 99\n"
              "puts(i)\n"
              "puts(a[1])\n");
    /* lecture hors bornes -> nil */
    expect_ok("read-oob-nil",
              "a = [1]\n"
              "puts(a[5])\n"
              "puts(a[-5])\n");
    /* ivars du self principal, absente -> nil */
    expect_ok("ivars",
              "@v = 41\n"
              "@v += 1\n"
              "puts(@v)\n"
              "puts(@absente)\n");
    /* builtins puts/print */
    expect_ok("builtins",
              "puts(\"hi\")\n"
              "puts(42)\n"
              "puts(true)\n"
              "puts(false)\n"
              "puts()\n"
              "print(1)\n"
              "print(\"a\")\n"
              "puts(nil)\n"
              "puts(\"tab\\tet\\nfin\")\n");
    /* programme vide et classes seules : rien à exécuter */
    expect_ok("empty", "");
    expect_ok("whitespace-only", "\n\n# commentaire seul\n");
    expect_ok("classes-only",
              "class A\n"
              "  def f\n"
              "    1\n"
              "  end\n"
              "end\n");
    /* échappements de chaîne */
    expect_ok("escapes", "puts(\"quote\\\" backslash\\\\ nul\\0\")\n");
}

/* ---------------------------------------------------------------- */
/* Erreurs                                                           */
/* ---------------------------------------------------------------- */

static void test_error_programs(void)
{
    /* overflow */
    expect_error("overflow-add",
                 "x = 9223372036854775807\n"
                 "x += 1\n",
                 SP_ERR_INTEGER_OVERFLOW);
    expect_error("overflow-sub",
                 "x = -9223372036854775808\n"
                 "x -= 1\n",
                 SP_ERR_INTEGER_OVERFLOW);
    expect_error("overflow-mul",
                 "x = 9223372036854775807\n"
                 "puts(x * 2)\n",
                 SP_ERR_INTEGER_OVERFLOW);
    expect_error("overflow-neg",
                 "x = -9223372036854775808\n"
                 "puts(-x)\n",
                 SP_ERR_INTEGER_OVERFLOW);
    /* INT64_MIN / -1 (division et modulo) */
    expect_error("div-min-minus1",
                 "x = -9223372036854775808\n"
                 "puts(x / -1)\n",
                 SP_ERR_INTEGER_OVERFLOW);
    expect_error("mod-min-minus1",
                 "x = -9223372036854775808\n"
                 "puts(x % -1)\n",
                 SP_ERR_INTEGER_OVERFLOW);
    /* division par zéro */
    expect_error("div-zero", "puts(1 / 0)\n", SP_ERR_DIVIDE_BY_ZERO);
    expect_error("mod-zero", "puts(1 % 0)\n", SP_ERR_DIVIDE_BY_ZERO);
    expect_error("div-zero-var",
                 "z = 0\n"
                 "puts(1 / z)\n",
                 SP_ERR_DIVIDE_BY_ZERO);
    /* types */
    expect_error("type-add-nil", "puts(1 + nil)\n", SP_ERR_TYPE);
    /* CP-10 : comparaison d'ordre sur String -> SP_ERR_UNSUPPORTED */
    expect_error("type-cmp-string", "puts(\"a\" < \"b\")\n",
                 SP_ERR_UNSUPPORTED);
    expect_error("type-index-nil",
                 "x = nil\n"
                 "puts(x[0])\n",
                 SP_ERR_TYPE);
    expect_error("type-index-int",
                 "puts(1[0])\n",
                 SP_ERR_TYPE);
    expect_error("type-opassign-nil",
                 "@absente += 1\n",
                 SP_ERR_TYPE);
    /* index */
    expect_error("index-write-oob",
                 "a = [1]\n"
                 "a[5] = 2\n",
                 SP_ERR_INDEX);
    expect_error("index-write-oob-neg",
                 "a = [1]\n"
                 "a[-2] = 2\n",
                 SP_ERR_INDEX);
    /* longueur en écriture : append accepté depuis CP-10 (E-027) */
    expect_ok("index-write-append",
              "a = [1]\n"
              "a[1] = 2\n"
              "puts(a.length)\n"
              "puts(a[1])\n");
    /* hors MVP à ce stade : String#+ est supporté depuis CP-10, la
     * concaténation est couverte par builtins_test ; String#[] reste
     * refusé (voir aussi golden core_unsupported) */
    expect_error("string-index",
                 "s = \"ab\"\n"
                 "puts(s[0])\n",
                 SP_ERR_UNSUPPORTED);
    /* CP-09 : un appel de méthode inconnue est SP_ERR_NAME (méthode
     * absente du type du récepteur, ici un entier) */
    expect_error("method-call",
                 "x = 1\n"
                 "puts(x.foo)\n",
                 SP_ERR_NAME);
    expect_error("method-call-objet",
                 "class Foo\n"
                 "end\n"
                 "Foo.new().foo\n",
                 SP_ERR_NAME);
    expect_error("initialize-explicite",
                 "class Foo\n"
                 "  def initialize\n"
                 "  end\n"
                 "end\n"
                 "Foo.new().initialize\n",
                 SP_ERR_NAME);
    expect_error("class-value",
                 "class Foo\n"
                 "end\n"
                 "puts(Foo)\n",
                 SP_ERR_UNSUPPORTED);
}

/* Première erreur gagne : la suite n'est pas exécutée. */
static void test_first_error_wins(void)
{
    /* division par zéro puis unsupported : DIV_ZERO gagne */
    expect_error("first-error",
                 "x = 1 / 0\n"
                 "y = \"a\" + \"b\"\n",
                 SP_ERR_DIVIDE_BY_ZERO);
    /* erreur dans une branche non prise : pas d'erreur */
    expect_ok("dead-branch",
              "if false\n"
              "  x = 1 / 0\n"
              "end\n"
              "puts(\"ok\")\n");
    /* erreur dans un corps de boucle : arrêt immédiat */
    expect_error("error-mid-loop",
                 "i = 0\n"
                 "while i < 10\n"
                 "  i += 1\n"
                 "  if i == 3\n"
                 "    x = 1 / 0\n"
                 "  end\n"
                 "end\n",
                 SP_ERR_DIVIDE_BY_ZERO);
    /* break après l'erreur : jamais atteint */
    expect_error("no-post-error-break",
                 "while true\n"
                 "  x = 1 % 0\n"
                 "  break\n"
                 "end\n",
                 SP_ERR_DIVIDE_BY_ZERO);
}

/* Pattern d'assertion de valeur sans lire stdout : le programme de
 * préparation `setup` s'exécute, puis si `expr` est fausse le programme
 * divise par zéro (erreur attendue nulle). */
static void expect_true(const char *what, const char *setup,
                        const char *expr)
{
    char src[1024];

    snprintf(src, sizeof(src),
             "%sif (%s)\n"
             "else\n"
             "  z = 1 / 0\n"
             "end\n",
             setup != NULL ? setup : "", expr);
    expect_ok(what, src);
}

/* Sémantique fine vérifiée par valeurs (le pattern évite toute lecture
 * de stdout dans les tests unitaires). */
static void test_value_semantics(void)
{
    expect_true("div floor", NULL, "7 / 2 == 3");
    expect_true("div floor neg", NULL, "-7 / 2 == -4");
    expect_true("mod signe diviseur", NULL, "7 % -2 == -1");
    expect_true("mod signe diviseur 2", NULL, "-7 % 2 == 1");
    expect_true("precedence", NULL, "1 + 2 * 3 == 7");
    expect_true("assoc gauche", NULL, "10 - 3 - 2 == 5");
    expect_true("and retourne operande", NULL, "(1 && 2) == 2");
    expect_true("or retourne operande", NULL, "(nil || 5) == 5");
    expect_true("or garde false", NULL, "(false || nil) == nil");
    expect_true("and garde nil", NULL, "(nil && 1) == nil");
    expect_true("truthy zero", NULL, "!(!0)");
    expect_true("bang bool", NULL, "(!true) == false");
    expect_true("egalite string", NULL, "\"ab\" == \"ab\"");
    expect_true("inegalite string", NULL, "\"ab\" != \"ac\"");
    expect_true("nil != false", NULL, "nil != false");
    expect_true("tableau identite", NULL, "[1] != [1]");
    expect_true("affectation imbriquee valeur", NULL,
                "(a = (b = 2)) == 2 && a == 2");
    expect_true("affectation ivar valeur", NULL,
                "(x = (@v = 3)) == 3 && @v == 3");
    expect_true("opassign ivar", "@w = 1\n", "(@w += 2) == 3");
    expect_true("opassign index", "a = [1, 2]\n", "(a[0] += 9) == 10");
    expect_true("index negatif", "a = [1, 2, 3]\n",
                "a[-1] == 3 && a[-3] == 1");
    expect_true("index imbrique", "m = [[1, 2], [3, 4]]\n",
                "(m[1][0] = 9) == 9 && m[1][0] == 9");
    expect_true("alias de tableau", "a = [1]\nb = a\nb[0] = 7\n",
                "a[0] == 7");
    expect_true("ordre index une fois", "a = [1]\ni = 0\n",
                "a[(i += 1) - 1] = 5 && i == 1");
    expect_true("ordre index une fois opassign", "a = [1]\ni = 0\n",
                "((a[(i += 1) - 1] += 4) == 5) && i == 1");
    expect_true("rhs avant ecriture", "a = [1, 2]\n",
                "(a[0] += (a[1] = 7)) == 8 && a[1] == 7");
    expect_true("lecture hors plage", "a = [1]\n", "a[5] == nil");
    expect_true("puts retourne nil", NULL, "(puts() == nil)");
    /* locale déclarée dans une branche non exécutée : vaut nil */
    expect_ok("local nil initiale",
              "if false\n"
              "  q = 1\n"
              "end\n"
              "if !(q == nil)\n"
              "  z = 1 / 0\n"
              "end\n");
}

/* Frontière de profondeur : une expression que le resolver accepte ne
 * doit JAMAIS être refusée à l'exécution (le garde d'évaluation est
 * au-dessus de la borne statique : instruction + affectation). */
static void test_depth_boundary(void)
{
    static char chain[8192];
    size_t off;
    size_t i;

    /* 511 termes : accepté par le resolver, doit s'exécuter */
    off = (size_t)snprintf(chain, sizeof(chain), "x = 1");
    for (i = 0; i < 510; i++) {
        off += (size_t)snprintf(chain + off, sizeof(chain) - off, " + 1");
    }
    chain[off++] = '\n';
    chain[off] = '\0';
    expect_ok("profondeur 511 acceptee", chain);

    /* 512 termes : refusé par le resolver (LIM-029), pas par le garde
     * d'évaluation — cohérence des deux bornes */
    off = (size_t)snprintf(chain, sizeof(chain), "x = 1");
    for (i = 0; i < 511; i++) {
        off += (size_t)snprintf(chain + off, sizeof(chain) - off, " + 1");
    }
    chain[off++] = '\n';
    chain[off] = '\0';
    {
        SpArena a;
        SpDiag diag = {0};

        ASSERT_TRUE(sp_arena_init(&a, 1 << 20));
        ASSERT_TRUE(!eval_str(&a, &diag, chain, NULL));
        ASSERT_TRUE(diag.has_error);
        ASSERT_EQ(diag.code, SP_ERR_LIMIT);
        sp_arena_destroy(&a);
    }
}

/* Contrat d'API : un diagnostic préexistant n'est jamais écrasé et rien
 * n'est exécuté. */
static void test_dirty_diag_refused(void)
{
    SpArena a;
    SpDiag diag = {0};
    SpAst ast;
    SpNodeId prog = SP_NODE_INVALID;
    SpProgram rp;
    SpParser p;
    const char *src = "puts(1)\n";

    ASSERT_TRUE(sp_arena_init(&a, 1 << 20));
    ASSERT_TRUE(sp_ast_init(&ast, &a));
    ASSERT_TRUE(sp_parser_init(&p, src, strlen(src), &a, &diag, &ast));
    ASSERT_TRUE(sp_parser_run(&p, &prog));
    ASSERT_TRUE(sp_resolve(&a, &diag, &ast, prog, &rp));

    memset(&diag, 0, sizeof(diag));
    sp_diag_set(&diag, SP_ERR_TYPE, 1, 1, "erreur preexistante");
    {
        size_t before = sp_arena_alloc_count(&a);

        ASSERT_TRUE(!sp_eval_program(&a, &diag, &ast, &rp, NULL));
        /* rien n'est exécuté : aucune allocation (self, frame, ...) */
        ASSERT_EQ(sp_arena_alloc_count(&a), before);
    }
    ASSERT_EQ(diag.code, SP_ERR_TYPE);
    ASSERT_STREQ(diag.msg, "erreur preexistante");
    sp_arena_destroy(&a);
}

/* Boucle allouante infinie : l'arène bornée s'épuise avant tout
 * débordement -> SP_ERR_OUT_OF_MEMORY, jamais de fuite. */
static void test_oom_in_loop(void)
{
    expect_error("oom boucle allouante",
                 "while true\n"
                 "  s = \"abcdefghij\"\n"
                 "end\n",
                 SP_ERR_OUT_OF_MEMORY);
}

/* Erreur de type au builtin : puts(1, [2]) refuse le tableau, jamais
 * de sortie corrompue (écriture partielle documentée). */
static void test_builtin_type_errors(void)
{
    expect_error("puts tableau",
                 "puts(1, [2])\n",
                 SP_ERR_UNSUPPORTED);
    expect_error("puts objet",
                 "puts(1, self)\n",
                 SP_ERR_UNSUPPORTED);
}

/* ---------------------------------------------------------------- */
/* Limites                                                           */
/* ---------------------------------------------------------------- */

static void test_step_limit(void)
{
    SpArena a;
    SpDiag diag = {0};
    SpEvalLimits limits = {0};

    memset(&limits, 0, sizeof(limits));
    const char *inf =
        "x = 0\n"
        "while true\n"
        "  x += 1\n"
        "end\n";

    /* budget serré : SP_ERR_LIMIT, diag positionné */
    ASSERT_TRUE(sp_arena_init(&a, 1 << 20));
    memset(&diag, 0, sizeof(diag));
    limits.max_steps = 10;
    limits.max_call_depth = 8;
    ASSERT_TRUE(!eval_str(&a, &diag, inf, &limits));
    ASSERT_TRUE(diag.has_error);
    ASSERT_EQ(diag.code, SP_ERR_LIMIT);
    sp_arena_destroy(&a);

    /* budget 1 : déjà dépassé par la première instruction */
    ASSERT_TRUE(sp_arena_init(&a, 1 << 20));
    memset(&diag, 0, sizeof(diag));
    limits.max_steps = 1;
    ASSERT_TRUE(!eval_str(&a, &diag, "puts(1)\n", &limits));
    ASSERT_EQ(diag.code, SP_ERR_LIMIT);
    sp_arena_destroy(&a);

    /* 0 = illimité : un programme fini passe */
    ASSERT_TRUE(sp_arena_init(&a, 1 << 20));
    memset(&diag, 0, sizeof(diag));
    limits.max_steps = 0;
    ASSERT_TRUE(eval_str(&a, &diag, "puts(1 + 1)\n", &limits));
    sp_arena_destroy(&a);

    /* petit budget strict mais suffisant */
    ASSERT_TRUE(sp_arena_init(&a, 1 << 20));
    memset(&diag, 0, sizeof(diag));
    limits.max_steps = 10000;
    ASSERT_TRUE(eval_str(&a, &diag, "i = 0\nwhile i < 100\ni += 1\nend\n",
                         &limits));
    sp_arena_destroy(&a);
}

/* OOM : la n-ième allocation échoue ; le diagnostic est posé, rien ne
 * fuit (ASan le vérifie), *diag code OOM ou LIMIT. */
static void test_oom_paths(void)
{
    static const char *const srcs[] = {
        "puts(\"chaine\")\n",
        "a = [1, 2, 3]\nputs(a[1])\n",
        "@v = 1\nputs(@v)\n",
        "x = 0\nwhile x < 3\nx += 1\nend\nputs(x)\n",
        "puts()\nprint(1)\n",
    };
    size_t si;
    size_t nth;

    for (si = 0; si < sizeof(srcs) / sizeof(srcs[0]); si++) {
        for (nth = 1; nth <= 12; nth++) {
            SpArena a;
            SpDiag diag = {0};

            ASSERT_TRUE(sp_arena_init(&a, 1 << 20));
            sp_arena_test_arm(nth);
            if (!eval_str(&a, &diag, srcs[si], NULL)) {
                ASSERT_TRUE(diag.has_error);
                if (diag.code != SP_ERR_OUT_OF_MEMORY &&
                    diag.code != SP_ERR_LIMIT) {
                    printf("ECHEC oom(src=%zu, nth=%zu) : code %s\n", si,
                           nth, sp_error_name(diag.code));
                    sp_test_failures++;
                }
            }
            sp_arena_destroy(&a);
            sp_arena_test_arm(0); /* désarme si non consommé */
        }
    }
}

/* API défensive : arguments NULL refusés, options incohérentes. */
static void test_api_guards(void)
{
    SpArena a;
    SpDiag diag = {0};
    SpAst ast;
    SpNodeId prog = SP_NODE_INVALID;
    SpProgram rp;
    SpParser p;
    SpEvalLimits bad = {0};
    const char *src = "puts(1)\n";

    memset(&bad, 0, sizeof(bad));
    ASSERT_TRUE(sp_arena_init(&a, 1 << 20));
    memset(&diag, 0, sizeof(diag));
    ASSERT_TRUE(sp_ast_init(&ast, &a));
    ASSERT_TRUE(sp_parser_init(&p, src, strlen(src), &a, &diag, &ast));
    ASSERT_TRUE(sp_parser_run(&p, &prog));
    ASSERT_TRUE(sp_resolve(&a, &diag, &ast, prog, &rp));

    ASSERT_TRUE(!sp_eval_program(NULL, &diag, &ast, &rp, NULL));
    ASSERT_TRUE(!sp_eval_program(&a, NULL, &ast, &rp, NULL));
    ASSERT_TRUE(!sp_eval_program(&a, &diag, NULL, &rp, NULL));
    ASSERT_TRUE(!sp_eval_program(&a, &diag, &ast, NULL, NULL));

    bad.max_steps = 0;
    bad.max_call_depth = 0; /* invalide */
    ASSERT_TRUE(!sp_eval_program(&a, &diag, &ast, &rp, &bad));

    /* un échec d'API défensive ne pose pas de diagnostic d'erreur :
     * le programme reste exécutable ensuite */
    diag.has_error = false;
    ASSERT_TRUE(sp_eval_program(&a, &diag, &ast, &rp, NULL));
    sp_arena_destroy(&a);
}

/* CP-25 — valeur bloc et Block#call (exécution locale synchrone).
 * Array#each n'est pas testé ici : il exige le superviseur d'acteurs
 * (couvert par les fixtures golden tests/blocks/). */
static void test_block_call(void)
{
    SpArena a;
    SpDiag diag = {0};

    ASSERT_TRUE(sp_arena_init(&a, 1 << 20));
    /* b.call(41) exécute le corps et retourne sa valeur implicite */
    ASSERT_TRUE(eval_str(&a, &diag, "b = {|i| i + 1}\np(b.call(41))\n",
                         NULL));
    /* bloc sans paramètre */
    memset(&diag, 0, sizeof(diag));
    ASSERT_TRUE(eval_str(&a, &diag, "c = { p(7) }\nc.call()\n", NULL));
    /* arité exacte exigée */
    memset(&diag, 0, sizeof(diag));
    ASSERT_TRUE(!eval_str(&a, &diag, "b = {|i| i}\nb.call(1, 2)\n", NULL));
    ASSERT_STATUS(diag.code, sp_exit_code(SP_ERR_ARITY));
    /* méthode inconnue sur un bloc */
    memset(&diag, 0, sizeof(diag));
    ASSERT_TRUE(!eval_str(&a, &diag, "b = {|i| i}\nb.foo(1)\n", NULL));
    ASSERT_STATUS(diag.code, sp_exit_code(SP_ERR_NAME));
    /* bloc attaché sur un appel sans récepteur -> refusé */
    memset(&diag, 0, sizeof(diag));
    ASSERT_TRUE(!eval_str(&a, &diag, "puts(1) { |x| p(x) }\n", NULL));
    ASSERT_STATUS(diag.code, sp_exit_code(SP_ERR_UNSUPPORTED));
    /* bloc attaché sur une méthode non-each -> refusé */
    memset(&diag, 0, sizeof(diag));
    ASSERT_TRUE(!eval_str(&a, &diag, "a = [1]\na.push(2) { |x| p(x) }\n",
                          NULL));
    ASSERT_STATUS(diag.code, sp_exit_code(SP_ERR_UNSUPPORTED));
    sp_arena_destroy(&a);
}

int main(void)
{
    SP_TEST_BEGIN_RUN("eval_test");
    test_ok_programs();
    test_value_semantics();
    test_error_programs();
    test_depth_boundary();
    test_dirty_diag_refused();
    test_oom_in_loop();
    test_builtin_type_errors();
    test_first_error_wins();
    test_step_limit();
    test_oom_paths();
    test_api_guards();
    test_block_call();
    SP_TEST_END_RUN();
}
