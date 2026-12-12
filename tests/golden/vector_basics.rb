# CP-78 : Vector — new/size/index/add/sub/scale/dot/sum/map_square/fill
v = Vector.new(4)
puts(v.size)
puts(v[0])
v[0] = 1
v[1] = 2.5
v[2] = 3
v[3] = 4
puts(v[0])
puts(v[1])
puts(v[9] == nil)
puts(v[-1])
w = Vector.new(4)
w.fill(2)
puts(w[2])
v.add(w)
puts(v[0])
puts(v[3])
v.sub(w)
puts(v[1])
v.scale(2)
puts(v[2])
puts(v.sum)
u = Vector.new(3)
u[0] = 1
u[1] = 2
u[2] = 3
puts(u.dot(u))
u.map_square
puts(u[2])
puts(to_s(Vector.new(7)))
