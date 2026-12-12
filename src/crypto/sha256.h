/* sha256.h — SHA-256 vendored (FIPS 180-4), vecteurs RFC 6234.
 * Aucune allocation : buffers fournis par l'appelant. */
#ifndef SP_CRYPTO_SHA256_H
#define SP_CRYPTO_SHA256_H

#include <stddef.h>
#include <stdint.h>

typedef struct SpSha256 {
    uint32_t h[8];
    uint64_t total_len; /* octets totaux */
    uint8_t buf[64];
    size_t buf_len;
} SpSha256;

void sp_sha256_init(SpSha256 *c);
void sp_sha256_update(SpSha256 *c, const uint8_t *data, size_t len);
void sp_sha256_final(SpSha256 *c, uint8_t out[32]);
/* one-shot */
void sp_sha256(const uint8_t *data, size_t len, uint8_t out[32]);

#endif
