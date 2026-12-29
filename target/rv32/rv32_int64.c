/* rv32_int64.c — 64-bit divide/mod helpers for RV32 (no libgcc on target).
 *
 * The RV32 target profile keeps NINA ints as signed 64-bit; clang lowers
 * `int64_t /` and `%` on RV32 to __divdi3/__moddi3. Freestanding QEMU
 * builds do not link libgcc/compiler-rt by default, so provide the four
 * classic helpers here with shift/subtract long division (32-bit ops only).
 */
#include <stdint.h>

static uint64_t udivmod64(uint64_t n, uint64_t d, uint64_t *rem)
{
    uint64_t q = 0;
    uint64_t r = 0;
    int i;

    if (d == 0u) {
        if (rem != 0) {
            *rem = 0;
        }
        return 0;
    }
    for (i = 63; i >= 0; i--) {
        r = (r << 1) | ((n >> (uint32_t)i) & 1u);
        if (r >= d) {
            r -= d;
            q |= ((uint64_t)1 << (uint32_t)i);
        }
    }
    if (rem != 0) {
        *rem = r;
    }
    return q;
}

static uint64_t abs64(int64_t v, int *neg)
{
    if (v < 0) {
        *neg = !*neg;
        return (uint64_t)(-(v + 1)) + 1u;
    }
    return (uint64_t)v;
}

uint64_t __udivdi3(uint64_t a, uint64_t b)
{
    return udivmod64(a, b, 0);
}

uint64_t __umoddi3(uint64_t a, uint64_t b)
{
    uint64_t r = 0;

    (void)udivmod64(a, b, &r);
    return r;
}

int64_t __divdi3(int64_t a, int64_t b)
{
    int neg = 0;
    uint64_t ua = abs64(a, &neg);
    uint64_t ub = abs64(b, &neg);
    uint64_t q = udivmod64(ua, ub, 0);

    if (neg) {
        return (int64_t)(~q + 1u);
    }
    return (int64_t)q;
}

int64_t __moddi3(int64_t a, int64_t b)
{
    int neg = 0;
    int bneg = 0;
    uint64_t ua = abs64(a, &neg);
    uint64_t ub = abs64(b, &bneg);
    uint64_t r = 0;

    (void)udivmod64(ua, ub, &r);
    if (neg) {
        return (int64_t)(~r + 1u);
    }
    return (int64_t)r;
}
