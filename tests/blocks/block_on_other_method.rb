# CP-26 : bloc attaché supporté uniquement sur Array#each.
a = [1]
a.push(2) { |x| p(x) }
