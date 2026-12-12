/* rand.c — CSPRNG multi-plateforme, sans allocation. */
#include "rand.h"

#include <stdio.h>
#include <string.h>

#if defined(__linux__)
#include <sys/random.h>
#endif
#if defined(__APPLE__)
#include <stdlib.h>
#endif

int sp_csprng_bytes(uint8_t *buf, size_t n)
{
#if defined(__linux__)
    size_t off = 0;
    while (off < n) {
        ssize_t r = getrandom(buf + off, n - off, 0);
        if (r < 0) {
            return -1;
        }
        off += (size_t)r;
    }
    return 0;
#elif defined(__APPLE__)
    arc4random_buf(buf, n);
    return 0;
#else
    FILE *f = fopen("/dev/urandom", "rb");
    size_t got;
    if (f == NULL) {
        return -1;
    }
    got = fread(buf, 1, n, f);
    fclose(f);
    return got == n ? 0 : -1;
#endif
}
