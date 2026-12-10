# CP-65 : vocabulaire GQ sur le Graph natif (DISCOVERY.md §35).
g = Graph.new
a = g.add_node("Person", nil)
b = g.add_node("Person", nil)
c = g.add_node("Company", nil)
g.add_edge(a, b, "knows", 1.0)
g.add_edge(c, b, "knows", 2.0)
g.add_edge(a, c, "works_at", 1.0)
# find + count
puts(g.count)
puts(g.count("Person"))
puts(g.count("Nope"))
g.find("Person").each { |id| puts(id) }
puts(g.find("Nope").length)
# labels / edge_types
puts(g.labels.length)
g.labels.each { |l| puts(l) }
g.edge_types.each { |t| puts(t) }
# go / go_back
g.go(b, "knows").each { |id| puts(id) }
g.go_back(b, "knows").each { |id| puts(id) }
puts(g.go(a, "knows").length)
# set / node
g.set(a, "age", 34)
puts(g.node(a)["age"])
# link (alias add_edge)
g.link(b, "knows", c)
puts(g.go(b, "knows").length)
# drop : tombstone, find/count/go ne voient plus le nœud
g.drop(c)
puts(g.count)
puts(g.count("Company"))
puts(g.go(b, "knows").length)
puts(g.find("Person").length)
# persistance : save/load conserve labels, arêtes et tombstones
n = g.save("tests/golden/tmp_graph_gq.ngb")
puts(n > 0)
h = Graph.load("tests/golden/tmp_graph_gq.ngb")
puts(h.count)
puts(h.count("Person"))
h.find("Person").each { |id| puts(id) }
h.go_back(b, "knows").each { |id| puts(id) }
puts(h.node(a)["age"])
