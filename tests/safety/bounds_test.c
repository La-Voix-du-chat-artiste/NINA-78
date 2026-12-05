/* safety_bounds_test.c — bornes CP-04 : index extrêmes, limites de
 * croissance, OOM injecté. Aucun accès C hors bornes, aucun crash. */
#include "test.h"

#include <string.h>

#include "arena.h"
#include "config.h"
#include "object.h"

int sp_test_failures = 0;

static void test_index_extremes(void)
{
    SpArena a;
    SpArray *arr;
    SpValue out;
    size_t pos;

    ASSERT_TRUE(sp_arena_init(&a, 1 << 16));
    arr = sp_array_new(&a);
    ASSERT_TRUE(arr != NULL);
    ASSERT_TRUE(sp_array_push(&a, arr, sp_value_int(42)));

    /* INT64_MIN / INT64_MAX hors bornes, jamais convertis en accès */
    ASSERT_EQ(sp_array_get(arr, INT64_MIN, &out),
              SP_INDEX_OUT_OF_BOUNDS);
    ASSERT_EQ(sp_array_get(arr, INT64_MAX, &out),
              SP_INDEX_OUT_OF_BOUNDS);
    ASSERT_EQ(sp_array_set(arr, INT64_MIN, sp_value_nil()),
              SP_INDEX_OUT_OF_BOUNDS);
    ASSERT_EQ(sp_array_set(arr, INT64_MAX, sp_value_nil()),
              SP_INDEX_OUT_OF_BOUNDS);

    /* le seul index négatif valide est -1 ici */
    ASSERT_EQ(sp_array_get(arr, -1, &out), SP_INDEX_OK);
    ASSERT_TRUE(sp_value_equal(out, sp_value_int(42)));
    ASSERT_EQ(sp_array_get(arr, -2, &out), SP_INDEX_OUT_OF_BOUNDS);

    /* tableau vide : tout index est hors bornes */
    {
        SpArray *empty = sp_array_new(&a);

        ASSERT_TRUE(empty != NULL);
        ASSERT_EQ(sp_array_get(empty, 0, &out), SP_INDEX_OUT_OF_BOUNDS);
        ASSERT_EQ(sp_array_get(empty, -1, &out), SP_INDEX_OUT_OF_BOUNDS);
        ASSERT_EQ(sp_array_normalize_index(0, 0, &pos),
                  SP_INDEX_OUT_OF_BOUNDS);
    }

    /* normalisation : frontière exacte -len */
    {
        SpArray *three = sp_array_new(&a);

        ASSERT_TRUE(three != NULL);
        ASSERT_TRUE(sp_array_push(&a, three, sp_value_int(1)));
        ASSERT_TRUE(sp_array_push(&a, three, sp_value_int(2)));
        ASSERT_TRUE(sp_array_push(&a, three, sp_value_int(3)));
        ASSERT_EQ(sp_array_normalize_index(3, -3, &pos), SP_INDEX_OK);
        ASSERT_EQ(pos, 0);
        ASSERT_EQ(sp_array_normalize_index(3, -4, &pos),
                  SP_INDEX_OUT_OF_BOUNDS);
        ASSERT_EQ(sp_array_normalize_index(3, 2, &pos), SP_INDEX_OK);
        ASSERT_EQ(pos, 2);
        ASSERT_EQ(sp_array_normalize_index(3, 3, &pos),
                  SP_INDEX_OUT_OF_BOUNDS);
        ASSERT_EQ(sp_array_get(three, -3, &out), SP_INDEX_OK);
        ASSERT_TRUE(sp_value_equal(out, sp_value_int(1)));
    }

    /* NULL / arête NULL : refus contrôlé */
    ASSERT_EQ(sp_array_get(NULL, 0, &out), SP_INDEX_OUT_OF_BOUNDS);
    ASSERT_EQ(sp_array_set(NULL, 0, sp_value_nil()),
              SP_INDEX_OUT_OF_BOUNDS);
    ASSERT_FALSE(sp_array_pop(NULL, &out));

    sp_arena_destroy(&a);
}

static void test_capacity_limits(void)
{
    SpArena a;
    SpString *s;

    ASSERT_TRUE(sp_arena_init(&a, 1 << 20));

    /* dépassement des limites de config refusé avant toute allocation */
    ASSERT_FALSE(sp_string_from_bytes(&a, NULL, SP_MAX_STRING_BYTES + 1,
                                      NULL));
    ASSERT_TRUE(sp_string_from_bytes(&a, "x", 1, &s));
    ASSERT_FALSE(sp_string_append(&a, s, NULL, SP_MAX_STRING_BYTES));
    ASSERT_EQ(s->len, 1); /* inchangée */

    sp_arena_destroy(&a);
}

static void test_oom_injection(void)
{
    SpArena a;
    SpArray *arr;
    SpObject *o;
    SpIntern t;
    SpString *s;
    uint32_t id;
    size_t n;

    ASSERT_TRUE(sp_arena_init(&a, 1 << 20));
    arr = sp_array_new(&a);
    ASSERT_TRUE(arr != NULL);
    ASSERT_TRUE(sp_array_push(&a, arr, sp_value_int(1)));
    o = sp_object_new(&a, NULL);
    ASSERT_TRUE(o != NULL);
    ASSERT_TRUE(sp_intern_init(&t));
    ASSERT_TRUE(sp_intern(&t, &a, "@a", 2, &id));
    ASSERT_TRUE(sp_string_from_bytes(&a, "abc", 3, &s));

    /* chaque allocation qui échoue laisse l'objet cible inchangé.
     * D'abord saturer la capacité : le prochain push DOIT allouer. */
    while (arr->len < arr->capacity) {
        ASSERT_TRUE(sp_array_push(&a, arr, sp_value_int(1)));
    }
    sp_arena_test_arm(1);
    ASSERT_FALSE(sp_array_push(&a, arr, sp_value_int(2)));
    ASSERT_EQ(arr->len, arr->capacity);

    sp_arena_test_arm(1);
    ASSERT_FALSE(sp_object_set_ivar(&a, o, id, sp_value_int(9)));
    {
        SpValue out;

        ASSERT_TRUE(sp_object_get_ivar(o, id, &out));
        ASSERT_TRUE(sp_value_equal(out, sp_value_nil()));
    }

    sp_arena_test_arm(1);
    ASSERT_FALSE(sp_string_append(&a, s, "def", 3));
    ASSERT_EQ(s->len, 3);

    sp_arena_test_arm(1);
    ASSERT_FALSE(sp_intern(&t, &a, "@b", 2, &id));
    ASSERT_EQ(t.count, 1);

    /* l'arène reste utilisable après ces échecs */
    {
        size_t cap_before = arr->capacity;

        sp_arena_test_arm(0);
        ASSERT_TRUE(sp_array_push(&a, arr, sp_value_int(2)));
        ASSERT_EQ(arr->len, cap_before + 1);
    }

    /* comptabilité : l'arène ne dépasse jamais son budget */
    ASSERT_TRUE(sp_arena_used_bytes(&a) <= sp_arena_budget(&a));
    n = sp_arena_alloc_count(&a);
    ASSERT_TRUE(n > 0);

    sp_arena_destroy(&a);
    sp_arena_destroy(&a); /* double destroy : LSan silencieux */
}

int main(void)
{
    SP_TEST_BEGIN_RUN("safety_bounds");
    test_index_extremes();
    test_capacity_limits();
    test_oom_injection();
    SP_TEST_END_RUN();
}
