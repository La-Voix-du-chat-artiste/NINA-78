# CP-57 phase 1 : transfert de propriété one-shot des scalaires dans
# Array#each (ACTOR_GC_CODING_PLAN.md §2) — le message scalaire est
# transféré sans deep-copy (msg_owned), le résultat est identique.
a = [1, 2, 3]
a.each { |x, i| puts(x + i) }
# Isolation préservée : un élément conteneur reste deep-copié, la
# mutation dans le bloc ne touche pas le tableau du superviseur.
b = [[1]]
b.each { |x| x.push(99) }
puts(b[0].length)
