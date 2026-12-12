# examples/levenshtein.rb — version « hard » (Wagner–Fischer à coûts décalés
# D(i,j)-j avec préfixe-min pour les insertions), ref : pastebin 8mRh8GDp
# (commit bddicken/languages cc1bd1d, sample Ruby de base).
# Deux-row, space O(min(m,n)). Version CRuby de référence.

def levenshtein_distance(x, y)
  x, y = y, x if x.length > y.length
  m = x.length
  return y.length if m == 0

  # lignes de coûts décalés : row[k] = D(i,k) - k
  prev = Array.new(m) { 0 }
  curr = Array.new(m) { 0 }
  y.each_byte.with_index do |ch, i|
    before = i
    left = i + 1
    m.times do |k|
      above = prev[k]
      diagonal = before - (x.getbyte(k) == ch ? 1 : 0)
      v = above + 1
      v = diagonal if diagonal < v
      v = left if left < v          # préfixe-min (insertion)
      curr[k] = v
      left = v if v < left
      before = above
    end
    prev, curr = curr, prev
  end
  m + prev[m - 1]
end

def levenshtein(strings)
  out = []
  strings.combination(2) { |a, b| out << levenshtein_distance(a, b) }
  out
end

strings = ["kitten", "sitting", "flaw", "lawn", "gumbo", "book", "back", "saturday", "sunday", "kitchen"]
repeat = 200

t0 = Process.clock_gettime(Process::CLOCK_MONOTONIC)
total = 0
repeat.times do
  strings.combination(2) { |a, b| total += levenshtein_distance(a, b) }
end
t1 = Process.clock_gettime(Process::CLOCK_MONOTONIC)
puts("while  : #{((t1 - t0) * 1000).round} ms, total=#{total}")
