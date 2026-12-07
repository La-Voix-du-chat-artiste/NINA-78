# CP-54 step 2 PoC — acteur-processus (fork-per-actor, façon GCOS 8) :
# le parent fork, l'enfant répond sur une socketpair. Isolation
# matérielle (COW), pas de mémoire partagée mutable.
h = actor_fork()
if h == 0
  m = actor_fork_receive()
  actor_fork_reply("child-got:" + m)
  actor_fork_exit(0)
else
  actor_fork_send(h, "hello")
  r = actor_fork_receive()
  puts(r)
  code = actor_fork_wait(h)
  puts(code)
end
