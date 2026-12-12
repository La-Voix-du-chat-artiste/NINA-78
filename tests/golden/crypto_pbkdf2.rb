# CP-76 : pbkdf2_sha256_hex — vecteurs RFC 7914 §11 (HMAC-SHA256)
puts(pbkdf2_sha256_hex("password", "salt", 1, 32))
puts(pbkdf2_sha256_hex("password", "salt", 2, 32))
puts(pbkdf2_sha256_hex("password", "salt", 4096, 40))
