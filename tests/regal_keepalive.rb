# CP-55 test : keep-alive REGAL — 3 requêtes sur UNE connexion TCP.
# Lancé contre un serveur REGAL vivant (voir tests/run_regal_ka.sh).
# tcp_read peut rendre un fragment (écriture head/body séparée côté
# serveur) : on accumule jusqu'à la fin de la réponse au lieu d'un
# unique tcp_read.
class KeepaliveReader
  def initialize(c)
    @c = c
  end

  def read_response
    buf = ""
    i = 0
    while i < 100
      if str_index_of(buf, "HTTP/1.1 200 OK") >= 0 && str_index_of(buf, "hello from REGAL (NINA-78 actor)\n") >= 0
        return buf
      end
      chunk = tcp_read(@c, 65536)
      if chunk == ""
        return buf
      end
      buf += chunk
      i += 1
    end
    return buf
  end

  def read_to_eof
    buf = ""
    i = 0
    while i < 100
      chunk = tcp_read(@c, 65536)
      if chunk == ""
        return buf
      end
      buf += chunk
      i += 1
    end
    return buf
  end
end

c = tcp_connect("127.0.0.1", 8080)
reader = KeepaliveReader.new(c)
i = 0
while i < 3
  tcp_write(c, "GET / HTTP/1.1\r\nHost: x\r\n\r\n")
  puts(reader.read_response())
  i = i + 1
end
tcp_write(c, "GET / HTTP/1.1\r\nHost: x\r\nConnection: close\r\n\r\n")
puts(reader.read_to_eof())
tcp_close(c)
