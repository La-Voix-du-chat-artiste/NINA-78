#!/bin/sh
# tests/run_debug059.sh — repro ISS-059 : boucle spawn+send+drain.
set -u
cd "$(dirname "$0")/.."
B="./${SP_BUILD:-build}/NINA-78"
cat > tmp/debug059.rb << 'RBEOF'
class W
  def run
    m = actor_receive()
    g = Graph.open(m[1])
    g.commit(m[2], m[3], m[4])
  end
end
p = "tmp/debug059.ngb"
write_file(p + ".wal", "")
write_file(p + ".ghist", "")
g = Graph.open(p)
i = 0
while i < 10000
  id = g.add_node("Line", nil)
  g.set(id, "content", "line")
  g.commit("main", "bench", [["node", id, "Line"]])
  i = i + 1
end
puts("phase1 done")
h = g.history
d = g.diff(0, g.watermark)
puts(h.length)
g2 = Graph.open(p)
puts(g2.watermark)
i = 0
while i < 600
  w = actor_spawn("W", "run")
  actor_send(w, ["commit", p, "main", "bench", [["tick", i]]])
  actor_drain()
  i = i + 1
end
puts("done " + to_s(i))
RBEOF
"$B" tmp/debug059.rb > tmp/debug059.out 2> tmp/debug059.err
echo "exit=$?"
tail -2 tmp/debug059.out
cat tmp/debug059.err
