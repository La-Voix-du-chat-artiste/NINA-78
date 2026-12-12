/* aes256gcm.h — AES-256-GCM vendored (NIST SP 800-38D), nonce 96 bits.
 * Aucune allocation. GCM n'utilise que le chiffrement direct du bloc. */
#ifndef SP_CRYPTO_AES256GCM_H
#define SP_CRYPTO_AES256GCM_H

#include <stddef.h>
#include <stdint.h>

/* ct reçoit ptlen octets, tag les 16 octets d'authentification.
 * Retour 0 = OK. */
int sp_aes256gcm_encrypt(const uint8_t key[32], const uint8_t nonce[12],
                         const uint8_t *pt, size_t ptlen,
                         uint8_t *ct, uint8_t tag[16]);

/* Retour 0 = tag valide (pt rempli), 1 = tag invalide (contenu non fiable). */
int sp_aes256gcm_decrypt(const uint8_t key[32], const uint8_t nonce[12],
                         const uint8_t *ct, size_t ctlen, const uint8_t tag[16],
                         uint8_t *pt);

#endif
