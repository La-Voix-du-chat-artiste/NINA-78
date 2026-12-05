# CP-15 : acteur simple — reçoit un message, l'affiche.
class Worker
  def run
    msg = actor_receive()
    puts(msg)
  end
end

w = actor_spawn("Worker", "run")
actor_send(w, "hello")
