# CP-57 phase 2 : métriques GC de l'arène jeune (handle 1 = premier
# spawn) — actor_gc_cycles / actor_gc_freed_bytes.
class W
  def run
    m = actor_receive
    puts(actor_gc_cycles(1) >= 0)
    puts(actor_gc_freed_bytes(1) >= 0)
  end
end
h = actor_spawn("W", "run")
actor_send(h, "hello")
actor_drain
