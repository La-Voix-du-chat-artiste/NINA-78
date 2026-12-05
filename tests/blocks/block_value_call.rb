# CP-25 : littéral de bloc = valeur de première classe, appel local.
b = {|i| i + 1}
p(b.call(41))
c = { p(7) }
c.call()
