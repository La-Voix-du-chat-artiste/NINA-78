/* value_test.c — valeur taguée, vérité Ruby, égalité MVP (CP-04). */
#include "test.h"

#include <string.h>

#include "arena.h"
#include "object.h"
#include "value.h"

int sp_test_failures = 0;

static void test_constructors_and_accessors(void)
{
    SpValue v;
    int64_t i;
    bool b;

    /* nil par défaut, tag vérifié */
    v = sp_value_nil();
    ASSERT_TRUE(v.tag == SP_VAL_NIL);
    ASSERT_FALSE(sp_value_as_int(v, &i));
    ASSERT_FALSE(sp_value_as_bool(v, &b));
    ASSERT_FALSE(sp_value_as_string(v, NULL));

    v = sp_value_int(-5);
    ASSERT_TRUE(sp_value_as_int(v, &i));
    ASSERT_EQ(i, -5);
    ASSERT_FALSE(sp_value_as_bool(v, &b));

    v = sp_value_bool(true);
    ASSERT_TRUE(sp_value_as_bool(v, &b));
    ASSERT_TRUE(b);
    ASSERT_FALSE(sp_value_as_int(v, &i));

    /* mauvais tag : *out inchangé */
    i = 42;
    ASSERT_FALSE(sp_value_as_int(sp_value_nil(), &i));
    ASSERT_EQ(i, 42);
}

static void test_truthiness(void)
{
    ASSERT_FALSE(sp_value_truthy(sp_value_nil()));
    ASSERT_FALSE(sp_value_truthy(sp_value_bool(false)));
    ASSERT_TRUE(sp_value_truthy(sp_value_bool(true)));

    /* 0, "" et [] sont vrais (docs/contracts.md) */
    ASSERT_TRUE(sp_value_truthy(sp_value_int(0)));
    ASSERT_TRUE(sp_value_truthy(sp_value_int(-1)));
}

static void test_equality(void)
{
    SpArena a;
    SpString *s1, *s2;
    SpArray *arr1, *arr2;
    SpValue vs1, vs2, varr1;

    ASSERT_TRUE(sp_arena_init(&a, 1 << 20));

    /* scalaires par valeur */
    ASSERT_TRUE(sp_value_equal(sp_value_nil(), sp_value_nil()));
    ASSERT_TRUE(sp_value_equal(sp_value_int(7), sp_value_int(7)));
    ASSERT_FALSE(sp_value_equal(sp_value_int(7), sp_value_int(8)));
    ASSERT_TRUE(sp_value_equal(sp_value_bool(true), sp_value_bool(true)));
    /* tags différents jamais égaux, même « valeur » apparente */
    ASSERT_FALSE(sp_value_equal(sp_value_nil(), sp_value_bool(false)));
    ASSERT_FALSE(sp_value_equal(sp_value_int(1), sp_value_bool(true)));

    /* chaînes par octets */
    ASSERT_TRUE(sp_string_from_bytes(&a, "abc", 3, &s1));
    ASSERT_TRUE(sp_string_from_bytes(&a, "abc", 3, &s2));
    ASSERT_TRUE(sp_string_from_bytes(&a, "abd", 3, NULL));
    vs1 = sp_value_string(s1);
    vs2 = sp_value_string(s2);
    ASSERT_TRUE(sp_value_equal(vs1, vs2));       /* contenus identiques */
    ASSERT_FALSE(sp_value_equal(vs1, sp_value_string(NULL)));

    /* tableaux par identité, même contenus */
    arr1 = sp_array_new(&a);
    arr2 = sp_array_new(&a);
    ASSERT_TRUE(arr1 != NULL && arr2 != NULL);
    ASSERT_TRUE(sp_array_push(&a, arr1, sp_value_int(1)));
    ASSERT_TRUE(sp_array_push(&a, arr2, sp_value_int(1)));
    varr1 = sp_value_array(arr1);
    ASSERT_TRUE(sp_value_equal(varr1, varr1));
    ASSERT_FALSE(sp_value_equal(varr1, sp_value_array(arr2)));

    /* objets et classes : identité, jamais par contenu */
    {
        SpClass *k1 = sp_class_new(&a, 0, NULL);
        SpClass *k2 = sp_class_new(&a, 0, NULL);
        SpObject *o1 = sp_object_new(&a, k1);
        SpObject *o2 = sp_object_new(&a, k1);

        ASSERT_TRUE(k1 != NULL && k2 != NULL && o1 != NULL && o2 != NULL);
        ASSERT_TRUE(sp_value_equal(sp_value_object(o1), sp_value_object(o1)));
        ASSERT_FALSE(sp_value_equal(sp_value_object(o1),
                                    sp_value_object(o2)));
        ASSERT_TRUE(sp_value_equal(sp_value_class(k1), sp_value_class(k1)));
        ASSERT_FALSE(sp_value_equal(sp_value_class(k1),
                                    sp_value_class(k2)));
    }

    sp_arena_destroy(&a);
}

static void test_string_accessors(void)
{
    SpValue v;
    SpString *s;
    SpArena a;

    ASSERT_TRUE(sp_arena_init(&a, 1 << 16));
    ASSERT_TRUE(sp_string_from_bytes(&a, "hello", 5, &s));
    v = sp_value_string(s);
    ASSERT_TRUE(sp_value_as_string(v, &s));
    ASSERT_EQ(s->len, 5);
    ASSERT_FALSE(sp_value_as_array(v, NULL));
    sp_arena_destroy(&a);
}

int main(void)
{
    SP_TEST_BEGIN_RUN("value_test");
    test_constructors_and_accessors();
    test_truthiness();
    test_equality();
    test_string_accessors();
    SP_TEST_END_RUN();
}
