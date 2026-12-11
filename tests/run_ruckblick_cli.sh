#!/bin/sh
# tests/run_ruckblick_cli.sh — CP-75 : CLI ruckblick de bout en bout.
# add d'un dossier fixture -> commit (set) -> history -> rm -> get/pull.
set -u
cd "$(dirname "$0")/.."
B="../../${SP_BUILD:-build}/NINA-78"
rm -rf tmp/ruckcli && mkdir -p tmp/ruckcli/fixture
echo "hello" > tmp/ruckcli/fixture/a.txt
echo "world" > tmp/ruckcli/fixture/b.txt
cd tmp/ruckcli

fail=0
check() {
  desc="$1"; expected="$2"; got="$3"
  if [ "$got" = "$expected" ]; then
    echo "OK   $desc"
  else
    echo "FAIL $desc : attendu '$expected' obtenu '$got'"
    fail=1
  fi
}

# add dossier + commit via set (push sans serveur : on teste commit seul
# via un mini serveur CP-73)
out=$("$B" ../../examples/ruckblick.nina add fixture 2>&1)
check "add folder" "staged 1" "$out"

# serveur push/pull en arrière-plan (réutilise le serveur CP-73 adapté)
cat > srv.rb << 'EOF'
p = "srv.repo"
write_file(p + ".wal", "")
write_file(p + ".ghist", "")
l = tcp_listen(8091)
c = tcp_accept(l)
data = tcp_read(c, 65536)
frames = MasgPack.unpack(data)
g = Graph.open(p)
i = 0
while i < frames.length
  f = frames[i]
  g.commit(f[2], f[3], f[4])
  i = i + 1
end
puts(g.watermark)
tcp_write(c, "ok")
tcp_close(c)
tcp_close(l)
EOF
"$B" srv.rb > srv.out 2>&1 &
SRV=$!
sleep 0.5

out=$("$B" ../../examples/ruckblick.nina set 2>&1)
check "set (commit+push)" "pushed 1 -> ok" "$out"
wait $SRV
check "serveur watermark" "1" "$(cat srv.out)"

# history via un mini script
cat > hist.rb << 'EOF'
g = Graph.open("ruckblick.repo")
h = g.history
puts(h.length)
puts(g.watermark)
EOF
out=$("$B" hist.rb 2>&1)
check "history" "1
1" "$out"

# rm d'un fichier
out=$("$B" ../../examples/ruckblick.nina rm fixture/a.txt 2>&1)
check "rm file" "removed 1" "$out"

# interactive : un seul fichier restant, on répond y
out=$(printf 'y\n' | "$B" ../../examples/ruckblick.nina interactive 2>&1)
case "$out" in
  *"stage fixture/b.txt ? (y/n)"*) echo "OK   interactive prompt" ;;
  *) echo "FAIL interactive : $out"; fail=1 ;;
esac

cd ../..
rm -rf tmp/ruckcli
[ "$fail" -eq 0 ] && echo "RUCKBICK CLI CP-75 : TOUT OK" || exit 1
