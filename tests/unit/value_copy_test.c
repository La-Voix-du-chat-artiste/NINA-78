/* value_copy_test.c — tests unitaires CP-18 : deep-copy inter-arènes. */
#include "test.h"

#include <stdio.h>

#include "config.h"
#include "object.h"
#include "value.h"

int sp_test_failures = 0;

static void test_scalars(void)
{
    SpArena a, b;
    SpValue out;
    int64_t i;
    bool b_flag;

    ASSERT_TRUE(sp_arena_init(&a, 4096));
    ASSERT_TRUE(sp_arena_init(&b, 4096));

    ASSERT_EQ(sp_value_deep_copy(&b, sp_value_nil(), 0, &out), SP_COPY_OK);
    ASSERT_EQ(out.tag, SP_VAL_NIL);
    ASSERT_EQ(sp_value_deep_copy(&b, sp_value_bool(true), 0, &out),
              SP_COPY_OK);
    ASSERT_TRUE(sp_value_as_bool(out, &b_flag));
    ASSERT_TRUE(b_flag);
    ASSERT_EQ(sp_value_deep_copy(&b, sp_value_int(-42), 0, &out),
              SP_COPY_OK);
    ASSERT_TRUE(sp_value_as_int(out, &i));
    ASSERT_EQ(i, -42);

    /* NULL sûrs */
    ASSERT_EQ(sp_value_deep_copy(NULL, sp_value_int(1), 0, &out),
              SP_COPY_OOM);
    ASSERT_EQ(sp_value_deep_copy(&b, sp_value_int(1), 0, NULL),
              SP_COPY_OOM);

    sp_arena_destroy(&a);
    sp_arena_destroy(&b);
}

static void test_string_array_isolation(void)
{
    SpArena a, b;
    SpValue src, out;
    SpString *s;
    SpArray *arr;
    SpString *s_copy;
    SpArray *arr_copy;
    int64_t i;

    ASSERT_TRUE(sp_arena_init(&a, 65536));
    ASSERT_TRUE(sp_arena_init(&b, 65536));

    /* source : chaîne + tableau [str, [1, 2]] dans l'arène a */
    ASSERT_TRUE(sp_string_from_bytes(&a, "hello", 5, &s));
    src = sp_value_string(s);
    ASSERT_EQ(sp_value_deep_copy(&b, src, 0, &out), SP_COPY_OK);
    ASSERT_TRUE(sp_value_as_string(out, &s_copy));
    ASSERT_TRUE(s_copy != s); /* pointeur distinct : arènes séparées */
    ASSERT_TRUE(sp_string_equal(s, s_copy));
    /* mutation de la source : la copie ne change pas */
    ASSERT_TRUE(sp_string_append(&a, s, "!", 1));
    ASSERT_EQ(sp_string_length(s_copy), 5);

    arr = sp_array_new(&a);
    ASSERT_TRUE(sp_array_push(&a, arr, sp_value_int(1)));
    ASSERT_TRUE(sp_array_push(&a, arr, sp_value_string(s)));
    src = sp_value_array(arr);
    ASSERT_EQ(sp_value_deep_copy(&b, src, 0, &out), SP_COPY_OK);
    ASSERT_TRUE(sp_value_as_array(out, &arr_copy));
    ASSERT_TRUE(arr_copy != arr);
    ASSERT_EQ(sp_array_length(arr_copy), 2);
    ASSERT_TRUE(sp_array_get(arr_copy, 0, &out) == SP_INDEX_OK);
    ASSERT_TRUE(sp_value_as_int(out, &i));
    ASSERT_EQ(i, 1);

    sp_arena_destroy(&a);
    sp_arena_destroy(&b);
}

static void test_depth_and_unsupported(void)
{
    SpArena a, b;
    SpValue out;
    SpArray *arr;
    size_t i;

    ASSERT_TRUE(sp_arena_init(&a, 1 << 20));
    ASSERT_TRUE(sp_arena_init(&b, 1 << 20));

    /* tableau imbriqué au-delà de SP_COPY_DEPTH_MAX */
    arr = sp_array_new(&a);
    for (i = 0; i <= SP_COPY_DEPTH_MAX + 1; i++) {
        SpArray *next = sp_array_new(&a);
        ASSERT_TRUE(next != NULL);
        ASSERT_TRUE(sp_array_push(&a, next, sp_value_array(arr)));
        arr = next;
    }
    ASSERT_EQ(sp_value_deep_copy(&b, sp_value_array(arr), 0, &out),
              SP_COPY_DEPTH);

    /* objet / classe : refus explicite, jamais de pointeur partagé */
    ASSERT_EQ(sp_value_deep_copy(&b, sp_value_object(NULL), 0, &out),
              SP_COPY_UNSUPPORTED);
    ASSERT_EQ(sp_value_deep_copy(&b, sp_value_class(NULL), 0, &out),
              SP_COPY_UNSUPPORTED);

    sp_arena_destroy(&a);
    sp_arena_destroy(&b);
}

static void test_oom_no_partial_value(void)
{
    SpArena a, b;
    SpValue out;
    SpArray *arr;

    ASSERT_TRUE(sp_arena_init(&a, 65536));
    /* arène destination minuscule : la copie échoue, out inchangé */
    ASSERT_TRUE(sp_arena_init(&b, 64));
    arr = sp_array_new(&a);
    ASSERT_TRUE(sp_array_push(&a, arr, sp_value_int(1)));
    ASSERT_TRUE(sp_array_push(&a, arr, sp_value_int(2)));
    out = sp_value_int(999);
    ASSERT_EQ(sp_value_deep_copy(&b, sp_value_array(arr), 0, &out),
              SP_COPY_OOM);
    ASSERT_TRUE(sp_value_as_int(out, &(int64_t){0}) || out.tag == SP_VAL_INT);
    ASSERT_EQ(out.tag, SP_VAL_INT); /* non modifié : pas de valeur partielle */

    sp_arena_destroy(&a);
    sp_arena_destroy(&b);
}

int main(void)
{
    test_scalars();
    test_string_array_isolation();
    test_depth_and_unsupported();
    test_oom_no_partial_value();
    if (sp_test_failures == 0) {
        printf("value_copy_test : TOUT OK\n");
        return 0;
    }
    printf("value_copy_test : %d ECHEC(s)\n", sp_test_failures);
    return 1;
}
