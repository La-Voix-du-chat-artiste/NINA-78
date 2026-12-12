/* pbkdf2.c — HMAC-SHA256 + PBKDF2 vendored (RFC 2104 / RFC 8018). */
#include "pbkdf2.h"

#include <string.h>

#include "sha256.h"

static void hmac_sha256(const uint8_t *key, size_t key_len,
                        const uint8_t *msg, size_t msg_len, uint8_t out[32])
{
    uint8_t k[64];
    uint8_t ipad[64], opad[64];
    SpSha256 c;
    uint8_t inner[32];
    unsigned i;

    memset(k, 0, sizeof(k));
    if (key_len > 64) {
        sp_sha256(key, key_len, k); /* clé > bloc -> hash */
    } else {
        memcpy(k, key, key_len);
    }
    for (i = 0; i < 64; i++) {
        ipad[i] = (uint8_t)(k[i] ^ 0x36u);
        opad[i] = (uint8_t)(k[i] ^ 0x5cu);
    }
    sp_sha256_init(&c);
    sp_sha256_update(&c, ipad, 64);
    sp_sha256_update(&c, msg, msg_len);
    sp_sha256_final(&c, inner);
    sp_sha256_init(&c);
    sp_sha256_update(&c, opad, 64);
    sp_sha256_update(&c, inner, 32);
    sp_sha256_final(&c, out);
}

void sp_pbkdf2_hmac_sha256(const uint8_t *pwd, size_t pwd_len,
                           const uint8_t *salt, size_t salt_len,
                           uint32_t iterations, uint8_t *out, size_t dklen)
{
    uint32_t block = 1;
    size_t done = 0;

    while (done < dklen) {
        uint8_t u[32], t[32], salt_block[256];
        size_t salt_block_len = salt_len;
        uint32_t j;
        size_t take;

        if (salt_len + 4 > sizeof(salt_block)) {
            salt_block_len = 0; /* sel trop long : tronqué par le contrat appelant */
        }
        memcpy(salt_block, salt, salt_block_len);
        salt_block[salt_block_len] = (uint8_t)(block >> 24);
        salt_block[salt_block_len + 1] = (uint8_t)(block >> 16);
        salt_block[salt_block_len + 2] = (uint8_t)(block >> 8);
        salt_block[salt_block_len + 3] = (uint8_t)block;

        hmac_sha256(pwd, pwd_len, salt_block, salt_block_len + 4, u);
        memcpy(t, u, 32);
        for (j = 1; j < iterations; j++) {
            hmac_sha256(pwd, pwd_len, u, 32, u);
            for (unsigned k = 0; k < 32; k++) {
                t[k] ^= u[k];
            }
        }
        take = dklen - done;
        if (take > 32) {
            take = 32;
        }
        memcpy(out + done, t, take);
        done += take;
        block++;
    }
}
