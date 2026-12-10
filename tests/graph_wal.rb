# CP-66 : Graph.open + WAL de deltas + checkpoint (DISCOVERY.md §36).
# Phase 1 : ouvre un graphe persistant, mutate, PAS de save explicite.
g = Graph.open("tests/tmp_wal.ngb")
a = g.add_node("Person", nil)
b = g.add_node("Person", nil)
g.add_edge(a, b, "knows", 1.0)
g.set(a, "age", 34)
g.link(b, "knows", a)
puts(g.count)
# "crash" simulé : pas de save, pas de checkpoint explicite.
# Phase 2 : rouvre — le WAL doit être rejoué.
h = Graph.open("tests/tmp_wal.ngb")
puts(h.count)
puts(h.count("Person"))
h.find("Person").each { |id| puts(id) }
puts(h.go(a, "knows").length)
puts(h.go_back(a, "knows").length)
puts(h.node(a)["age"])
# drop + reopen : tombstone rejoué aussi
h.drop(b)
i = Graph.open("tests/tmp_wal.ngb")
puts(i.count)
puts(i.go(a, "knows").length)
# checkpoint explicite : snapshot + WAL tronqué
i.checkpoint
j = Graph.open("tests/tmp_wal.ngb")
puts(j.count)
puts(j.node(a)["age"])
