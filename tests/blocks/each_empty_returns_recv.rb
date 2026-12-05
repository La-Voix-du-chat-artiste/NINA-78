# CP-26 : each sur tableau vide + each retourne le récepteur.
e = []
r = e.each { |x| p(x) }
p(r.length)
a = [1, 2]
b = a.each { |x| p(x) }
p(b.length)
