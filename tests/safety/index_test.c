/* safety_index_test.c — bornes d'index CP-10 : tout accès passe par
 * la normalisation Ruby (négatifs inclus), aucun accès C hors des
 * buffers, append en fin contrôlé (0..len), OOM et INT64 extremes
 * sans crash ni écriture partielle. */
#include "test.h"

#include <string.h>

#include "arena.h"
#include "config.h"
#include "diag.h"
#include "eval.h"
#include "object.h"
#include "parser.h"
#include "resolve.h"

int sp_test_failures = 0;

static void test_set_extend_bounds(void)
{
    SpArena a;
    SpArray *arr;
    SpIndexStatus st;
    SpValue out;

    ASSERT_TRUE(sp_arena_init(&a, 1 << 16));
    arr = sp_array_new(&a);
    ASSERT_TRUE(arr != NULL);
    ASSERT_TRUE(sp_array_push(&a, arr, sp_value_int(1)));
    ASSERT_TRUE(sp_array_push(&a, arr, sp_value_int(2)));

    /* index == len : ajout en fin */
    st = SP_INDEX_OUT_OF_BOUNDS;
    ASSERT_TRUE(sp_array_set_extend(&a, arr, 2, sp_value_int(3), &st));
    ASSERT_EQ(st, SP_INDEX_OK);
    ASSERT_EQ(sp_array_length(arr), 3);
    ASSERT_EQ(sp_array_get(arr, 2, &out), SP_INDEX_OK);
    ASSERT_TRUE(sp_value_equal(out, sp_value_int(3)));

    /* index négatif valide : modifie */
    st = SP_INDEX_OUT_OF_BOUNDS;
    ASSERT_TRUE(sp_array_set_extend(&a, arr, -1, sp_value_int(9), &st));
    ASSERT_EQ(st, SP_INDEX_OK);
    ASSERT_EQ(sp_array_get(arr, 2, &out), SP_INDEX_OK);
    ASSERT_TRUE(sp_value_equal(out, sp_value_int(9)));

    /* hors bornes : 0 est refusé sur tableau vide, len+1 et au-delà */
    st = SP_INDEX_OK;
    ASSERT_TRUE(sp_array_set_extend(&a, arr, 4, sp_value_nil(), &st));
    ASSERT_EQ(st, SP_INDEX_OUT_OF_BOUNDS);
    ASSERT_EQ(sp_array_length(arr), 3); /* inchangé */

    {
        SpArray *empty = sp_array_new(&a);

        ASSERT_TRUE(empty != NULL);
        st = SP_INDEX_OK;
        ASSERT_TRUE(sp_array_set_extend(&a, empty, 0, sp_value_nil(),
                                        &st));
        ASSERT_EQ(st, SP_INDEX_OK); /* 0 == len : append */
        ASSERT_EQ(sp_array_length(empty), 1);
        st = SP_INDEX_OK;
        ASSERT_TRUE(sp_array_set_extend(&a, empty, -2, sp_value_nil(),
                                        &st));
        ASSERT_EQ(st, SP_INDEX_OUT_OF_BOUNDS);
        ASSERT_EQ(sp_array_length(empty), 1);
    }

    /* extrêmes : jamais convertis en accès C */
    st = SP_INDEX_OK;
    ASSERT_TRUE(sp_array_set_extend(&a, arr, INT64_MAX, sp_value_nil(),
                                    &st));
    ASSERT_EQ(st, SP_INDEX_OUT_OF_BOUNDS);
    st = SP_INDEX_OK;
    ASSERT_TRUE(sp_array_set_extend(&a, arr, INT64_MIN, sp_value_nil(),
                                    &st));
    ASSERT_EQ(st, SP_INDEX_OUT_OF_BOUNDS);
    ASSERT_EQ(sp_array_length(arr), 3);

    sp_arena_destroy(&a);
}

/* OOM injecté : l'append en fin échoue proprement, tableau inchangé. */
static void test_set_extend_oom(void)
{
    SpArena a;
    SpArray *arr;
    SpIndexStatus st;
    size_t i;

    ASSERT_TRUE(sp_arena_init(&a, 1024));
    arr = sp_array_new(&a);
    ASSERT_TRUE(arr != NULL);
    /* remplit l'arène */
    for (i = 0; i < 64; i++) {
        if (!sp_array_push(&a, arr, sp_value_int((int64_t)i))) {
            break;
        }
    }
    ASSERT_TRUE(sp_array_length(arr) > 0);
    st = SP_INDEX_OK;
    ASSERT_FALSE(sp_array_set_extend(&a, arr, (int64_t)sp_array_length(arr),
                                     sp_value_int(99), &st));
    ASSERT_EQ(sp_array_length(arr), i); /* inchangé */
    sp_arena_destroy(&a);
}

/* Programmes complets : index extrêmes via l'évaluateur, jamais de
 * crash, première erreur gagne. */
static void test_program_extremes(void)
{
    struct {
        const char *src;
        SpErrorCode code;
    } cases[] = {
        { "a = [1]\na[9223372036854775807] = 1\n", SP_ERR_INDEX },
        { "a = [1]\na[-9223372036854775808] = 1\n", SP_ERR_INDEX },
        { "a = [1]\nx = a[9223372036854775807]\nputs(1)\n",
          SP_ERR_NONE },
        { "a = [1]\nputs(a[-9223372036854775808] == nil)\n",
          SP_ERR_NONE },
    };
    size_t i;

    for (i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        SpArena a;
        SpDiag diag = {0};
        SpParser p;
        SpAst ast;
        SpNodeId prog = SP_NODE_INVALID;
        SpProgram rp;

        ASSERT_TRUE(sp_arena_init(&a, 1 << 18));
        if (!sp_ast_init(&ast, &a) ||
            !sp_parser_init(&p, cases[i].src, strlen(cases[i].src), &a,
                            &diag, &ast) ||
            !sp_parser_run(&p, &prog) ||
            !sp_resolve(&a, &diag, &ast, prog, &rp)) {
            printf("ECHEC extreme %zu : rejet avant execution\n", i);
            sp_test_failures++;
        } else if (!sp_eval_program(&a, &diag, &ast, &rp, NULL)) {
            if (diag.code != cases[i].code) {
                printf("ECHEC extreme %zu : code %d attendu %d\n", i,
                       (int)diag.code, (int)cases[i].code);
                sp_test_failures++;
            }
        } else if (cases[i].code != SP_ERR_NONE) {
            printf("ECHEC extreme %zu : programme accepte\n", i);
            sp_test_failures++;
        }
        sp_arena_destroy(&a);
    }
}

int main(void)
{
    SP_TEST_BEGIN_RUN("safety_index");
    test_set_extend_bounds();
    test_set_extend_oom();
    test_program_extremes();
    SP_TEST_END_RUN();
}
