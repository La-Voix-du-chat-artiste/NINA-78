# CP-09 : héritage et dispatch dynamique (String#+ arrive en CP-10)
class Animal
  def initialize(nom)
    @nom = nom
  end

  def nom
    @nom
  end

  def crier
    puts("...")
  end
end

class Chien < Animal
  def crier
    puts("Ouaf")
  end

  def se_presente
    puts(@nom)
    crier()
  end
end

class Chiot < Chien
  def crier
    puts("Kai")
  end
end

class Chat < Animal
end

rex = Chien.new(1)
rex.se_presente()
Chiot.new(2).se_presente()
Chat.new(3).crier()
puts(rex.nom())
