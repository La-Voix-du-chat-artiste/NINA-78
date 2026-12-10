# CP-64 : Property#transaction — AST uniquement (LIM-065 : pas de bloc
# attaché en bytecode hors each). Succès -> save ; le store rechargé
# contient la clé écrite dans le bloc.
p = Property.new("tmp/property_tx.prp")
p["base"] = 1
p.transaction { |t| t["tx"] = 99 }
q = Property.new("tmp/property_tx.prp")
puts(q["tx"])
puts(q["base"])
