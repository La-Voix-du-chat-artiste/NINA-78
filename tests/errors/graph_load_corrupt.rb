# CP-62 : Graph.load sur un fichier corrompu -> SP_ERR_IO (exit 3).
write_file("./tmp/cp62_bad.ngb", "XXXXnotagraph")
Graph.load("./tmp/cp62_bad.ngb")
