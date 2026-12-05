/* checked.c — implémentation portable C17 des opérations contrôlées.
 *
 * Aucun builtin compilateur n'est requis. Les bornes sont testées AVANT
 * l'opération ; ainsi UBSan ne voit jamais de dépassement signé.
 */
#include "checked.h"

#define SP_I64_MAX_AS_U64 ((uint64_t)INT64_MAX)
#define SP_I64_MIN_MAGNITUDE (SP_I64_MAX_AS_U64 + 1u)

SpArithStatus sp_checked_add_i64(int64_t a, int64_t b, int64_t *out)
{
    if (b > 0 && a > INT64_MAX - b) {
        return SP_ARITH_OVERFLOW;
    }
    if (b < 0 && a < INT64_MIN - b) {
        return SP_ARITH_OVERFLOW;
    }
    *out = a + b;
    return SP_ARITH_OK;
}

SpArithStatus sp_checked_sub_i64(int64_t a, int64_t b, int64_t *out)
{
    if (b < 0 && a > INT64_MAX + b) {
        return SP_ARITH_OVERFLOW;
    }
    if (b > 0 && a < INT64_MIN + b) {
        return SP_ARITH_OVERFLOW;
    }
    *out = a - b;
    return SP_ARITH_OK;
}

SpArithStatus sp_checked_neg_i64(int64_t a, int64_t *out)
{
    if (a == INT64_MIN) {
        return SP_ARITH_OVERFLOW;
    }
    *out = -a;
    return SP_ARITH_OK;
}

SpArithStatus sp_checked_mul_i64(int64_t a, int64_t b, int64_t *out)
{
    /* Magnitudes en uint64_t : |INT64_MIN| = 2^63 est représentable. */
    uint64_t ua = a < 0 ? (uint64_t)(-(a + 1)) + 1u : (uint64_t)a;
    uint64_t ub = b < 0 ? (uint64_t)(-(b + 1)) + 1u : (uint64_t)b;
    uint64_t product;
    bool negative = (a < 0) != (b < 0);

    if (ua != 0 && ub > UINT64_MAX / ua) {
        return SP_ARITH_OVERFLOW;
    }
    product = ua * ub;
    if (negative) {
        if (product > SP_I64_MIN_MAGNITUDE) {
            return SP_ARITH_OVERFLOW;
        }
        if (product == SP_I64_MIN_MAGNITUDE) {
            *out = INT64_MIN;
        } else {
            *out = -(int64_t)product;
        }
    } else {
        if (product > SP_I64_MAX_AS_U64) {
            return SP_ARITH_OVERFLOW;
        }
        *out = (int64_t)product;
    }
    return SP_ARITH_OK;
}

SpArithStatus sp_checked_div_i64(int64_t a, int64_t b, int64_t *out)
{
    int64_t quotient;
    int64_t remainder;

    if (b == 0) {
        return SP_ARITH_DIV_ZERO;
    }
    if (a == INT64_MIN && b == -1) {
        return SP_ARITH_OVERFLOW;
    }
    quotient = a / b;
    remainder = a % b;
    if (remainder != 0 && (remainder < 0) != (b < 0)) {
        /* C tronque vers zéro ; Ruby arrondit vers -infini. */
        SpArithStatus status = sp_checked_sub_i64(quotient, 1, &quotient);
        if (status != SP_ARITH_OK) {
            return status;
        }
    }
    *out = quotient;
    return SP_ARITH_OK;
}

SpArithStatus sp_checked_mod_i64(int64_t a, int64_t b, int64_t *out)
{
    int64_t remainder;

    if (b == 0) {
        return SP_ARITH_DIV_ZERO;
    }
    if (a == INT64_MIN && b == -1) {
        return SP_ARITH_OVERFLOW;
    }
    remainder = a % b;
    if (remainder != 0 && (remainder < 0) != (b < 0)) {
        /* Le reste prend le signe du diviseur, comme en Ruby. */
        SpArithStatus status = sp_checked_add_i64(remainder, b, &remainder);
        if (status != SP_ARITH_OK) {
            return status;
        }
    }
    *out = remainder;
    return SP_ARITH_OK;
}

SpArithStatus sp_checked_add_size(size_t a, size_t b, size_t *out)
{
    if (b > SIZE_MAX - a) {
        return SP_ARITH_OVERFLOW;
    }
    *out = a + b;
    return SP_ARITH_OK;
}

SpArithStatus sp_checked_mul_size(size_t a, size_t b, size_t *out)
{
    if (a != 0 && b > SIZE_MAX / a) {
        return SP_ARITH_OVERFLOW;
    }
    *out = a * b;
    return SP_ARITH_OK;
}

bool sp_checked_i64_to_size(int64_t v, size_t *out)
{
    if (v < 0) {
        return false;
    }
    if ((uint64_t)v > (uint64_t)SIZE_MAX) {
        return false;
    }
    *out = (size_t)v;
    return true;
}

bool sp_checked_size_to_i64(size_t v, int64_t *out)
{
#if SIZE_MAX > INT64_MAX
    if ((uint64_t)v > (uint64_t)INT64_MAX) {
        return false;
    }
#endif
    *out = (int64_t)v;
    return true;
}

bool sp_checked_i64_to_u32(int64_t v, uint32_t *out)
{
    if (v < 0) {
        return false;
    }
    if ((uint64_t)v > (uint64_t)UINT32_MAX) {
        return false;
    }
    *out = (uint32_t)v;
    return true;
}

bool sp_checked_size_to_u32(size_t v, uint32_t *out)
{
    if ((uint64_t)v > (uint64_t)UINT32_MAX) {
        return false;
    }
    *out = (uint32_t)v;
    return true;
}

bool sp_checked_parse_u64_magnitude(const char *digits, size_t len,
                                    uint64_t *out)
{
    uint64_t value = 0;
    size_t i;

    if (digits == NULL || out == NULL || len == 0) {
        return false;
    }
    for (i = 0; i < len; i++) {
        unsigned char c = (unsigned char)digits[i];
        uint64_t digit;

        if (c < (unsigned char)'0' || c > (unsigned char)'9') {
            return false;
        }
        digit = (uint64_t)(c - (unsigned char)'0');
        if (value > (UINT64_MAX - digit) / 10u) {
            return false;
        }
        value = value * 10u + digit;
    }
    *out = value;
    return true;
}

bool sp_checked_magnitude_to_i64(uint64_t magnitude, bool negative,
                                 int64_t *out)
{
    if (!negative) {
        if (magnitude > SP_I64_MAX_AS_U64) {
            return false;
        }
        *out = (int64_t)magnitude;
        return true;
    }
    if (magnitude > SP_I64_MIN_MAGNITUDE) {
        return false;
    }
    if (magnitude == SP_I64_MIN_MAGNITUDE) {
        *out = INT64_MIN;
    } else {
        *out = -(int64_t)magnitude;
    }
    return true;
}
