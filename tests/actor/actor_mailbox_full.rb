# CP-15 : mailbox pleine — la boucle d'envoi du script principal
# remplit la mailbox bornée avant même que le scheduler ne tourne.
class Never
  def run
    x = 1
  end
end

a = actor_spawn("Never", "run")
while true
  actor_send(a, 1)
end
