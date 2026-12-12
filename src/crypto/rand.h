/* rand.h — CSPRNG : getrandom(2) / arc4random_buf / /dev/urandom.
 * Retour 0 = OK. Jamais de source faible. */
#ifndef SP_CRYPTO_RAND_H
#define SP_CRYPTO_RAND_H

#include <stddef.h>
#include <stdint.h>

int sp_csprng_bytes(uint8_t *buf, size_t n);

#endif
