# CRYPTO_CODING_PLAN — builtins crypto C vendored (CP-76)

Design source : `DISCOVERY.md` §44. Scope **teacher** : builtins C uniquement
(SHA-256, HMAC, PBKDF2, AES-256-GCM, CSPRNG) + tests golden + docs.
L'intégration NINAPS (`mailbox add` → `password_hash`, `cmd_login` →
`verify_password`, creds upstream chiffrées, `rekey`, rate limiting) est
**student** — voir §6.

## 1. Nouveaux fichiers C

- `src/crypto/sha256.c` / `.h` — SHA-256 vendored (domaine public,
  vecteurs RFC 6234). API : `void sha256(const uint8_t *data, size_t len, uint8_t out[32])`
  + variante streaming (init/update/final) pour PBKDF2.
- `src/crypto/hmac.c` — HMAC-SHA256 (RFC 2104) au-dessus de sha256.
- `src/crypto/pbkdf2.c` — PBKDF2-HMAC-SHA256 (RFC 8018 §5.2).
- `src/crypto/aes256gcm.c` / `.h` — AES-256 + GHASH + GCM vendored
  (tableaux T ou bitslice, pas de lib externe). API :
  `int aes256gcm_encrypt(const uint8_t key[32], const uint8_t nonce[12], const uint8_t *pt, size_t ptlen, uint8_t *ct, uint8_t tag[16])` ;
  `int aes256gcm_decrypt(...)` (retour ≠ 0 si tag invalide).
- `src/crypto/rand.c` — CSPRNG : `getrandom()` (Linux) / `arc4random_buf()`
  (macOS) / fallback `/dev/urandom`. Jamais de rand faible.
- `src/crypto/hex.c` — encode/decode hex (arena géré par l'appelant).

Règles : zéro malloc hors arena (`sp_arena_alloc`), zéro dépendance externe,
pas de crypto maison « optimisée » — implémentations textbook auditables.

## 2. Builtins exposés (builtins.c, table unique, style CP-08/CP-10)

| builtin | signature | contrat C |
|---|---|---|
| `sha256_hex(s)` | String → String(64 hex) | SP_ERR_ARGUMENT si non-String |
| `pbkdf2_sha256_hex(pwd, salt, iter, dklen)` | → String hex | `1 <= iter <= 10_000_000`, `1 <= dklen <= 64` |
| `hash_password(pwd)` | → `"pbkdf2$<iter>$<salt16_hex>$<dk_hex>"` | salt via CSPRNG, iter défaut 600 000 |
| `verify_password(pwd, stored)` | → bool | parse forme, recompute, compare constant-time |
| `aes256gcm_encrypt(key_hex, pt)` | → `"v1:<nonce12_hex>:<ct+tag_hex>"` | key = 64 hex (32 octets) |
| `aes256gcm_decrypt(key_hex, blob)` | → String ou nil | tag vérifié, nil si invalide |
| `random_bytes_hex(n)` | → String(2n hex) | `1 <= n <= 1024` |

- Enregistrement dans la table de builtins + `is_builtin_name` (resolver),
  comme `args`/`list_dir` (CP-75).
- Toutes les sorties String allouées dans l'arena VM (`sp_arena_alloc`).

## 3. Tests (teacher)

- `tests/golden/crypto_*.rb` + `.expect` :
  - SHA-256 : vecteurs RFC 6234 (`""`, `"abc"`, 448 bits, 896 bits).
  - HMAC-SHA256 : vecteurs RFC 4231 (cases 1–7).
  - PBKDF2-HMAC-SHA256 : vecteurs RFC 7914 §11 (SHA-256).
  - AES-256-GCM : vecteurs NIST GCM (ex. test case 16/17) + round-trip.
  - `hash_password`/`verify_password` : OK, mauvais mot de passe → false,
    stored malformé → false.
  - `random_bytes_hex(16)` → longueur 32, deux appels différents.
- `tests/run_crypto.sh` : lance les golden ci-dessus.
- `make test`, `make check-alloc` (aucun malloc hors arena dans src/crypto).

## 4. Docs (teacher)

- `docs/limitations.md` : item « mots de passe NINAPS en clair » levé ;
  note « hash synchrone ~2,1 s à 600k itérations → appeler via acteur
  one-shot côté NINAPS (pin PRD §12) ».
- `DISCOVERY.md` §44 reste la source ; DEVLOG entrée CP-76.

## 5. Hors scope (teacher)

- Pas de `verify_password_async` (fork C) — planifié après si le benchmark
  NINAPS montre le besoin.
- Pas de TLS, pas de bcrypt, pas de Argon2.

## 6. Contrat student (intégration NINAPS, hors ce plan)

1. `ninaps.nina mailbox add` : stocker `hash_password(password)` (champ
   `password_hash`), jamais le clair.
2. `ImapSession#cmd_login` : `verify_password(pass, mailbox["password_hash"])`
   dans un acteur one-shot `AuthWorker`; rate limit 5 échecs/60 s par source
   **avant** le hash.
3. Creds upstream : `aes256gcm_encrypt(key, pwd)` avec clé de
   `NIMAPS_SECRET_KEY` ; `mailbox rekey` ; `doctor` vérifie clé + perms 0600.
4. Tests : `tests/run_ninaps_auth.sh` (bon/mauvais mot de passe, lockout).
