# CP-64 : Property — persistance clé-valeur façon PStore, adossée à
# MasgPack (fichier "PRP1" + pack). Fixture rejouable en bytecode :
# pas de transaction-bloc ici (LIM-065), testée à part en AST.
p = Property.new("tmp/core_property.prp")
p["name"] = "nina"
p["n"] = 42
p["pi"] = 3.14
puts(p["name"])
puts(p.fetch("n"))
puts(p.has_key("pi"))
puts(p.has_key("nope"))
puts(p.size)
puts(p.keys.length)
puts(p.delete("n"))
puts(p.size)
# rechargement depuis le disque : le save auto de []= a persisté
q = Property.new("tmp/core_property.prp")
puts(q["name"])
puts(q["pi"])
puts(q.has_key("n"))
puts(q.size)
