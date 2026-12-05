/* checked_test.c — tests unitaires CP-02 : bornes, sémantique Ruby,
 * conversions, littéraux, sortie intacte en cas d'échec.
 */
#include "test.h"

#include "checked.h"

int sp_test_failures = 0;

#define SENTINEL INT64_C(0x5A5A5A5A5A5A5A5A)

static void expect_i64(SpArithStatus st, int64_t got, int64_t want,
                       SpArithStatus want_st, const char *what)
{
    if (st != want_st) {
        printf("ECHEC %s : statut %d != %d\n", what, (int)st, (int)want_st);
        sp_test_failures++;
        return;
    }
    if (st == SP_ARITH_OK && got != want) {
        printf("ECHEC %s : %lld != %lld\n", what, (long long)got,
               (long long)want);
        sp_test_failures++;
    }
}

/* Vérifie l'échec ET que la sortie n'a pas bougé. */
static void expect_i64_fail(SpArithStatus st, int64_t got,
                            SpArithStatus want_st, const char *what)
{
    if (st != want_st) {
        printf("ECHEC %s : statut %d != %d\n", what, (int)st, (int)want_st);
        sp_test_failures++;
        return;
    }
    if (got != SENTINEL) {
        printf("ECHEC %s : sortie modifiée malgré l'échec (%lld)\n", what,
               (long long)got);
        sp_test_failures++;
    }
}

static void test_add_sub_neg(void)
{
    int64_t r;

    r = SENTINEL;
    expect_i64(sp_checked_add_i64(2, 3, &r), r, 5, SP_ARITH_OK, "2+3");
    r = SENTINEL;
    expect_i64(sp_checked_add_i64(-2, -3, &r), r, -5, SP_ARITH_OK, "-2+-3");
    r = SENTINEL;
    expect_i64(sp_checked_add_i64(INT64_MAX, 0, &r), r, INT64_MAX,
               SP_ARITH_OK, "MAX+0");
    r = SENTINEL;
    expect_i64(sp_checked_add_i64(INT64_MIN, 0, &r), r, INT64_MIN,
               SP_ARITH_OK, "MIN+0");
    r = SENTINEL;
    expect_i64(sp_checked_add_i64(INT64_MAX - 1, 1, &r), r, INT64_MAX,
               SP_ARITH_OK, "MAX-1+1");
    r = SENTINEL;
    expect_i64(sp_checked_add_i64(INT64_MIN + 1, -1, &r), r, INT64_MIN,
               SP_ARITH_OK, "MIN+1+-1");

    /* INT64_MAX + 1, INT64_MIN - 1 : échec avant l'opération C */
    r = SENTINEL;
    expect_i64_fail(sp_checked_add_i64(INT64_MAX, 1, &r), r,
                    SP_ARITH_OVERFLOW, "MAX+1");
    r = SENTINEL;
    expect_i64_fail(sp_checked_add_i64(INT64_MIN, -1, &r), r,
                    SP_ARITH_OVERFLOW, "MIN+-1");
    r = SENTINEL;
    expect_i64_fail(sp_checked_add_i64(INT64_MAX, INT64_MAX, &r), r,
                    SP_ARITH_OVERFLOW, "MAX+MAX");
    r = SENTINEL;
    expect_i64_fail(sp_checked_add_i64(INT64_MIN, INT64_MIN, &r), r,
                    SP_ARITH_OVERFLOW, "MIN+MIN");
    r = SENTINEL;
    expect_i64(sp_checked_add_i64(INT64_MIN, INT64_MAX, &r), r, -1,
               SP_ARITH_OK, "MIN+MAX"); /* cas limite qui passe */

    /* soustraction */
    r = SENTINEL;
    expect_i64(sp_checked_sub_i64(INT64_MAX, INT64_MAX, &r), r, 0,
               SP_ARITH_OK, "MAX-MAX");
    r = SENTINEL;
    expect_i64(sp_checked_sub_i64(INT64_MIN, INT64_MIN, &r), r, 0,
               SP_ARITH_OK, "MIN-MIN");
    r = SENTINEL;
    expect_i64(sp_checked_sub_i64(INT64_MIN, -1, &r), r, INT64_MIN + 1,
               SP_ARITH_OK, "MIN--1 (représentable)");
    r = SENTINEL;
    expect_i64(sp_checked_sub_i64(INT64_MAX, 1, &r), r, INT64_MAX - 1,
               SP_ARITH_OK, "MAX-1 (représentable)");
    r = SENTINEL;
    expect_i64_fail(sp_checked_sub_i64(INT64_MIN, 1, &r), r,
                    SP_ARITH_OVERFLOW, "MIN-1");
    r = SENTINEL;
    expect_i64_fail(sp_checked_sub_i64(INT64_MAX, -1, &r), r,
                    SP_ARITH_OVERFLOW, "MAX--1");
    r = SENTINEL;
    expect_i64_fail(sp_checked_sub_i64(0, INT64_MIN, &r), r,
                    SP_ARITH_OVERFLOW, "0-MIN");
    r = SENTINEL;
    expect_i64_fail(sp_checked_sub_i64(INT64_MIN, INT64_MAX, &r), r,
                    SP_ARITH_OVERFLOW, "MIN-MAX");

    /* négation */
    r = SENTINEL;
    expect_i64(sp_checked_neg_i64(0, &r), r, 0, SP_ARITH_OK, "-0");
    r = SENTINEL;
    expect_i64(sp_checked_neg_i64(5, &r), r, -5, SP_ARITH_OK, "-5");
    r = SENTINEL;
    expect_i64(sp_checked_neg_i64(-5, &r), r, 5, SP_ARITH_OK, "--5");
    r = SENTINEL;
    expect_i64(sp_checked_neg_i64(INT64_MAX, &r), r, INT64_MIN + 1,
               SP_ARITH_OK, "-MAX");
    r = SENTINEL;
    expect_i64_fail(sp_checked_neg_i64(INT64_MIN, &r), r,
                    SP_ARITH_OVERFLOW, "-MIN");
}

static void test_mul(void)
{
    int64_t r;

    r = SENTINEL;
    expect_i64(sp_checked_mul_i64(0, INT64_MIN, &r), r, 0, SP_ARITH_OK,
               "0*MIN");
    r = SENTINEL;
    expect_i64(sp_checked_mul_i64(INT64_MAX, 0, &r), r, 0, SP_ARITH_OK,
               "MAX*0");
    r = SENTINEL;
    expect_i64(sp_checked_mul_i64(-1, -1, &r), r, 1, SP_ARITH_OK, "-1*-1");
    r = SENTINEL;
    expect_i64(sp_checked_mul_i64(INT64_MAX, 1, &r), r, INT64_MAX,
               SP_ARITH_OK, "MAX*1");
    r = SENTINEL;
    expect_i64(sp_checked_mul_i64(INT64_MIN, 1, &r), r, INT64_MIN,
               SP_ARITH_OK, "MIN*1");

    /* INT64_MIN * -1 ne tient pas dans int64_t : échec, pas 0 */
    r = SENTINEL;
    expect_i64_fail(sp_checked_mul_i64(INT64_MIN, -1, &r), r,
                    SP_ARITH_OVERFLOW, "MIN*-1 (échec)");
    r = SENTINEL;
    expect_i64_fail(sp_checked_mul_i64(INT64_MIN, 2, &r), r,
                    SP_ARITH_OVERFLOW, "MIN*2");
    r = SENTINEL;
    expect_i64_fail(sp_checked_mul_i64(INT64_MAX, 2, &r), r,
                    SP_ARITH_OVERFLOW, "MAX*2");
    r = SENTINEL;
    expect_i64_fail(sp_checked_mul_i64(-3037000500LL, 3037000500LL, &r), r,
                    SP_ARITH_OVERFLOW, "-3037000500^2");
    r = SENTINEL;
    expect_i64(sp_checked_mul_i64(3037000499LL, 3037000499LL, &r), r,
               9223372030926249001LL, SP_ARITH_OK, "3037000499^2");
}

static void test_div_mod_ruby(void)
{
    static const struct {
        int64_t a;
        int64_t b;
        int64_t q;
        int64_t m;
    } cases[] = {
        {7, 2, 3, 1},
        {-7, 2, -4, 1},
        {7, -2, -4, -1},
        {-7, -2, 3, -1},
        {0, 5, 0, 0},
        {0, -5, 0, 0},
        {1, 2, 0, 1},
        {-1, 2, -1, 1},
        {1, -2, -1, -1},
        {-1, -2, 0, -1},
        {INT64_MIN, 1, INT64_MIN, 0},
        {INT64_MAX, 1, INT64_MAX, 0},
        {INT64_MIN, 2, INT64_MIN / 2, 0},
        {INT64_MIN, 3, INT64_C(-3074457345618258603), 1},
        {INT64_MAX, 3, INT64_C(3074457345618258602), 1},
        {INT64_MAX, -3, INT64_C(-3074457345618258603), -2},
        {INT64_MIN, -3, INT64_C(3074457345618258602), -2},
        {-6, 3, -2, 0},
        {6, -3, -2, 0},
        {-6, -3, 2, 0},
    };
    size_t i;

    for (i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        int64_t q = SENTINEL;
        int64_t m = SENTINEL;
        char label[96];

        snprintf(label, sizeof(label), "div %lld/%lld",
                 (long long)cases[i].a, (long long)cases[i].b);
        expect_i64(sp_checked_div_i64(cases[i].a, cases[i].b, &q), q,
                   cases[i].q, SP_ARITH_OK, label);
        snprintf(label, sizeof(label), "mod %lld%%%lld",
                 (long long)cases[i].a, (long long)cases[i].b);
        expect_i64(sp_checked_mod_i64(cases[i].a, cases[i].b, &m), m,
                   cases[i].m, SP_ARITH_OK, label);
    }

    /* division / modulo par zéro */
    {
        int64_t q = SENTINEL;
        int64_t m = SENTINEL;
        expect_i64_fail(sp_checked_div_i64(1, 0, &q), q, SP_ARITH_DIV_ZERO,
                        "1/0");
        expect_i64_fail(sp_checked_mod_i64(1, 0, &m), m, SP_ARITH_DIV_ZERO,
                        "1%0");
        expect_i64_fail(sp_checked_div_i64(0, 0, &q), q, SP_ARITH_DIV_ZERO,
                        "0/0");
        expect_i64_fail(sp_checked_mod_i64(0, 0, &m), m, SP_ARITH_DIV_ZERO,
                        "0%0");
        expect_i64_fail(sp_checked_div_i64(INT64_MIN, 0, &q), q,
                        SP_ARITH_DIV_ZERO, "MIN/0");
    }

    /* les deux cas INT64_MIN / -1 et % -1 échouent (LIM-006) */
    {
        int64_t q = SENTINEL;
        int64_t m = SENTINEL;
        expect_i64_fail(sp_checked_div_i64(INT64_MIN, -1, &q), q,
                        SP_ARITH_OVERFLOW, "MIN/-1");
        expect_i64_fail(sp_checked_mod_i64(INT64_MIN, -1, &m), m,
                        SP_ARITH_OVERFLOW, "MIN%-1");
    }
}

static void test_size(void)
{
    size_t r;

    r = 99;
    ASSERT_TRUE(sp_checked_add_size(1, 2, &r) == SP_ARITH_OK);
    ASSERT_EQ(r, 3);
    r = 99;
    ASSERT_TRUE(sp_checked_add_size(SIZE_MAX, 0, &r) == SP_ARITH_OK);
    ASSERT_TRUE(r == SIZE_MAX);
    r = 99;
    ASSERT_TRUE(sp_checked_add_size(SIZE_MAX - 1, 1, &r) == SP_ARITH_OK);
    ASSERT_TRUE(r == SIZE_MAX);

    r = 99;
    ASSERT_TRUE(sp_checked_add_size(SIZE_MAX, 1, &r) == SP_ARITH_OVERFLOW);
    ASSERT_EQ(r, 99);
    r = 99;
    ASSERT_TRUE(sp_checked_add_size(1, SIZE_MAX, &r) == SP_ARITH_OVERFLOW);
    ASSERT_EQ(r, 99);
    r = 99;
    ASSERT_TRUE(sp_checked_add_size(SIZE_MAX / 2 + 1, SIZE_MAX / 2 + 1, &r)
                == SP_ARITH_OVERFLOW);
    ASSERT_EQ(r, 99);

    r = 99;
    ASSERT_TRUE(sp_checked_mul_size(0, SIZE_MAX, &r) == SP_ARITH_OK);
    ASSERT_EQ(r, 0);
    r = 99;
    ASSERT_TRUE(sp_checked_mul_size(SIZE_MAX, 1, &r) == SP_ARITH_OK);
    ASSERT_TRUE(r == SIZE_MAX);
    r = 99;
    ASSERT_TRUE(sp_checked_mul_size(1, SIZE_MAX, &r) == SP_ARITH_OK);
    ASSERT_TRUE(r == SIZE_MAX);
    r = 99;
    ASSERT_TRUE(sp_checked_mul_size(SIZE_MAX, 2, &r) == SP_ARITH_OVERFLOW);
    ASSERT_EQ(r, 99);
    r = 99;
    ASSERT_TRUE(sp_checked_mul_size(SIZE_MAX / 2 + 1, 2, &r)
                == SP_ARITH_OVERFLOW);
    ASSERT_EQ(r, 99);
}

static void test_conversions(void)
{
    size_t s = 77;
    int64_t i = 77;
    uint32_t u = 77;

    /* int64 -> size_t */
    s = SIZE_MAX;
    ASSERT_TRUE(sp_checked_i64_to_size(0, &s));
    ASSERT_EQ(s, 0);
    ASSERT_TRUE(sp_checked_i64_to_size(INT64_MAX, &s));
    ASSERT_EQ(s, (size_t)INT64_MAX);
    s = 77;
    ASSERT_FALSE(sp_checked_i64_to_size(-1, &s));
    ASSERT_TRUE(s == 77);
    ASSERT_FALSE(sp_checked_i64_to_size(INT64_MIN, &s));
    ASSERT_TRUE(s == 77);

    /* size_t -> int64 */
    i = 77;
    ASSERT_TRUE(sp_checked_size_to_i64(0, &i));
    ASSERT_EQ(i, 0);
    ASSERT_TRUE(sp_checked_size_to_i64((size_t)INT64_MAX, &i));
    ASSERT_EQ(i, INT64_MAX);
#if SIZE_MAX > INT64_MAX
    i = 77;
    ASSERT_FALSE(sp_checked_size_to_i64(SIZE_MAX, &i));
    ASSERT_EQ(i, 77);
    ASSERT_FALSE(sp_checked_size_to_i64((size_t)INT64_MAX + 1, &i));
    ASSERT_EQ(i, 77);
#endif

    /* int64 -> uint32 */
    u = 77;
    ASSERT_TRUE(sp_checked_i64_to_u32(0, &u));
    ASSERT_EQ(u, 0);
    ASSERT_TRUE(sp_checked_i64_to_u32(4294967295LL, &u));
    ASSERT_TRUE(u == UINT32_MAX);
    u = 77;
    ASSERT_FALSE(sp_checked_i64_to_u32(-1, &u));
    ASSERT_TRUE(u == 77);
    ASSERT_FALSE(sp_checked_i64_to_u32(4294967296LL, &u));
    ASSERT_TRUE(u == 77);

    /* size_t -> uint32 */
    u = 77;
    ASSERT_TRUE(sp_checked_size_to_u32(0, &u));
    ASSERT_EQ(u, 0);
    ASSERT_TRUE(sp_checked_size_to_u32((size_t)UINT32_MAX, &u));
    ASSERT_TRUE(u == UINT32_MAX);
#if SIZE_MAX > UINT32_MAX
    u = 77;
    ASSERT_FALSE(sp_checked_size_to_u32((size_t)UINT32_MAX + 1, &u));
    ASSERT_TRUE(u == 77);
#endif
}

static void test_magnitudes(void)
{
    uint64_t mag = 99;
    int64_t v = 99;

    ASSERT_TRUE(sp_checked_parse_u64_magnitude("0", 1, &mag));
    ASSERT_EQ(mag, 0);
    ASSERT_TRUE(sp_checked_parse_u64_magnitude("9223372036854775808", 19,
                                               &mag));
    ASSERT_TRUE(mag == (uint64_t)INT64_MAX + 1u);
    ASSERT_TRUE(sp_checked_parse_u64_magnitude("18446744073709551615", 20,
                                               &mag));
    ASSERT_TRUE(mag == UINT64_MAX);

    mag = 99;
    ASSERT_FALSE(sp_checked_parse_u64_magnitude("", 0, &mag));
    ASSERT_EQ(mag, 99);
    ASSERT_FALSE(sp_checked_parse_u64_magnitude(NULL, 1, &mag));
    ASSERT_FALSE(sp_checked_parse_u64_magnitude("+1", 2, &mag));
    ASSERT_FALSE(sp_checked_parse_u64_magnitude("-1", 2, &mag));
    ASSERT_FALSE(sp_checked_parse_u64_magnitude("1_0", 3, &mag));
    ASSERT_FALSE(sp_checked_parse_u64_magnitude("12a", 3, &mag));
    ASSERT_FALSE(sp_checked_parse_u64_magnitude("18446744073709551616", 20,
                                                &mag));
    ASSERT_EQ(mag, 99);

    /* magnitude -> int64 : la règle de docs/grammar.md §5 */
    ASSERT_TRUE(sp_checked_magnitude_to_i64(0, false, &v));
    ASSERT_EQ(v, 0);
    ASSERT_TRUE(sp_checked_magnitude_to_i64(0, true, &v));
    ASSERT_EQ(v, 0);
    ASSERT_TRUE(sp_checked_magnitude_to_i64((uint64_t)INT64_MAX, false, &v));
    ASSERT_EQ(v, INT64_MAX);
    ASSERT_TRUE(sp_checked_magnitude_to_i64((uint64_t)INT64_MAX, true, &v));
    ASSERT_EQ(v, -INT64_MAX);
    ASSERT_TRUE(sp_checked_magnitude_to_i64((uint64_t)INT64_MAX + 1u, true,
                                            &v));
    ASSERT_EQ(v, INT64_MIN);

    v = 99;
    ASSERT_FALSE(sp_checked_magnitude_to_i64((uint64_t)INT64_MAX + 1u, false,
                                             &v));
    ASSERT_EQ(v, 99);
    ASSERT_FALSE(sp_checked_magnitude_to_i64((uint64_t)INT64_MAX + 2u, true,
                                             &v));
    ASSERT_EQ(v, 99);
    ASSERT_FALSE(sp_checked_magnitude_to_i64(UINT64_MAX, true, &v));
    ASSERT_EQ(v, 99);
}

int main(void)
{
    SP_TEST_BEGIN_RUN("checked_test");
    test_add_sub_neg();
    test_mul();
    test_div_mod_ruby();
    test_size();
    test_conversions();
    test_magnitudes();
    SP_TEST_END_RUN();
}
