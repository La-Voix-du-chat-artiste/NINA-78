# CP-15 : crash isolé — l'acteur `crasher` divise par zéro ; l'acteur
# `good` continue et s'affiche ; le run termine avec le code du crash
# (12, SP_ERR_DIVIDE_BY_ZERO) notifié au superviseur.
class Crasher
  def run
    x = 1 / 0
  end
end

class Good
  def run
    msg = actor_receive()
    puts(msg)
  end
end

c = actor_spawn("Crasher", "run")
g = actor_spawn("Good", "run")
actor_send(g, "still alive")
