# webserver_real.rb — serveur HTTP réel sur :8080, bâti sur les
# acteurs (CP-30, docs/grammar.md §10).
#
# Boucle principale : tcp_accept() bloquant, puis UN acteur
# « ConnHandler » spawned par connexion, qui reçoit le descripteur
# dans sa mailbox (deep-copy d'un entier = la « requête »), lit la
# requête HTTP, écrit la réponse, ferme. actor_drain() exécute le
# handler immédiatement (scheduler coopératif, toujours un seul
# thread OS).
#
# Test :   ./build/NINA-78 examples/webserver_real.rb &
#          curl -s http://127.0.0.1:8080/anything
#          kill %1
# Réponse : HTTP/1.1 200 OK ... hello from NINA-78 actor

class ConnHandler
  def handle
    fd = actor_receive()
    req = tcp_read(fd, 4096)
    body = "hello from NINA-78 actor"
    resp = "HTTP/1.1 200 OK\r\nContent-Length: " + to_s(body.length) + "\r\nConnection: close\r\n\r\n" + body
    tcp_write(fd, resp)
    tcp_close(fd)
  end
end

l = tcp_listen(8080)
while true
  c = tcp_accept(l)
  h = actor_spawn("ConnHandler", "handle")
  actor_send(h, c)
  actor_drain()
end
