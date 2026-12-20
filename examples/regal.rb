# regal.rb — REGAL, le mini-framework web "Rack-like" de NINA-78
# (CP-31, docs/regal_spec.md). Inspiré de la SPEC Rack
# (https://rack.github.io/rack/main/SPEC_rdoc.html) mais adapté à la
# grammaire NINA-78 : pas de Hash (l'env est un objet Request, les
# headers une Array de paires [nom, valeur]), pas de `def self`, et
# les objets ne passent pas entre acteurs (deep-copy uniquement) :
# l'application EST l'acteur, via la classe de base RegalApp.
#
# Contrat d'application REGAL : une classe < RegalApp qui implémente
#   call(env) -> [status, headers, body]
#     status  : entier (200, 404, ...)
#     headers : Array de paires ["Nom", "valeur"]
#     body    : Array de String (répond à `each`, comme Rack)
#
# Le serveur spawne UN acteur (l'app elle-même) par connexion TCP.

class Request
  # env façon Rack : request_method, path_info, query_string, ...
  def initialize(method, path, query, version, headers, raw, fd)
    @method = method
    @path = path
    @query = query
    @version = version
    @headers = headers
    @raw = raw
    @fd = fd
  end

  def method
    @method
  end

  def path
    @path
  end

  def query
    @query
  end

  def version
    @version
  end

  def raw
    @raw
  end

  def input
    @fd
  end

  # Recherche linéaire d'un header (pas de Hash en NINA-78).
  # La valeur est la partie après le premier ':' (limitation REGAL :
  # un ':' dans la valeur tronque, LIM-042).
  def header(name)
    i = 0
    while i < @headers.length
      pair = @headers[i]
      if to_upper(pair[0]) == to_upper(name)
        return pair[1]
      end
      i = i + 1
    end
    return nil
  end
end

class RegalApp
  # Un acteur par connexion : la classe app est spawnée avec le
  # descripteur dans sa mailbox. handle lit la requête, construit
  # l'env, appelle call(env), sérialise le triplet.
  # CP-55 : keep-alive HTTP/1.1 — la connexion reste ouverte tant que
  # le client n'envoie pas `Connection: close` (plafond 100 requêtes
  # par connexion, comme puma `max_keep_alive`).
  def handle
    fd = actor_receive()
    n = 0
    while n < 100
      raw = tcp_read(fd, 65536)
      if raw.length == 0
        tcp_close(fd)
        return nil
      end
      req = self.parse_request(raw, fd)
      do_close = req.header("Connection") == " close" || req.version != "HTTP/1.1"
      triple = self.call(req)
      self.write_response(fd, triple[0], triple[1], triple[2], do_close)
      n = n + 1
      if do_close
        tcp_close(fd)
        return nil
      end
    end
    tcp_close(fd)
  end

  # Parse la requête HTTP brute en objet Request.
  def parse_request(raw, fd)
    lines = raw.split("\r\n")
    parts = lines[0].split(" ")
    method = parts[0]
    pq = parts[1].split("?")
    path = pq[0]
    query = ""
    if pq.length > 1
      query = pq[1]
    end
    version = ""
    if parts.length > 2
      version = parts[2]
    end
    headers = []
    i = 1
    while i < lines.length
      line = lines[i]
      if line.length > 0
        kv = line.split(":")
        value = ""
        if kv.length > 1
          value = kv[1]
        end
        headers.push([kv[0], value])
      end
      i = i + 1
    end
    return Request.new(method, path, query, version, headers, raw, fd)
  end

  # Sérialise [status, headers, body] en réponse HTTP/1.1.
  # CP-55 : `Connection: keep-alive` sauf si `close` demandé.
  def write_response(fd, status, headers, body, close)
    head = "HTTP/1.1 " + to_s(status) + " " + self.reason(status) + "\r\n"
    length = 0
    i = 0
    while i < body.length
      length = length + body[i].length
      i = i + 1
    end
    head = head + "Content-Length: " + to_s(length) + "\r\n"
    if close
      head = head + "Connection: close\r\n"
    else
      head = head + "Connection: keep-alive\r\n"
    end
    i = 0
    while i < headers.length
      pair = headers[i]
      head = head + pair[0] + ": " + pair[1] + "\r\n"
      i = i + 1
    end
    tcp_write(fd, head + "\r\n")
    i = 0
    while i < body.length
      tcp_write(fd, body[i])
      i = i + 1
    end
  end

  # CP-58 (MVC « à la Camping », DISCOVERY.md §27) : table de routes =
  # Array de triplets [method, path, action] (pas de Hash, pas de
  # métaprogrammation en NINA-78).
  def route(method, path, action)
    if @routes == nil
      @routes = []
    end
    @routes.push([method, path, action])
  end

  # CP-58 : dispatch linéaire -> nom d'action (String) ou nil.
  # Pas de dispatch dynamique (pas de `send`) : l'app surcharge
  # call(env) et fait le if/elsif sur le nom d'action retourné.
  def dispatch(env)
    if @routes == nil
      return nil
    end
    i = 0
    while i < @routes.length
      r = @routes[i]
      if r[0] == env.method && r[1] == env.path
        return r[2]
      end
      i = i + 1
    end
    return nil
  end

  # CP-58 : vue 404 par défaut (échappement HTML via html_escape).
  def view_404(env)
    return "<h1>404</h1><p>" + env.path.html_escape + "</p>"
  end

  # CP-58 : call par défaut = 404. L'app MVC surcharge call(env),
  # appelle dispatch(env) et aiguille sur le nom d'action.
  def call(env)
    return [404, [["Content-Type", "text/html"]], [self.view_404(env)]]
  end

  def reason(status)
    if status == 200
      return "OK"
    end
    if status == 404
      return "Not Found"
    end
    if status == 500
      return "Internal Server Error"
    end
    return "Status"
  end
end

class RegalServer
  # app_class : nom de la classe application (< RegalApp) ;
  # port : 1..65535.
  def initialize(app_class, port)
    @app_class = app_class
    @port = port
  end

  def serve
    l = tcp_listen(@port)
    # CP-46 : accept non bloquant + drain à chaque tour -> les acteurs
    # de connexion s'entrelacent au lieu de se serialiser.
    while true
      pret = tcp_poll(l, 1)
      if pret == true
        c = tcp_accept(l)
        h = actor_spawn(@app_class, "handle")
        actor_send(h, c)
      end
      actor_drain()
    end
  end
end
