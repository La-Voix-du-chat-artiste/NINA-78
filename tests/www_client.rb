# CP-56 : client benchmark — sert l'ensemble { page 100 Ko + 16 images
# 500 Ko } (17 requêtes, Connection: close, read jusqu'à EOF), N
# itérations, affiche le wall total. Usage : NINA-78 tests/www_client.rb
port = 8080
iters = 20

paths = ["/"]
i = 0
while i < 16
  paths.push("/img" + to_s(i) + ".bin")
  i = i + 1
end

t0 = clock_ms()
t = 0
while t < iters
  i = 0
  while i < paths.length
    c = tcp_connect("127.0.0.1", port)
    tcp_write(c, "GET " + paths[i] + " HTTP/1.1\r\nHost: x\r\nConnection: close\r\n\r\n")
    total = 0
    r = tcp_read(c, 65536)
    while r.length > 0
      total = total + r.length
      r = tcp_read(c, 65536)
    end
    tcp_close(c)
    i = i + 1
  end
  t = t + 1
end
t1 = clock_ms()
puts("set=17 iters=" + to_s(iters) + " wall_ms=" + to_s(t1 - t0))
