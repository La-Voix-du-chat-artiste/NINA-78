# CP-57 phase 2 : les messages conteneurs de Array#each passent par
# l'arène JEUNE de l'acteur (recyclée au tour scheduler) — le résultat
# est identique et l'isolation conteneur est préservée.
a = ["x", "y", "z"]
a.each { |s| puts(s) }
b = [[1]]
b.each { |x| x.push(99) }
puts(b[0].length)
