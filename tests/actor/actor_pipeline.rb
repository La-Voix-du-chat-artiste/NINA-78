# CP-15 : chaîne de montage (DAG) à 2 acteurs — le doubleur passe le
# résultat à l'imprimeur via la mailbox de celui-ci.
class Doubler
  def run
    v = actor_receive()
    out = actor_receive()
    actor_send(out, v * 2)
  end
end

class Printer
  def run
    v = actor_receive()
    puts(v)
  end
end

d = actor_spawn("Doubler", "run")
p = actor_spawn("Printer", "run")
actor_send(d, 21)
actor_send(d, p)
