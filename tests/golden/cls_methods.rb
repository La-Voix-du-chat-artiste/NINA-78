# CP-09 : classes, méthodes, retour implicite et explicite
class Compteur
  def initialize(depart)
    @valeur = depart
  end

  def increment
    @valeur += 1
    self
  end

  def valeur
    @valeur
  end

  def somme_autre(other)
    @valeur + other.valeur
  end
end

a = Compteur.new(10)
b = Compteur.new(5)
a.increment()
a.increment()
b.increment()
puts(a.valeur)
puts(b.valeur)
puts(a.somme_autre(b))
puts(a.increment().valeur)
