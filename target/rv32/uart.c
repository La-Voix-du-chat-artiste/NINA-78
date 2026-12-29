/* uart.c — 16550 UART and QEMU virt sifive_test output for the RV32 target. */
#include "rv32.h"

#define UART0 0x10000000u
#define UART_LSR (UART0 + 5u)
#define SIFIVE_TEST 0x100000u

void rv32_putc(char c)
{
    while ((*(volatile uint8_t *)UART_LSR & 0x20u) == 0u) {
        /* wait for THR empty */
    }
    *(volatile uint8_t *)UART0 = (uint8_t)c;
}

void rv32_puts(const char *s)
{
    while (*s != '\0') {
        rv32_putc(*s++);
    }
}

void rv32_put_hex32(uint32_t v)
{
    static const char hex[] = "0123456789abcdef";
    int shift;

    for (shift = 28; shift >= 0; shift -= 4) {
        rv32_putc(hex[(v >> (uint32_t)shift) & 0xFu]);
    }
}

void rv32_put_u32(uint32_t v)
{
    char buf[12];
    int n = 0;

    if (v == 0u) {
        rv32_putc('0');
        return;
    }
    while (v > 0u && n < (int)sizeof(buf)) {
        buf[n++] = (char)('0' + (v % 10u));
        v /= 10u;
    }
    while (n > 0) {
        rv32_putc(buf[--n]);
    }
}

void rv32_put_i32(int32_t v)
{
    uint32_t mag;

    if (v < 0) {
        rv32_putc('-');
        mag = (uint32_t)(-(int64_t)v);
    } else {
        mag = (uint32_t)v;
    }
    rv32_put_u32(mag);
}

void rv32_put_i64(int64_t v)
{
    uint64_t mag;
    char buf[24];
    int n = 0;

    if (v < 0) {
        rv32_putc('-');
        mag = (uint64_t)(-(v + 1)) + 1u;
    } else {
        mag = (uint64_t)v;
    }
    if (mag == 0u) {
        rv32_putc('0');
        return;
    }
    while (mag > 0u && n < (int)sizeof(buf)) {
        buf[n++] = (char)('0' + (int)(mag % 10u));
        mag /= 10u;
    }
    while (n > 0) {
        rv32_putc(buf[--n]);
    }
}

/* Called from start.S with the rv32_main return code in a0? start.S writes
 * sifive_test directly; this helper is kept for trap/debug paths. */
void rv32_finish(int code)
{
    uint32_t val = (code == 0) ? 0x5555u : 0x3333u;

    *(volatile uint32_t *)SIFIVE_TEST = val;
    for (;;) {
    }
}
