/* pbkdf2.h — PBKDF2-HMAC-SHA256 vendored (RFC 8018 §5.2, vecteurs RFC 7914).
 * HMAC-SHA256 (RFC 2104) interne. Aucune allocation. */
#ifndef SP_CRYPTO_PBKDF2_H
#define SP_CRYPTO_PBKDF2_H

#include <stddef.h>
#include <stdint.h>

/* dklen <= 64 (borne du plan CP-76). out doit faire dklen octets. */
void sp_pbkdf2_hmac_sha256(const uint8_t *pwd, size_t pwd_len,
                           const uint8_t *salt, size_t salt_len,
                           uint32_t iterations, uint8_t *out, size_t dklen);

#endif
