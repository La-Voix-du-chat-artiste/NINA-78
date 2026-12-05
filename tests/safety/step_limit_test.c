/* step_limit_test.c — borne de pas d'évaluation (CP-08 point 8).
 *
 * Vérifie qu'un programme non terminant (boucle infinie, boucles
 * imbriquées, next sans sortie) est arrêté par max_steps avec
 * SP_ERR_LIMIT, pour plusieurs budgets, et que la limite ne fausse
 * pas un programme terminant (marge large).
 */
#include <stdio.h>
#include <string.h>

#include "eval.h"
#include "parser.h"
#include "resolve.h"
#include "test.h"

int sp_test_failures = 0;

static bool run(SpArena *a, SpDiag *diag, const char *src,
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

/* Un programme non terminant doit donner SP_ERR_LIMIT pour tout
 * budget strict. */
static void expect_limit(const char *what, const char *src, size_t steps)
{
    SpArena a;
    SpDiag diag = {0};
    SpEvalLimits limits = {0};

    memset(&limits, 0, sizeof(limits));

    limits.max_steps = steps;
    limits.max_call_depth = 8;
    ASSERT_TRUE(sp_arena_init(&a, 1 << 20));
    if (run(&a, &diag, src, &limits)) {
        printf("ECHEC %s (steps=%zu) : boucle infinie acceptée\n", what,
               steps);
        sp_test_failures++;
    } else {
        ASSERT_TRUE(diag.has_error);
        ASSERT_EQ(diag.code, SP_ERR_LIMIT);
    }
    sp_arena_destroy(&a);
}

static void test_infinite_programs(void)
{
    static const char *const loops[] = {
        "while true\n  x = 1\nend\n",
        "x = 0\nwhile x >= 0\n  x += 1\nend\n",
        "while true\n  next\nend\n",
        "while true\n"
        "  if true\n"
        "    next\n"
        "  else\n"
        "    break\n"
        "  end\n"
        "end\n",
        "while true\n  while true\n    break\n  end\nend\n",
        /* boucle qui consomme des pas sans finir (grandes bornes) */
        "i = 0\nwhile i < 999999999\n  i += 1\nend\n",
    };
    static const size_t budgets[] = { 1, 7, 100, 1000, 100000 };
    size_t li, bi;

    for (li = 0; li < sizeof(loops) / sizeof(loops[0]); li++) {
        for (bi = 0; bi < sizeof(budgets) / sizeof(budgets[0]); bi++) {
            expect_limit("infinite", loops[li], budgets[bi]);
        }
    }
}

/* Un programme terminant passe avec un budget large ; la limite n'est
 * pas un plafond artificiel sur la durée d'exécution d'un programme
 * sain. */
static void test_finite_programs_pass(void)
{
    SpArena a;
    SpDiag diag = {0};
    SpEvalLimits limits = {0};

    limits.max_steps = 1000000;
    limits.max_call_depth = 8;
    ASSERT_TRUE(sp_arena_init(&a, 1 << 20));
    ASSERT_TRUE(run(&a, &diag,
                    "total = 0\n"
                    "i = 0\n"
                    "while i < 1000\n"
                    "  i += 1\n"
                    "  j = 0\n"
                    "  while j < 10\n"
                    "    j += 1\n"
                    "    total += j\n"
                    "  end\n"
                    "end\n"
                    "puts(total)\n",
                    &limits));
    sp_arena_destroy(&a);
}

/* Budget 0 = illimité : l'exécution est possible (programme fini). */
static void test_unlimited(void)
{
    SpArena a;
    SpDiag diag = {0};
    SpEvalLimits limits = {0};

    limits.max_steps = 0;
    limits.max_call_depth = 8;
    ASSERT_TRUE(sp_arena_init(&a, 1 << 20));
    ASSERT_TRUE(run(&a, &diag, "puts(1 + 1)\n", &limits));
    sp_arena_destroy(&a);
}

int main(void)
{
    SP_TEST_BEGIN_RUN("safety_step_limit");
    test_infinite_programs();
    test_finite_programs_pass();
    test_unlimited();
    SP_TEST_END_RUN();
}
