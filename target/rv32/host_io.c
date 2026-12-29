/* host_io.c — stdio-backed I/O shim so the RV32 transcript program also
 * builds and runs on the host for reference parity. */
#include "rv32.h"

#include <stdio.h>

void rv32_putc(char c)
{
    putchar((unsigned char)c);
}

void rv32_puts(const char *s)
{
    fputs(s, stdout);
}

void rv32_put_u32(uint32_t v)
{
    printf("%u", (unsigned)v);
}

void rv32_put_i32(int32_t v)
{
    printf("%d", (int)v);
}

void rv32_put_i64(int64_t v)
{
    printf("%lld", (long long)v);
}

void rv32_put_hex32(uint32_t v)
{
    printf("%08x", (unsigned)v);
}

int rv32_main(void);

int main(void)
{
    int rc = rv32_main();

    fflush(stdout);
    return rc;
}
