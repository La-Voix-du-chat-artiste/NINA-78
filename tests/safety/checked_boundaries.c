/* checked_boundaries.c — test de sûreté CP-02.
 *
 * Croise les valeurs frontières de int64_t et size_t avec un oracle
 * __int128 (quand disponible) et une séquence pseudo-aléatoire
 * déterministe. Aucune opération du module ne doit produire d'UB :
 * ce binaire est exécuté sous ASan/UBSan par `make test-asan`.
 */
#include "test.h"

#include <stdint.h>
#include <string.h>

#include "checked.h"

int sp_test_failures = 0;

#define SENTINEL INT64_C(0x5A5A5A5A5A5A5A5A)

static const int64_t k_edges[] = {
    INT64_MIN,
    INT64_MIN + 1,
    INT64_MIN + 2,
    INT64_C(-1000000000000000000),
    -3037000500LL,
    -1000,
    -3,
    -2,
    -1,
    0,
    1,
    2,
    3,
    1000,
    3037000499LL,
    INT64_C(1000000000000000000),
    INT64_MAX - 2,
    INT64_MAX - 1,
    INT64_MAX
};

#define EDGE_COUNT (sizeof(k_edges) / sizeof(k_edges[0]))

static void fail_case(const char *op, int64_t a, int64_t b)
{
    printf("ECHEC %s(%lld, %lld)\n", op, (long long)a, (long long)b);
    sp_test_failures++;
}

#if defined(__SIZEOF_INT128__)

static void check_add(int64_t a, int64_t b)
{
    int64_t out = SENTINEL;
    SpArithStatus st = sp_checked_add_i64(a, b, &out);
    __int128 want = (__int128)a + (__int128)b;
    bool fits = want >= (__int128)INT64_MIN && want <= (__int128)INT64_MAX;

    if (!fits) {
        if (st != SP_ARITH_OVERFLOW || out != SENTINEL) {
            fail_case("add", a, b);
        }
        return;
    }
    if (st != SP_ARITH_OK || out != (int64_t)want) {
        fail_case("add", a, b);
    }
}

static void check_sub(int64_t a, int64_t b)
{
    int64_t out = SENTINEL;
    SpArithStatus st = sp_checked_sub_i64(a, b, &out);
    __int128 want = (__int128)a - (__int128)b;
    bool fits = want >= (__int128)INT64_MIN && want <= (__int128)INT64_MAX;

    if (!fits) {
        if (st != SP_ARITH_OVERFLOW || out != SENTINEL) {
            fail_case("sub", a, b);
        }
        return;
    }
    if (st != SP_ARITH_OK || out != (int64_t)want) {
        fail_case("sub", a, b);
    }
}

static void check_mul(int64_t a, int64_t b)
{
    int64_t out = SENTINEL;
    SpArithStatus st = sp_checked_mul_i64(a, b, &out);
    __int128 want = (__int128)a * (__int128)b;
    bool fits = want >= (__int128)INT64_MIN && want <= (__int128)INT64_MAX;

    if (!fits) {
        if (st != SP_ARITH_OVERFLOW || out != SENTINEL) {
            fail_case("mul", a, b);
        }
        return;
    }
    if (st != SP_ARITH_OK || out != (int64_t)want) {
        fail_case("mul", a, b);
    }
}

static void check_div(int64_t a, int64_t b)
{
    int64_t out = SENTINEL;
    SpArithStatus st = sp_checked_div_i64(a, b, &out);

    if (b == 0) {
        if (st != SP_ARITH_DIV_ZERO || out != SENTINEL) {
            fail_case("div", a, b);
        }
        return;
    }
    if (a == INT64_MIN && b == -1) {
        if (st != SP_ARITH_OVERFLOW || out != SENTINEL) {
            fail_case("div", a, b);
        }
        return;
    }
    {
        __int128 aa = (__int128)a;
        __int128 bb = (__int128)b;
        __int128 q = aa / bb;
        __int128 r = aa % bb;

        if (r != 0 && ((r < 0) != (bb < 0))) {
            q -= 1;
        }
        if (st != SP_ARITH_OK || out != (int64_t)q) {
            fail_case("div", a, b);
        }
    }
}

static void check_mod(int64_t a, int64_t b)
{
    int64_t out = SENTINEL;
    SpArithStatus st = sp_checked_mod_i64(a, b, &out);

    if (b == 0) {
        if (st != SP_ARITH_DIV_ZERO || out != SENTINEL) {
            fail_case("mod", a, b);
        }
        return;
    }
    if (a == INT64_MIN && b == -1) {
        if (st != SP_ARITH_OVERFLOW || out != SENTINEL) {
            fail_case("mod", a, b);
        }
        return;
    }
    {
        __int128 aa = (__int128)a;
        __int128 bb = (__int128)b;
        __int128 r = aa % bb;

        if (r != 0 && ((r < 0) != (bb < 0))) {
            r += bb;
        }
        if (st != SP_ARITH_OK || out != (int64_t)r) {
            fail_case("mod", a, b);
        }
    }
}

static void check_add_size(size_t a, size_t b)
{
    size_t out = 12345;
    SpArithStatus st = sp_checked_add_size(a, b, &out);
    __uint128_t want = (__uint128_t)a + (__uint128_t)b;
    bool fits = want <= (__uint128_t)SIZE_MAX;

    if (!fits) {
        if (st != SP_ARITH_OVERFLOW || out != 12345) {
            printf("ECHEC add_size(%zu, %zu)\n", a, b);
            sp_test_failures++;
        }
        return;
    }
    if (st != SP_ARITH_OK || out != (size_t)want) {
        printf("ECHEC add_size(%zu, %zu)\n", a, b);
        sp_test_failures++;
    }
}

static void check_mul_size(size_t a, size_t b)
{
    size_t out = 12345;
    SpArithStatus st = sp_checked_mul_size(a, b, &out);
    __uint128_t want = (__uint128_t)a * (__uint128_t)b;
    bool fits = want <= (__uint128_t)SIZE_MAX;

    if (!fits) {
        if (st != SP_ARITH_OVERFLOW || out != 12345) {
            printf("ECHEC mul_size(%zu, %zu)\n", a, b);
            sp_test_failures++;
        }
        return;
    }
    if (st != SP_ARITH_OK || out != (size_t)want) {
        printf("ECHEC mul_size(%zu, %zu)\n", a, b);
        sp_test_failures++;
    }
}

static uint64_t g_rng = UINT64_C(0x9E3779B97F4A7C15);

static uint64_t rng_next(void)
{
    g_rng ^= g_rng << 13;
    g_rng ^= g_rng >> 7;
    g_rng ^= g_rng << 17;
    return g_rng;
}

static int64_t rng_i64(void)
{
    uint64_t bits = rng_next();
    int64_t value;

    memcpy(&value, &bits, sizeof(value));
    return value;
}

static void test_edges_cross_product(void)
{
    size_t i;
    size_t j;

    for (i = 0; i < EDGE_COUNT; i++) {
        check_sub(k_edges[i], k_edges[i]);
        for (j = 0; j < EDGE_COUNT; j++) {
            check_add(k_edges[i], k_edges[j]);
            check_sub(k_edges[i], k_edges[j]);
            check_mul(k_edges[i], k_edges[j]);
            check_div(k_edges[i], k_edges[j]);
            check_mod(k_edges[i], k_edges[j]);
        }
    }
}

static void test_random_pairs(void)
{
    size_t i;

    for (i = 0; i < 20000; i++) {
        int64_t a = (i % 7 == 0)
                        ? k_edges[(size_t)(rng_next() % (uint64_t)EDGE_COUNT)]
                        : rng_i64();
        int64_t b = (i % 5 == 0)
                        ? k_edges[(size_t)(rng_next() % (uint64_t)EDGE_COUNT)]
                        : rng_i64();

        check_add(a, b);
        check_sub(a, b);
        check_mul(a, b);
        check_div(a, b);
        check_mod(a, b);
    }
}

static void test_size_extremes(void)
{
    static const size_t edges[] = {
        0, 1, 2, 3, 1024, SIZE_MAX / 2, SIZE_MAX / 2 + 1,
        SIZE_MAX - 2, SIZE_MAX - 1, SIZE_MAX
    };
    size_t i;
    size_t j;

    for (i = 0; i < sizeof(edges) / sizeof(edges[0]); i++) {
        for (j = 0; j < sizeof(edges) / sizeof(edges[0]); j++) {
            check_add_size(edges[i], edges[j]);
            check_mul_size(edges[i], edges[j]);
        }
    }
}

#else /* pas de __int128 : cas fixes seulement */

static void test_edges_cross_product(void)
{
    int64_t out;

    ASSERT_TRUE(sp_checked_add_i64(INT64_MAX, 1, &out) == SP_ARITH_OVERFLOW);
    ASSERT_TRUE(sp_checked_sub_i64(INT64_MIN, 1, &out) == SP_ARITH_OVERFLOW);
    ASSERT_TRUE(sp_checked_mul_i64(INT64_MIN, -1, &out) == SP_ARITH_OVERFLOW);
    ASSERT_TRUE(sp_checked_div_i64(INT64_MIN, -1, &out) == SP_ARITH_OVERFLOW);
    ASSERT_TRUE(sp_checked_mod_i64(INT64_MIN, -1, &out) == SP_ARITH_OVERFLOW);
    ASSERT_TRUE(sp_checked_div_i64(-7, 2, &out) == SP_ARITH_OK);
    ASSERT_EQ(out, -4);
    ASSERT_TRUE(sp_checked_mod_i64(-7, 2, &out) == SP_ARITH_OK);
    ASSERT_EQ(out, 1);
}

static void test_random_pairs(void) { }
static void test_size_extremes(void)
{
    size_t out;

    ASSERT_TRUE(sp_checked_add_size(SIZE_MAX, 1, &out) == SP_ARITH_OVERFLOW);
    ASSERT_TRUE(sp_checked_mul_size(SIZE_MAX, 2, &out) == SP_ARITH_OVERFLOW);
}

#endif

static void test_conversions(void)
{
    size_t s = 0;
    int64_t i = 0;
    uint32_t u = 0;

    ASSERT_TRUE(sp_checked_i64_to_size(INT64_MAX, &s));
    ASSERT_FALSE(sp_checked_i64_to_size(-1, &s));
    ASSERT_TRUE(sp_checked_size_to_i64((size_t)INT64_MAX, &i));
    ASSERT_TRUE(i == INT64_MAX);
    ASSERT_TRUE(sp_checked_size_to_u32((size_t)UINT32_MAX, &u));
    ASSERT_TRUE(u == UINT32_MAX);
    ASSERT_FALSE(sp_checked_i64_to_u32(INT64_MIN, &u));
    ASSERT_FALSE(sp_checked_i64_to_u32(-1, &u));
    ASSERT_FALSE(sp_checked_i64_to_u32((int64_t)UINT32_MAX + 1, &u));
#if SIZE_MAX > UINT32_MAX
    ASSERT_FALSE(sp_checked_size_to_u32((size_t)UINT32_MAX + 1, &u));
#endif
#if SIZE_MAX > INT64_MAX
    ASSERT_FALSE(sp_checked_size_to_i64(SIZE_MAX, &i));
#endif
}

static void test_literal_boundary(void)
{
    uint64_t mag = 0;
    int64_t v = 0;

    ASSERT_TRUE(sp_checked_parse_u64_magnitude("9223372036854775808", 19,
                                               &mag));
    ASSERT_TRUE(sp_checked_magnitude_to_i64(mag, true, &v));
    ASSERT_EQ(v, INT64_MIN);
    ASSERT_FALSE(sp_checked_magnitude_to_i64(mag, false, &v));
    ASSERT_TRUE(sp_checked_parse_u64_magnitude("9223372036854775809", 19,
                                               &mag));
    ASSERT_FALSE(sp_checked_magnitude_to_i64(mag, true, &v));
    ASSERT_TRUE(sp_checked_magnitude_to_i64(UINT64_C(3037000499) * 3037000499u,
                                            false, &v));
}

int main(void)
{
    SP_TEST_BEGIN_RUN("checked_boundaries");
    test_edges_cross_product();
    test_random_pairs();
    test_size_extremes();
    test_conversions();
    test_literal_boundary();
    SP_TEST_END_RUN();
}
