# CP-53 PoC — --io=reactor : deux acteurs lecteurs servis en même temps
# depuis UN seul thread (poll() dans le scheduler). Acteurs-bloc (each)
# : un seul appel IO bloquant par bloc, donc le re-jeu du message après
# un yield est sans effet de bord. Le script passe aussi en mode
# --io=blocking (défaut) car le client écrit avant le drain.
l1 = tcp_listen(18081)
l2 = tcp_listen(18082)
c1 = tcp_connect("127.0.0.1", 18081)
c2 = tcp_connect("127.0.0.1", 18082)
s1 = tcp_accept(l1)
s2 = tcp_accept(l2)

tcp_write(c1, "ping1")
tcp_write(c2, "ping2")

[s1].each { |fd|
  r = tcp_read(fd, 4096)
  puts("got:" + r)
  tcp_close(fd)
}

[s2].each { |fd|
  r = tcp_read(fd, 4096)
  puts("got:" + r)
  tcp_close(fd)
}

actor_drain()
tcp_close(c1)
tcp_close(c2)
