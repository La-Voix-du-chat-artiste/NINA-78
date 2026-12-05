# Démo feature Actor (CP-21) : chaîne de montage à 3 acteurs.
# Chaque acteur a sa VM/arène privée ; les messages sont copiés en
# profondeur d'une arène à l'autre (jamais de mémoire partagée).
class Dough
  def run
    v = actor_receive()
    out = actor_receive()
    actor_send(out, v)
  end
end

class Sauce
  def run
    out = actor_receive()
    v = actor_receive()
    actor_send(out, v + "+sauce")
  end
end

class Oven
  def run
    v = actor_receive()
    puts(v + "+baked")
  end
end

d = actor_spawn("Dough", "run")
s = actor_spawn("Sauce", "run")
o = actor_spawn("Oven", "run")
actor_send(d, "pizza")
actor_send(d, s)
actor_send(s, o)
