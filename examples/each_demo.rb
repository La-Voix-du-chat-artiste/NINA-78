# each_demo.rb — CP-26 : blocs vivants et Array#each acteur-par-élément.
#
# Chaque élément de `each` est traité par un acteur spawned dédié
# (VM + arène privées, message = deep-copy de l'élément) ; la sortie
# est déterministe (ordre du tableau, scheduler coopératif par id
# croissant). Sortie attendue, verbatim : 1 / 2 / 3 / 42 / 7.
a = [1, 2, 3]
a.each { |x| p(x) }

# Un bloc est aussi une valeur de première classe, appelable
# localement et synchrone : b.call(41).
b = {|i| i + 1}
p(b.call(41))

# Bloc sans paramètre.
c = { p(7) }
c.call()
