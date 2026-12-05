/* test.h — mini harness de test C (CP-01).
 *
 * Usage : compter les échecs globalement, un main() par binaire de test.
 * Ne dépend de rien hors libc.
 */
#ifndef SP_TEST_H
#define SP_TEST_H

#include <stdio.h>
#include <string.h>

extern int sp_test_failures;

#define SP_TEST_BEGIN_RUN(name)                                             \
    do {                                                                    \
        printf("== %s ==\n", name);                                         \
    } while (0)

#define SP_TEST_END_RUN()                                                   \
    do {                                                                    \
        if (sp_test_failures == 0) {                                        \
            printf("TOUT OK\n");                                            \
            return 0;                                                       \
        }                                                                   \
        printf("%d ECHEC(S)\n", sp_test_failures);                          \
        return 1;                                                           \
    } while (0)

#define ASSERT_TRUE(cond)                                                   \
    do {                                                                    \
        if (!(cond)) {                                                      \
            printf("ECHEC %s:%d : ASSERT_TRUE(%s)\n", __FILE__, __LINE__,   \
                   #cond);                                                  \
            sp_test_failures++;                                             \
        }                                                                   \
    } while (0)

#define ASSERT_FALSE(cond) ASSERT_TRUE(!(cond))

#define ASSERT_EQ(a, b)                                                     \
    do {                                                                    \
        long long sp_a_ = (long long)(a);                                   \
        long long sp_b_ = (long long)(b);                                   \
        if (sp_a_ != sp_b_) {                                               \
            printf("ECHEC %s:%d : ASSERT_EQ(%s, %s) : %lld != %lld\n",      \
                   __FILE__, __LINE__, #a, #b, sp_a_, sp_b_);               \
            sp_test_failures++;                                             \
        }                                                                   \
    } while (0)

#define ASSERT_STREQ(a, b)                                                  \
    do {                                                                    \
        const char *sp_a_ = (a);                                            \
        const char *sp_b_ = (b);                                            \
        if (sp_a_ == NULL || sp_b_ == NULL || strcmp(sp_a_, sp_b_) != 0) {  \
            printf("ECHEC %s:%d : ASSERT_STREQ(%s, %s) : '%s' != '%s'\n",   \
                   __FILE__, __LINE__, #a, #b,                              \
                   sp_a_ != NULL ? sp_a_ : "(null)",                        \
                   sp_b_ != NULL ? sp_b_ : "(null)");                       \
            sp_test_failures++;                                             \
        }                                                                   \
    } while (0)

/* code attendu = code de sortie processus (docs/grammar.md §6). */
#define ASSERT_STATUS(spcode, expected_exit)                                \
    do {                                                                    \
        int sp_got_ = sp_exit_code(spcode);                                 \
        int sp_want_ = (expected_exit);                                     \
        if (sp_got_ != sp_want_) {                                          \
            printf("ECHEC %s:%d : ASSERT_STATUS(%s) : %d != %d\n",          \
                   __FILE__, __LINE__, #spcode, sp_got_, sp_want_);         \
            sp_test_failures++;                                             \
        }                                                                   \
    } while (0)

#endif /* SP_TEST_H */
