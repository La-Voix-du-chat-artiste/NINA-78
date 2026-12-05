t = []
i = 0
while i < 100
  t.push(i * i)
  i += 1
end
puts(t.length)
puts(t[99])
puts(t[-1])
puts(t[100] == nil)
