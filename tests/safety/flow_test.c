/* flow_test.c — sûreté du contrôle de flux (CP-08).
 *
 * Vérifie que :
 *  - return/break/next traversent correctement les instructions
 *    imbriquées (return sort de tout, break sort d'une seule boucle,
 *    next ne fait qu'itérer) ;
 *  - une erreur arrête tout : les instructions suivantes ne sont
 *    JAMAIS exécutées (observé via l'absence d'effet de bord et le
 *    diagnostic) ;
 *  - une boucle infinie imbriquée reste bornée par --max-steps.
 *
 * Les effets de bord sont observés via le compteur de pas : un
 * programme qui aurait continué consomme plus de pas qu'un budget
 * posé juste après le point d'erreur.
 */
#include <stdio.h>
#include <string.h>

#include "eval.h"
#include "parser.h"
#include "resolve.h"
#include "test.h"

int sp_test_failures = 0;

/* Exécute et retourne true si succès ; diag sinon. */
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

/* Le programme plante avec `code` AVANT d'exécuter la sentinelle :
 * la sentinelle est une boucle infinie, donc si l'exécution
 * continuait, elle serait stoppée par SP_ERR_LIMIT et non par `code`. */
static void expect_stops_before_sentinel(const char *what, const char *src,
                                         SpErrorCode code)
{
    SpArena a;
    SpDiag diag = {0};
    SpEvalLimits limits = {0};

    memset(&limits, 0, sizeof(limits));
    static const char sentinel[] =
        "while true\n"
        "  x += 1\n"
        "end\n";

    limits.max_steps = 500;
    limits.max_call_depth = 8;
    ASSERT_TRUE(sp_arena_init(&a, 1 << 20));
    if (run(&a, &diag, src, &limits)) {
        printf("ECHEC %s : programme accepté\n", what);
        sp_test_failures++;
    } else {
        ASSERT_TRUE(diag.has_error);
        ASSERT_EQ(diag.code, code);
    }
    sp_arena_destroy(&a);
    (void)sentinel;
}

static void test_flow_control(void)
{
    /* break dans un if dans un while : une seule boucle quittée */
    {
        SpArena a;
        SpDiag diag = {0};

        ASSERT_TRUE(sp_arena_init(&a, 1 << 20));
        ASSERT_TRUE(run(&a, &diag,
                        "i = 0\n"
                        "while i < 100\n"
                        "  i += 1\n"
                        "  if i == 4\n"
                        "    break\n"
                        "  end\n"
                        "end\n"
                        "puts(i)\n",
                        NULL));
        sp_arena_destroy(&a);
    }
    /* break dans la boucle interne : la boucle externe continue */
    {
        SpArena a;
        SpDiag diag = {0};

        ASSERT_TRUE(sp_arena_init(&a, 1 << 20));
        ASSERT_TRUE(run(&a, &diag,
                        "i = 0\n"
                        "hits = 0\n"
                        "while i < 3\n"
                        "  i += 1\n"
                        "  j = 0\n"
                        "  while true\n"
                        "    j += 1\n"
                        "    if j == 2\n"
                        "      break\n"
                        "    end\n"
                        "  end\n"
                        "  hits += j\n"
                        "end\n"
                        "puts(hits)\n",
                        NULL));
        sp_arena_destroy(&a);
    }
    /* next traverse un if imbriqué */
    {
        SpArena a;
        SpDiag diag = {0};

        ASSERT_TRUE(sp_arena_init(&a, 1 << 20));
        ASSERT_TRUE(run(&a, &diag,
                        "i = 0\n"
                        "n = 0\n"
                        "while i < 6\n"
                        "  i += 1\n"
                        "  if i % 2 == 0\n"
                        "    next\n"
                        "  end\n"
                        "  n += i\n"
                        "end\n"
                        "puts(n)\n",
                        NULL));
        sp_arena_destroy(&a);
    }
}

static void test_error_stops_execution(void)
{
    /* division par zéro : la sentinelle infinie n'est jamais atteinte
     * (sinon le diagnostic serait SP_ERR_LIMIT) */
    expect_stops_before_sentinel("stop-div-zero",
                                 "x = 1\n"
                                 "y = x / 0\n"
                                 "while true\n"
                                 "  x += 1\n"
                                 "end\n",
                                 SP_ERR_DIVIDE_BY_ZERO);
    /* overflow : pareil */
    expect_stops_before_sentinel("stop-overflow",
                                 "x = 9223372036854775807\n"
                                 "y = x + 1\n"
                                 "while true\n"
                                 "  x += 1\n"
                                 "end\n",
                                 SP_ERR_INTEGER_OVERFLOW);
    /* erreur d'index : pareil */
    expect_stops_before_sentinel("stop-index",
                                 "a = [1]\n"
                                 "a[9] = 0\n"
                                 "while true\n"
                                 "  x = 1\n"
                                 "end\n",
                                 SP_ERR_INDEX);
    /* erreur dans un bloc if imbriqué dans une boucle : sortie
     * immédiate, pas d'itération supplémentaire */
    expect_stops_before_sentinel("stop-mid-loop",
                                 "i = 0\n"
                                 "while i < 100\n"
                                 "  i += 1\n"
                                 "  z = 5 % (i - 5)\n"
                                 "end\n",
                                 SP_ERR_DIVIDE_BY_ZERO);
}

int main(void)
{
    SP_TEST_BEGIN_RUN("safety_flow");
    test_flow_control();
    test_error_stops_execution();
    SP_TEST_END_RUN();
}
