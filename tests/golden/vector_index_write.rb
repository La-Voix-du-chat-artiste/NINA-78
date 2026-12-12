# CP-78 : Vector#[]= hors bornes -> SP_ERR_INDEX (taille fixe, pas d'append)
v = Vector.new(2)
v[2] = 1
