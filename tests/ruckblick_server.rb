# CP-73 — Ruckblick push : serveur qui reçoit des frames .ghist et les
# re-committe dans sa base locale (générations renumérotées localement).
# Lancé en arrière-plan par tests/run_ruckblick_pushpull.sh.
p = "tests/tmp_ruck_srv.ngb"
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
