# CP-13 : NUL embarqué via échappement ; longueur en OCTETS et égalité
# doivent préserver l'octet 0 (aucun strlen implicite).
s = "a\0b"
puts(s.length)
puts(s == "a\0b")
puts(s == "a")
puts("x\0y".length)
puts(("a\0b" + "c").length)
