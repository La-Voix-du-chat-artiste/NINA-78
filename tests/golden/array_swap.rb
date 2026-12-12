# CP-77 : Array#swap_with — échange O(1) des buffers, tailles quelconques
a = [1, 2, 3]
b = [9]
a.swap_with(b)
puts(a.length)
puts(a[0])
puts(b.length)
puts(b[0])
puts(b[1])
puts(b[2])
c = []
d = [7, 8]
c.swap_with(d)
puts(c.length)
puts(c[1])
puts(d.length)
