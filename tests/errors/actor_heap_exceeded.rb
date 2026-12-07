class Big
  def run
    x = actor_receive
    a = []
    i = 0
    while i < 100000
      a.push(i)
      i += 1
    end
    puts("no crash")
  end
end
h = actor_spawn("Big", "run")
actor_send(h, 1)
actor_drain
