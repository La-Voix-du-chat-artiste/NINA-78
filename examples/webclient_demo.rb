# webclient_demo.rb — client HTTP minimal en NINA-78 (CP-30).
# Usage : ./build/NINA-78 examples/webclient_demo.rb [port] [path]
# (le serveur examples/webserver_real.rb doit tourner sur :8080)
port = 8080
path = "/"
c = tcp_connect("127.0.0.1", port)
tcp_write(c, "GET " + path + " HTTP/1.1\r\nHost: localhost\r\nConnection: close\r\n\r\n")
resp = tcp_read(c, 65536)
puts(resp)
tcp_close(c)
