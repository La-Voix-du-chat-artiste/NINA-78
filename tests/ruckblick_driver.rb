# CP-72 — driver Ruckblick : chargé après `require "lib/ruckblick.nina"`
# par tests/run_ruckblick.sh. Un acteur par commit (run() = une exécution
# par message) ; chaque acteur ouvre le graphe depuis le path du message.

# Reset idempotent du repo de test (WAL + .ghist tronqués).
p = "tests/tmp_ruck.ngb"
write_file(p + ".wal", "")
write_file(p + ".ghist", "")

# commit 1 : Project + name + auto-lien
w = actor_spawn("Writer", "run")
actor_send(w, ["commit", p, "main", "nina", [["add", "Project"], ["set", 0, "name", "ruck"], ["link", 0, "HAS_FILE", 0]]])
# commit 2 : une Line
w2 = actor_spawn("Writer", "run")
actor_send(w2, ["commit", p, "main", "nina", [["add", "Line"]]])
# Follower : history, diff, watermark
f = actor_spawn("Follower", "run")
actor_send(f, ["history", p])
f2 = actor_spawn("Follower", "run")
actor_send(f2, ["diff", p, 0, 2])
f3 = actor_spawn("Follower", "run")
actor_send(f3, ["watermark", p])
