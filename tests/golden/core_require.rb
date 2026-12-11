# CP-74 : require "path" — chargement de fichier (require-once).
require "tests/golden/lib_hello.nina"
g = Greeter.new
puts(g.hello("nina"))
puts(g.answer)
# require-once : le second appel ne recharge pas
require "tests/golden/lib_hello.nina"
puts(g.hello("ruck"))
puts("ok")
