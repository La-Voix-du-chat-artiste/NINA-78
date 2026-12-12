/* aes256gcm.c — AES-256 (FIPS 197) + GCM (NIST SP 800-38D), vendored.
 * Tables S-box standards ; GHASH en GF(2^128) bit-à-bit (clair, auditable,
 * suffisant pour un cache mail — pas un chemin critique perf). */
#include "aes256gcm.h"

#include <string.h>

static const uint8_t SBOX[256] = {
    0x63,0x7c,0x77,0x7b,0xf2,0x6b,0x6f,0xc5,0x30,0x01,0x67,0x2b,0xfe,0xd7,0xab,0x76,
    0xca,0x82,0xc9,0x7d,0xfa,0x59,0x47,0xf0,0xad,0xd4,0xa2,0xaf,0x9c,0xa4,0x72,0xc0,
    0xb7,0xfd,0x93,0x26,0x36,0x3f,0xf7,0xcc,0x34,0xa5,0xe5,0xf1,0x71,0xd8,0x31,0x15,
    0x04,0xc7,0x23,0xc3,0x18,0x96,0x05,0x9a,0x07,0x12,0x80,0xe2,0xeb,0x27,0xb2,0x75,
    0x09,0x83,0x2c,0x1a,0x1b,0x6e,0x5a,0xa0,0x52,0x3b,0xd6,0xb3,0x29,0xe3,0x2f,0x84,
    0x53,0xd1,0x00,0xed,0x20,0xfc,0xb1,0x5b,0x6a,0xcb,0xbe,0x39,0x4a,0x4c,0x58,0xcf,
    0xd0,0xef,0xaa,0xfb,0x43,0x4d,0x33,0x85,0x45,0xf9,0x02,0x7f,0x50,0x3c,0x9f,0xa8,
    0x51,0xa3,0x40,0x8f,0x92,0x9d,0x38,0xf5,0xbc,0xb6,0xda,0x21,0x10,0xff,0xf3,0xd2,
    0xcd,0x0c,0x13,0xec,0x5f,0x97,0x44,0x17,0xc4,0xa7,0x7e,0x3d,0x64,0x5d,0x19,0x73,
    0x60,0x81,0x4f,0xdc,0x22,0x2a,0x90,0x88,0x46,0xee,0xb8,0x14,0xde,0x5e,0x0b,0xdb,
    0xe0,0x32,0x3a,0x0a,0x49,0x06,0x24,0x5c,0xc2,0xd3,0xac,0x62,0x91,0x95,0xe4,0x79,
    0xe7,0xc8,0x37,0x6d,0x8d,0xd5,0x4e,0xa9,0x6c,0x56,0xf4,0xea,0x65,0x7a,0xae,0x08,
    0xba,0x78,0x25,0x2e,0x1c,0xa6,0xb4,0xc6,0xe8,0xdd,0x74,0x1f,0x4b,0xbd,0x8b,0x8a,
    0x70,0x3e,0xb5,0x66,0x48,0x03,0xf6,0x0e,0x61,0x35,0x57,0xb9,0x86,0xc1,0x1d,0x9e,
    0xe1,0xf8,0x98,0x11,0x69,0xd9,0x8e,0x94,0x9b,0x1e,0x87,0xe9,0xce,0x55,0x28,0xdf,
    0x8c,0xa1,0x89,0x0d,0xbf,0xe6,0x42,0x68,0x41,0x99,0x2d,0x0f,0xb0,0x54,0xbb,0x16
};

static const uint8_t RCON[11] = { 0x00,0x01,0x02,0x04,0x08,0x10,0x20,0x40,0x80,0x1b,0x36 };

static uint8_t xtime(uint8_t x)
{
    return (uint8_t)(((uint8_t)(x << 1)) ^ ((x & 0x80u) ? 0x1bu : 0x00u));
}

static uint8_t gmul(uint8_t a, uint8_t b)
{
    uint8_t r = 0;
    while (b != 0) {
        if (b & 1u) {
            r ^= a;
        }
        a = xtime(a);
        b >>= 1;
    }
    return r;
}

/* expansion de clé AES-256 : 60 mots de 32 bits */
static void aes256_expand(const uint8_t key[32], uint8_t rk[240])
{
    unsigned i;
    memcpy(rk, key, 32);
    for (i = 8; i < 60; i++) {
        uint8_t t[4];
        memcpy(t, rk + (i - 1) * 4, 4);
        if (i % 8 == 0) {
            uint8_t tmp = t[0];
            t[0] = (uint8_t)(SBOX[t[1]] ^ RCON[i / 8]);
            t[1] = SBOX[t[2]];
            t[2] = SBOX[t[3]];
            t[3] = SBOX[tmp];
        } else if (i % 8 == 4) {
            unsigned k;
            for (k = 0; k < 4; k++) {
                t[k] = SBOX[t[k]];
            }
        }
        for (unsigned k = 0; k < 4; k++) {
            rk[i * 4 + k] = (uint8_t)(rk[(i - 8) * 4 + k] ^ t[k]);
        }
    }
}

static void aes256_encrypt_block(const uint8_t rk[240], const uint8_t in[16],
                                 uint8_t out[16])
{
    uint8_t s[16];
    unsigned round, i;

    for (i = 0; i < 16; i++) {
        s[i] = (uint8_t)(in[i] ^ rk[i]);
    }
    for (round = 1; round <= 14; round++) {
        uint8_t t[16];
        /* SubBytes + ShiftRows */
        for (i = 0; i < 16; i++) {
            unsigned row = i % 4, col = i / 4;
            unsigned src = ((col + row) % 4) * 4 + row;
            t[i] = SBOX[s[src]];
        }
        /* MixColumns sauf dernier tour */
        if (round < 14) {
            for (i = 0; i < 4; i++) {
                uint8_t *c = t + i * 4;
                uint8_t a0 = c[0], a1 = c[1], a2 = c[2], a3 = c[3];
                c[0] = (uint8_t)(gmul(a0, 2) ^ gmul(a1, 3) ^ a2 ^ a3);
                c[1] = (uint8_t)(a0 ^ gmul(a1, 2) ^ gmul(a2, 3) ^ a3);
                c[2] = (uint8_t)(a0 ^ a1 ^ gmul(a2, 2) ^ gmul(a3, 3));
                c[3] = (uint8_t)(gmul(a0, 3) ^ a1 ^ a2 ^ gmul(a3, 2));
            }
        }
        for (i = 0; i < 16; i++) {
            s[i] = (uint8_t)(t[i] ^ rk[round * 16 + i]);
        }
    }
    memcpy(out, s, 16);
}

/* --- GCM --- */

static void gcm_inc32(uint8_t b[16])
{
    unsigned i;
    for (i = 15; i >= 12; i--) {
        if (++b[i] != 0) {
            break;
        }
        if (i == 12) {
            break;
        }
    }
}

/* multiplication dans GF(2^128), représentation bit-reflected (GCM) */
static void gcm_mul(const uint8_t x[16], const uint8_t y[16], uint8_t out[16])
{
    uint8_t z[16] = { 0 };
    uint8_t v[16];
    unsigned i, k, j;

    memcpy(v, y, 16);
    for (i = 0; i < 16; i++) {
        for (k = 0; k < 8; k++) {
            if ((x[i] & (0x80u >> k)) != 0) {
                for (j = 0; j < 16; j++) {
                    z[j] ^= v[j];
                }
            }
            /* v = v * x (décalage à droite de v) */
            {
                uint8_t lsb = (uint8_t)(v[15] & 1u);
                for (j = 15; j > 0; j--) {
                    v[j] = (uint8_t)((v[j] >> 1) | (v[j - 1] << 7));
                }
                v[0] >>= 1;
                if (lsb) {
                    v[0] ^= 0xe1u;
                }
            }
        }
    }
    memcpy(out, z, 16);
}

static void gcm_ghash(const uint8_t h[16], const uint8_t *data, size_t len,
                      uint8_t y[16])
{
    size_t off = 0;
    while (off < len) {
        uint8_t blk[16] = { 0 };
        size_t take = len - off;
        if (take > 16) {
            take = 16;
        }
        memcpy(blk, data + off, take);
        for (unsigned i = 0; i < 16; i++) {
            y[i] ^= blk[i];
        }
        gcm_mul(y, h, y);
        off += take;
    }
}

static void gcm_crypt(const uint8_t rk[240], const uint8_t j0[16],
                      const uint8_t *in, size_t len, uint8_t *out)
{
    uint8_t ctr[16], ks[16];
    size_t off = 0;

    memcpy(ctr, j0, 16);
    while (off < len) {
        size_t take = len - off;
        if (take > 16) {
            take = 16;
        }
        gcm_inc32(ctr);
        aes256_encrypt_block(rk, ctr, ks);
        for (size_t i = 0; i < take; i++) {
            out[off + i] = (uint8_t)(in[off + i] ^ ks[i]);
        }
        off += take;
    }
}

static void gcm_tag(const uint8_t rk[240], const uint8_t nonce[12],
                    const uint8_t *ct, size_t ctlen, uint8_t tag[16])
{
    uint8_t h[16] = { 0 }, j0[16], y[16] = { 0 }, lenb[16], s[16];
    uint8_t zero[16] = { 0 };

    aes256_encrypt_block(rk, zero, h);
    memcpy(j0, nonce, 12);
    j0[12] = 0; j0[13] = 0; j0[14] = 0; j0[15] = 1;

    gcm_ghash(h, ct, ctlen, y);
    {
        uint64_t clen = (uint64_t)ctlen * 8u;
        uint64_t alen = 0; /* pas d'AAD */
        for (unsigned i = 0; i < 8; i++) {
            lenb[i] = (uint8_t)(alen >> (56u - 8u * i));
            lenb[8 + i] = (uint8_t)(clen >> (56u - 8u * i));
        }
    }
    for (unsigned i = 0; i < 16; i++) {
        y[i] ^= lenb[i];
    }
    gcm_mul(y, h, y);
    /* tag = E(K, J0) ^ GHASH — J0 sans incrément (SP 800-38D §7.1) */
    aes256_encrypt_block(rk, j0, s);
    for (unsigned i = 0; i < 16; i++) {
        tag[i] = (uint8_t)(s[i] ^ y[i]);
    }
}

int sp_aes256gcm_encrypt(const uint8_t key[32], const uint8_t nonce[12],
                         const uint8_t *pt, size_t ptlen,
                         uint8_t *ct, uint8_t tag[16])
{
    uint8_t rk[240], j0[16];

    aes256_expand(key, rk);
    memcpy(j0, nonce, 12);
    j0[12] = 0; j0[13] = 0; j0[14] = 0; j0[15] = 1;
    gcm_crypt(rk, j0, pt, ptlen, ct);
    gcm_tag(rk, nonce, ct, ptlen, tag);
    return 0;
}

int sp_aes256gcm_decrypt(const uint8_t key[32], const uint8_t nonce[12],
                         const uint8_t *ct, size_t ctlen, const uint8_t tag[16],
                         uint8_t *pt)
{
    uint8_t rk[240], calc[16];
    unsigned i;
    uint8_t diff = 0;

    aes256_expand(key, rk);
    gcm_tag(rk, nonce, ct, ctlen, calc);
    for (i = 0; i < 16; i++) {
        diff |= (uint8_t)(calc[i] ^ tag[i]);
    }
    if (diff != 0) {
        return 1;
    }
    {
        uint8_t j0[16];
        memcpy(j0, nonce, 12);
        j0[12] = 0; j0[13] = 0; j0[14] = 0; j0[15] = 1;
        gcm_crypt(rk, j0, ct, ctlen, pt);
    }
    return 0;
}

