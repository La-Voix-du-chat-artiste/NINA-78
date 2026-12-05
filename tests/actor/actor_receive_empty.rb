# CP-15 : acteur bloqué sur `actor_receive` avec une mailbox vide —
# le run échoue avec SP_ERR_LIMIT (16).
class Waiter
  def run
    m = actor_receive()
    puts(m)
  end
end

w = actor_spawn("Waiter", "run")
