# CP-76 : AES-256-GCM — round-trip + vecteur NIST (test case 16, AES-256)
key = "0000000000000000000000000000000000000000000000000000000000000000"
# round-trip avec nonce aléatoire
blob = aes256gcm_encrypt(key, "hello ninaps")
puts(aes256gcm_decrypt(key, blob))
# vecteur NIST : cle=0, nonce=0, PT=0^16 -> CT=530f8afb..., tag=cea7403d...
nonce0 = "000000000000000000000000"
ct16 = "cea7403d4d606b6e074ec5d3baf39d18"
tag16 = "d0d1c8a799996bf0265b98b5d48ab919"
pt = aes256gcm_decrypt(key, "v1:" + nonce0 + ":" + ct16 + tag16)
puts(pt != nil)
puts(pt.length)
puts(pt == "\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0")
# tag altéré -> nil
puts(aes256gcm_decrypt(key, "v1:" + nonce0 + ":" + ct16 + "cea7403d4d606b6e074ec5d3baf39d19") == nil)
