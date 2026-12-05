# CP-08 : locales (nil initial), ivars du self principal, affectations
a = (b = 2)
puts(a + b)
if false
  x = 1
end
puts(x)
@balance = 100
@balance -= 30
@balance += 5
puts(@balance)
puts(@absente)
i = 0
i += 1
puts(i)
