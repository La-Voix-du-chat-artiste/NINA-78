# CP-15 : envoi vers un acteur terminé — `quick` consomme son message
# « start », exécute `run` et termine (DEAD) avant que `sender` ne lui
# renvoie un message.
class Quick
  def run
    x = 1
  end
end

class Sender
  def run
    h = actor_receive()
    actor_send(h, 1)
  end
end

q = actor_spawn("Quick", "run")
s = actor_spawn("Sender", "run")
actor_send(s, q)
