/* decimal.c — décimal fixe façon COBOL (CP-48) : mantissa int64,
 * échelle 10^9. Les produits intermédiaires passent par __int128 pour
 * ne perdre aucun chiffre avant la troncature finale.
 */
#include "decimal.h"

#include "checked.h"

SpDecStatus sp_dec_from_int(int64_t i, int64_t *out)
{
    SpArithStatus st = sp_checked_mul_i64(i, SP_DEC_SCALE, out);

    return st == SP_ARITH_OK ? SP_DEC_OK : SP_DEC_OVERFLOW;
}

SpDecStatus sp_dec_add(int64_t a, int64_t b, int64_t *out)
{
    SpArithStatus st = sp_checked_add_i64(a, b, out);

    return st == SP_ARITH_OK ? SP_DEC_OK : SP_DEC_OVERFLOW;
}

SpDecStatus sp_dec_sub(int64_t a, int64_t b, int64_t *out)
{
    SpArithStatus st = sp_checked_sub_i64(a, b, out);

    return st == SP_ARITH_OK ? SP_DEC_OK : SP_DEC_OVERFLOW;
}

SpDecStatus sp_dec_mul(int64_t a, int64_t b, int64_t *out)
{
    __int128 p = (__int128)a * (__int128)b;
    __int128 q = p / SP_DEC_SCALE; /* troncature vers zéro (COBOL) */

    if (q > (__int128)INT64_MAX || q < (__int128)INT64_MIN) {
        return SP_DEC_OVERFLOW;
    }
    *out = (int64_t)q;
    return SP_DEC_OK;
}

SpDecStatus sp_dec_div(int64_t a, int64_t b, int64_t *out)
{
    __int128 num, q;

    if (b == 0) {
        return SP_DEC_DIV_ZERO;
    }
    num = (__int128)a * SP_DEC_SCALE;
    q = num / b;
    if (q > (__int128)INT64_MAX || q < (__int128)INT64_MIN) {
        return SP_DEC_OVERFLOW;
    }
    *out = (int64_t)q;
    return SP_DEC_OK;
}

SpDecStatus sp_dec_mod(int64_t a, int64_t b, int64_t *out)
{
    SpArithStatus st;

    if (b == 0) {
        return SP_DEC_DIV_ZERO;
    }
    st = sp_checked_mod_i64(a, b, out);
    return st == SP_ARITH_OK ? SP_DEC_OK : SP_DEC_OVERFLOW;
}

SpDecStatus sp_dec_neg(int64_t a, int64_t *out)
{
    if (a == INT64_MIN) {
        return SP_DEC_OVERFLOW;
    }
    *out = -a;
    return SP_DEC_OK;
}

int sp_dec_cmp(int64_t a, int64_t b)
{
    if (a < b) {
        return -1;
    }
    return a > b ? 1 : 0;
}

int sp_dec_format(int64_t m, char *buf, size_t cap)
{
    uint64_t mag;
    int n = 0;
    int i;
    int int_len;
    int frac_len;

    if (cap < 2) {
        return -1;
    }
    if (m < 0) {
        if (n + 1 >= (int)cap) {
            return -1;
        }
        buf[n++] = '-';
        mag = (uint64_t)(-(m + 1)) + 1u; /* sûr pour INT64_MIN */
    } else {
        mag = (uint64_t)m;
    }
    /* décompose la magnitude : partie entière puis 9 chiffres */
    {
        uint64_t ip = mag / (uint64_t)SP_DEC_SCALE;
        uint64_t fp = mag % (uint64_t)SP_DEC_SCALE;
        char ibuf[24];
        int il = 0;
        char fbuf[SP_DEC_SCALE_DIGITS];
        int k;

        if (ip == 0) {
            ibuf[il++] = '0';
        }
        while (ip > 0) {
            ibuf[il++] = (char)('0' + (ip % 10u));
            ip /= 10u;
        }
        for (k = SP_DEC_SCALE_DIGITS - 1; k >= 0; k--) {
            fbuf[k] = (char)('0' + (fp % 10u));
            fp /= 10u;
        }
        /* élagage des zéros de la partie fractionnaire */
        frac_len = SP_DEC_SCALE_DIGITS;
        while (frac_len > 0 && fbuf[frac_len - 1] == '0') {
            frac_len--;
        }
        int_len = il;
        if (n + int_len + (frac_len > 0 ? 1 + frac_len : 0) + 1 > (int)cap) {
            return -1;
        }
        for (i = int_len - 1; i >= 0; i--) {
            buf[n++] = ibuf[i];
        }
        if (frac_len > 0) {
            buf[n++] = '.';
            for (i = 0; i < frac_len; i++) {
                buf[n++] = fbuf[i];
            }
        }
    }
    buf[n] = '\0';
    return n;
}
