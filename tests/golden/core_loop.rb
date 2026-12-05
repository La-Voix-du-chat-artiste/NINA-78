# CP-08 : while, break, next
i = 0
total = 0
while i < 10
  i += 1
  if i == 3
    next
  end
  if i == 8
    break
  end
  total += i
end
puts(total)
n = 0
while n < 100
  n += 7
end
puts(n)
