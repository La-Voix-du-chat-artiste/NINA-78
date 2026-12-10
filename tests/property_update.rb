# CP-64 : Property.update(path) { |file| ... } — chaque appel tourne
# dans un acteur dédié dont l'arène est libérée après le save.
p = Property.new("tmp/property_update.prp")
p["seed"] = 1
r = 0
while r < 100
  Property.update("tmp/property_update.prp") { |file|
    q = Property.new(file)
    q["last"] = 1
  }
  r = r + 1
end
q = Property.new("tmp/property_update.prp")
puts(q["seed"])
puts(q["last"])
puts(q.size)
