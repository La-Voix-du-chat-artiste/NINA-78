# CP-55 test : keep-alive REGAL — 3 requêtes sur UNE connexion TCP.
# Lancé contre un serveur REGAL vivant (voir tests/run_regal_ka.sh).
c = tcp_connect("127.0.0.1", 8080)
i = 0
while i < 3
  tcp_write(c, "GET / HTTP/1.1\r\nHost: x\r\n\r\n")
  r = tcp_read(c, 65536)
  puts(r)
  i = i + 1
end
tcp_write(c, "GET / HTTP/1.1\r\nHost: x\r\nConnection: close\r\n\r\n")
r = tcp_read(c, 65536)
puts(r)
tcp_close(c)
