# CP-49 : Hash — littéral, accès, insertion, ordre d'insertion.
h = {"a" => 1, "b" => 2.5}
puts(h["a"])
puts(h["b"])
puts(h["zzz"] == nil)
h["c"] = 3
puts(h.length)
puts(h.size)
puts(h.has_key("c"))
puts(h.has_key("x"))
ks = h.keys
puts(ks.length)
puts(ks[0])
puts(ks[2])
vs = h.values
puts(vs[0])
puts(vs[1])
puts(vs[2])
h["a"] = 99
puts(h["a"])
puts(h.length)
empty = {}
puts(empty.length)
puts(empty["nope"] == nil)
