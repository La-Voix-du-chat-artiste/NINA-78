# CP-73 — Ruckblick push : client qui committe 2 fois en local puis pousse
# ses frames .ghist vers le serveur (127.0.0.1:8091).
p = "tests/tmp_ruck_cli.ngb"
write_file(p + ".wal", "")
write_file(p + ".ghist", "")
g = Graph.open(p)
a = g.add_node("Project", nil)
g.set(a, "name", "ruck")
g.commit("main", "nina", [["node", a, "Project"], ["set", a, "name", "ruck"]])
g.commit("main", "nina", [["set", a, "name", "ruck2"]])
frames = g.diff(0, g.watermark)
c = tcp_connect("127.0.0.1", 8091)
tcp_write(c, MasgPack.pack(frames))
r = tcp_read(c, 16)
puts(r)
puts(g.watermark)
tcp_close(c)
