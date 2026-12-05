# bench_each.rb — CP-26 : benchmark wall-clock (DISCOVERY.md §16.4).
#
# Compare le coût de 100 000 itérations d'une boucle `while` et de
# 100 000 acteurs spawned par `Array#each` exécutant le même corps de
# commandes. Les durées sont mesurées avec clock_ms() (horloge
# monotone) et imprimées en millisecondes.
#
# NON déterministe : ce script n'est jamais en fixture golden.
# Usage : ./build/NINA-78 examples/bench_each.rb
n = 100000
a = []
i = 0
while i < n
  a.push(i)
  i += 1
end

# (a) 100 000 itérations de boucle while, même corps de commandes.
t0 = clock_ms()
i = 0
while i < n
  y = i + 1
  i += 1
end
t1 = clock_ms()

# (b) 100 000 acteurs spawned (un par élément), même corps.
t2 = clock_ms()
a.each { |x| y = x + 1 }
t3 = clock_ms()

puts(t1 - t0)
puts(t3 - t2)
