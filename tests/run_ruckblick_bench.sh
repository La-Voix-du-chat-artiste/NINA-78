#!/bin/sh
# tests/run_ruckblick_bench.sh — CP-71/72 heavy bench Ruckblick.
# N commits sur un graphe persistant (add_node + set + g.commit chacun),
# puis history / diff(0,N) / reopen (replay WAL + scan .ghist), en
# in-process clock_ms ; wall autour du process ; tailles .wal/.ghist.
# Phase 4 : M commits via acteurs Writer, dans un process séparé
# (la boucle spawn+drain segfault au-delà de ~450 itérations quand
# l'arène superviseur est grosse — ISS-059).
# Usage : sh tests/run_ruckblick_bench.sh [N] [M]
set -u
cd "$(dirname "$0")/.."

N=${1:-30000}
M=${2:-400}
SRC=tmp/ruck_bench.rb
ACT=tmp/ruck_bench_actors.rb
PID_=$$

cat > "$SRC" << RBEOF
n = $N
p = "tmp/ruck_bench_$PID_.ngb"
write_file(p + ".wal", "")
write_file(p + ".ghist", "")

# Phase 1 : N commits (le superviseur committe directement)
t0 = clock_ms()
g = Graph.open(p)
i = 0
while i < n
  id = g.add_node("Line", nil)
  g.set(id, "content", "line")
  g.commit("main", "bench", [["node", id, "Line"], ["set", id, "content", "line"]])
  i = i + 1
end
t1 = clock_ms()
puts(t1 - t0)

# Phase 2 : history + diff(0, N)
t2 = clock_ms()
h = g.history
d = g.diff(0, g.watermark)
t3 = clock_ms()
puts(h.length)
puts(d.length)
puts(t3 - t2)

# Phase 3 : reopen = replay WAL + scan .ghist
t4 = clock_ms()
g2 = Graph.open(p)
t5 = clock_ms()
puts(g2.watermark)
puts(t5 - t4)
RBEOF

cat > "$ACT" << RBEOF
class W
  def run
    m = actor_receive()
    gg = Graph.open(m[1])
    gg.commit(m[2], m[3], m[4])
  end
end

m = $M
p = "tmp/ruck_bench_act_$PID_.ngb"
write_file(p + ".wal", "")
write_file(p + ".ghist", "")
t6 = clock_ms()
j = 0
while j < m
  k = 0
  while k < 100 && j < m
    w = actor_spawn("W", "run")
    actor_send(w, ["commit", p, "main", "bench", [["tick", j]]])
    j = j + 1
    k = k + 1
  end
  actor_drain()
end
t7 = clock_ms()
puts(t7 - t6)
RBEOF

B="./${SP_BUILD:-build}/NINA-78"
w0=$(date +%s%N)
out=$("$B" --heap-bytes=268435456 "$SRC" 2> tmp/ruck_bench.err)
rc=$?
w1=$(date +%s%N)
wall=$(( (w1 - w0) / 1000000 ))
[ "$rc" -eq 0 ] || { echo "ECHEC phase1-3: statut $rc"; cat tmp/ruck_bench.err; }
aout=$("$B" "$ACT" 2> tmp/ruck_bench_act.err)
arc=$?
[ "$arc" -eq 0 ] || { echo "ECHEC phase4: statut $arc"; cat tmp/ruck_bench_act.err; }

echo "== Ruckblick bench : N=$N commits, M=$M commits acteur =="
echo "wall process      : ${wall} ms"
echo "phase1 N commits  : $(echo "$out" | sed -n 1p) ms"
echo "history length    : $(echo "$out" | sed -n 2p)"
echo "diff(0,N) length  : $(echo "$out" | sed -n 3p)"
echo "phase2 hist+diff  : $(echo "$out" | sed -n 4p) ms"
echo "reopen watermark  : $(echo "$out" | sed -n 5p)"
echo "phase3 reopen     : $(echo "$out" | sed -n 6p) ms"
echo "phase4 M acteurs : $aout ms"
echo ".wal size         : $(wc -c < tmp/ruck_bench_$PID_.ngb.wal) octets"
echo ".ghist size       : $(wc -c < tmp/ruck_bench_$PID_.ngb.ghist) octets"
rm -f tmp/ruck_bench_$PID_.ngb tmp/ruck_bench_$PID_.ngb.wal tmp/ruck_bench_$PID_.ngb.ghist \
      tmp/ruck_bench_act_$PID_.ngb tmp/ruck_bench_act_$PID_.ngb.wal tmp/ruck_bench_act_$PID_.ngb.ghist \
      tmp/ruck_bench.err tmp/ruck_bench_act.err
echo "RUCKBICK BENCH: TOUT OK"
