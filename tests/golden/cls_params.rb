# CP-09 : paramètres, locales et frames de méthode
class Calcul
  def initialize(base)
    @base = base
  end

  def somme(n)
    total = 0
    i = 0
    while i <= n
      total += i
      i += 1
    end
    total
  end

  def melange(x, y)
    local = x + y
    x = x * 2
    local + x
  end

  def total_avec(n)
    @base + somme(n)
  end
end

c = Calcul.new(100)
puts(c.somme(10))
puts(c.melange(3, 4))
puts(c.total_avec(5))
puts(c.melange(c.somme(2), 1))
