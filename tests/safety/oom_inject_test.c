/* oom_inject_test.c — CP-13 : OOM injecté à CHAQUE point d'allocation
 * d'un scénario court (pipeline complet lexing -> parsing ->
 * résolution -> évaluation, contrats compris).
 *
 * Principe : on exécute d'abord le scénario proprement et on relève
 * le nombre d'allocations arène (sp_arena_alloc_count). Puis, pour
 * n = 1..N+1, on rejoue le scénario avec sp_arena_test_arm(n) : la
 * n-ième tentative d'allocation échoue.
 *
 * Porte CP-13 : chaque injection produit soit un succès (injection
 * au-delà du dernier point), soit une ERREUR PROPRE — diag renseigné
 * avec un code valide, jamais un échec silencieux, jamais un crash
 * ni une lecture hors bornes (ce test tourne aussi sous ASan/UBSan
 * via `make test-asan`).
 */
#include <string.h>

#include "arena.h"
#include "ast.h"
#include "diag.h"
#include "eval.h"
#include "parser.h"
#include "resolve.h"
#include "test.h"

int sp_test_failures = 0;

/* Scénario court mais dense : classes, contrats require/ensure/
 * invariant, old, tableaux, chaînes, boucle. */
static const char k_scenario[] =
    "class Cell\n"
    "  invariant non_negative: @v >= 0\n"
    "  def initialize(n)\n"
    "    require arg: n >= 0\n"
    "    @v = n\n"
    "  end\n"
    "  def bump\n"
    "    @v = @v + 1\n"
    "    ensure keeps: result > old(@v)\n"
    "    @v\n"
    "  end\n"
    "  def v\n"
    "    @v\n"
    "  end\n"
    "end\n"
    "c = Cell.new(0)\n"
    "t = []\n"
    "i = 0\n"
    "while i < 10\n"
    "  t.push(c.bump)\n"
    "  i += 1\n"
    "end\n"
    "s = \"ok\"\n"
    "puts(t.length + s.length)\n";

static bool run_scenario(SpDiag *diag, bool *ran_to_completion,
                         size_t *alloc_count_out)
{
    SpArena a;
    SpParser p;
    SpAst ast;
    SpNodeId prog = SP_NODE_INVALID;
    SpProgram rp;
    SpEvalLimits lim;
    bool ok;

    *ran_to_completion = false;
    *alloc_count_out = 0;
    if (!sp_arena_init(&a, 1 << 20)) {
        return false;
    }
    ok = sp_ast_init(&ast, &a) &&
         sp_parser_init(&p, k_scenario, sizeof(k_scenario) - 1,
                        &a, diag, &ast) &&
         sp_parser_run(&p, &prog) &&
         sp_resolve(&a, diag, &ast, prog, &rp);
    if (ok) {
        memset(&lim, 0, sizeof(lim));
        lim.max_steps = 1000000;
        lim.max_call_depth = 64;
        ok = sp_eval_program(&a, diag, &ast, &rp, &lim);
    }
    *alloc_count_out = sp_arena_alloc_count(&a);
    sp_arena_destroy(&a);
    *ran_to_completion = ok;
    return ok;
}

static void test_inject_every_alloc(void)
{
    SpDiag diag = {0};
    bool done = false;
    size_t total = 0;
    size_t n;

    /* course propre : nombre total de points d'allocation */
    ASSERT_TRUE(run_scenario(&diag, &done, &total));
    ASSERT_TRUE(done);
    ASSERT_FALSE(diag.has_error);
    ASSERT_TRUE(total > 0 && total < 100000);

    /* pour chaque n, la n-ième tentative d'allocation échoue ;
     * le premier n qui laisse le scénario se terminer marque la
     * couverture complète des points (n > total). */
    for (n = 1; n <= total + 2; n++) {
        SpDiag d = {0};
        bool complete = false;
        size_t allocs = 0;

        sp_arena_test_arm(n);
        if (run_scenario(&d, &complete, &allocs)) {
            /* succès : l'injection était au-delà du dernier point */
            ASSERT_TRUE(n > total);
            ASSERT_FALSE(d.has_error);
            ASSERT_TRUE(complete);
            break;
        }
        /* échec : il DOIT être diagnostiqué proprement (jamais
         * silencieux), avec un code valide */
        ASSERT_TRUE(d.has_error);
        ASSERT_TRUE(d.code > SP_ERR_NONE);
        ASSERT_TRUE(d.code <= SP_ERR_INTERNAL);
        ASSERT_TRUE(d.msg[0] != '\0');
    }
    ASSERT_TRUE(n > total); /* tous les points ont été injectés */
    sp_arena_test_arm(0);   /* désarme (idempotent par précaution) */
}

int main(void)
{
    SP_TEST_BEGIN_RUN("safety_oom_inject");
    test_inject_every_alloc();
    SP_TEST_END_RUN();
}
