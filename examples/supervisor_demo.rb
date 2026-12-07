# CP-55 — clustering + supervision + hot restart (PoC, façon puma).
# Le parent fork N workers, les surveille (waitpid WNOHANG), re-fork
# tout worker mort, et fait un hot restart (SIGTERM + re-fork) après
# 3 tours. Chaque worker répond aux pings sur sa socketpair.
nworkers = 3
ntours = 5

workers = []
i = 0
while i < nworkers
  h = actor_fork()
  if h == 0
    m = actor_fork_receive()
    actor_fork_reply("worker-ok:" + to_s(m))
    actor_fork_exit(0)
  else
    workers.push(h)
  end
  i = i + 1
end

t = 0
while t < ntours
  i = 0
  while i < workers.length
    code = actor_fork_check(workers[i])
    if code != -1
      puts("worker " + to_s(i) + " mort (code " + to_s(code) + ") -> re-fork")
      h = actor_fork()
      if h == 0
        m = actor_fork_receive()
        actor_fork_reply("worker-ok:" + to_s(m))
        actor_fork_exit(0)
      else
        workers[i] = h
      end
    end
    i = i + 1
  end
  if t == 2
    puts("hot restart : SIGTERM + re-fork de tous les workers")
    i = 0
    while i < workers.length
      actor_fork_kill(workers[i])
      actor_fork_wait(workers[i])
      h = actor_fork()
      if h == 0
        m = actor_fork_receive()
        actor_fork_reply("worker-ok:" + to_s(m))
        actor_fork_exit(0)
      else
        workers[i] = h
      end
      i = i + 1
    end
  end
  t = t + 1
end

i = 0
while i < workers.length
  actor_fork_send(workers[i], i)
  r = actor_fork_recv(workers[i])
  puts(r)
  actor_fork_wait(workers[i])
  i = i + 1
end
puts("supervision-ok")
