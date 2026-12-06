# CP-49 : graphe par Hash de listes d'adjacence (DISCOVERY.md §23.5).
g = {}
g["a"] = ["b", "c"]
g["b"] = ["c"]
g["c"] = []
puts(g["a"][0])
puts(g["a"][1])
puts(g["b"][0])
puts(g["c"].length)
puts(g.keys.length)
# parcours acteur-par-noeud via keys.each
g.keys.each { |n| puts(n) }
