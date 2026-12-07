# CP-50 : actor_memory_used(handle) — octets de l'arène privée de
# l'acteur (le pool partagé superviseur n'est pas compté).
class Worker
  def run
    x = actor_receive
    puts("ran")
  end
end
h = actor_spawn("Worker", "run")
u0 = actor_memory_used(h)
puts(u0 > 0)
actor_send(h, 42)
actor_drain
