# CP-10 : Array#length/#size/#push/#pop et a[i], a[i] = v
a = []
puts(a.length)
a.push(10).push(20)
puts(a.length)
puts(a[0])
puts(a[1])
puts(a[2] == nil)
puts(a[-1])
a[a.length] = 30
puts(a.length)
a[0] = 11
puts(a[0])
a[-1] = 33
puts(a[2])
puts(a.pop)
puts(a.length)
puts(a.pop)
puts(a.pop == nil)
puts(a.length)
b = [1, 2, 3]
puts(b.size + b[1])
d = []
puts(d.push(7, 8, 9).length)
puts(d[1])
puts(d.pop)
puts(d.length)
