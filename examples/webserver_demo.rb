# webserver_demo.rb — exemple de serveur web bâti sur les acteurs
# (feature Actor CP-15…CP-21 + blocs CP-22…CP-28, DISCOVERY.md §15/§16).
#
# Aucun socket : le « réseau » est simulé par des messages entre
# acteurs (deep-copy inter-arènes, mailboxes privées, un seul thread
# OS, scheduler coopératif déterministe).
#
# Modèle : comme un serveur qui spawn un gestionnaire par connexion,
# `Array#each` spawn UN acteur « RequestHandler » par requête HTTP
# (une chaîne "METHOD path") et lui poste la requête dans sa mailbox.
# Le handler calcule la ligne de réponse et l'imprime sur stdout
# (l'« écriture sur le socket »).
#
# NB : un acteur exécute sa méthode une fois par message déclencheur
# puis meurt ; on alimente donc chaque acteur directement (pas de
# chaînage acteur->acteur spawned pendant le run).
#
# Sortie attendue, verbatim :
#   HTTP/1.1 200 OK index
#   HTTP/1.1 200 OK about
#   HTTP/1.1 404 Not Found

class RequestHandler
  def handle
    req = actor_receive()
    if req == "GET /"
      puts("HTTP/1.1 200 OK index")
    elsif req == "GET /about"
      puts("HTTP/1.1 200 OK about")
    else
      puts("HTTP/1.1 404 Not Found")
    end
  end
end

requests = ["GET /", "GET /about", "GET /nope"]
requests.each { |req|
  h = actor_spawn("RequestHandler", "handle")
  actor_send(h, req)
}
