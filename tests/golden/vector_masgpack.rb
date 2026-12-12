# CP-78 : Vector sérialise en MasgPack (ext 0x02) et round-trip via Property
v = Vector.new(3)
v[0] = 1.5
v[1] = 2
v[2] = 3.25
p = Property.new("tmp/vec_prop.bin")
p["v"] = v
p.save
q = Property.new("tmp/vec_prop.bin")
w = q["v"]
puts(w.size)
puts(w[0])
puts(w[1])
puts(w[2])
puts(w.dot(w))
