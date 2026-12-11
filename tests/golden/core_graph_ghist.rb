# CP-71 : historique de révisions .ghist — commit / history / diff /
# watermark (DISCOVERY.md §38, RUCKBICK_CODING_PLAN.md).
# Reset idempotent : on tronque le WAL et le .ghist (jamais de snapshot
# écrit ici, Graph.open part d'un graphe neuf).
p = "tests/golden/tmp_ghist.ngb"
write_file(p + ".wal", "")
write_file(p + ".ghist", "")
g = Graph.open(p)
puts(g.watermark)
puts(g.history.length)
a = g.add_node("Line", nil)
g.set(a, "content", "hello")
g.commit("main", "nina", [["line", a, 0, "", "hello"]])
puts(g.watermark)
g.commit("main", "nina", [["line", a, 0, "hello", "world"]])
puts(g.history.length)
g.history.each { |gen| puts(gen) }
d = g.diff(0, 2)
puts(d.length)
puts(d[0][0])
puts(d[0][1])
puts(d[1][1])
puts(d[0][2])
puts(d[0][3])
# reopen : l'historique survit, le checkpoint ne tronque PAS le .ghist
h = Graph.open(p)
puts(h.watermark)
puts(h.history.length)
h.checkpoint
k = Graph.open(p)
puts(k.watermark)
puts(k.history.length)
puts(k.diff(1, 2).length)
