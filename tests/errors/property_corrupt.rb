# CP-64 : Property.new sur un fichier à l'en-tête invalide -> SP_ERR_IO.
write_file("tmp/property_corrupt.prp", "XXXXpas PRP1")
p = Property.new("tmp/property_corrupt.prp")
puts(p.size)
