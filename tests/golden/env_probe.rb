# Régression: env() doit copier le nom dans un buffer NUL-terminé
# (les SpString ne garantissent pas de '\0' final).
i = 0
ok = true
while i < 500
  name = "NINA78_" + "ENV_" + "PROBE"
  if env(name) != "ok"
    ok = false
  end
  i += 1
end
if ok && env("NINA78_ENV_PROBE") == "ok"
  puts("ok")
else
  puts("bad")
end
