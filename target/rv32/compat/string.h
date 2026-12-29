/* Minimal freestanding <string.h> for the RV32 bare-metal build.
 * Only the functions src/mach.c needs; implementations in target/rv32/string.c. */
#ifndef RV32_COMPAT_STRING_H
#define RV32_COMPAT_STRING_H

#include <stddef.h>

void *memcpy(void *dst, const void *src, size_t n);
void *memset(void *dst, int c, size_t n);
void *memchr(const void *s, int c, size_t n);
int memcmp(const void *a, const void *b, size_t n);

#endif
