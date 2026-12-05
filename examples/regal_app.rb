# regal_app.rb — application REGAL de démonstration (CP-31).
# NINA-78 n'a pas de `require` : lancer via tests/run_regal.sh, qui
# concatène examples/regal.rb + ce fichier.
#
# Contrat REGAL : call(env) -> [status, headers, body].

class HelloApp < RegalApp
  def call(env)
    if env.path == "/"
      return self.ok("hello from REGAL (NINA-78 actor)\n")
    end
    if env.path == "/echo"
      return self.ok("method=" + env.method + " query=" + env.query + "\n")
    end
    return [404, [["Content-Type", "text/plain"]], ["not found: " + env.path + "\n"]]
  end

  def ok(text)
    return [200, [["Content-Type", "text/plain"]], [text]]
  end
end

server = RegalServer.new("HelloApp", 8080)
server.serve
