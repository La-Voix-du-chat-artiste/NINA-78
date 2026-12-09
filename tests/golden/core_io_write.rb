# CP-59 : write_file / append_file binaires (DISCOVERY.md §29).
# Écrit dans ./tmp/ (gitignored), relit avec read_file, compare.
p1 = "./tmp/cp59_a.bin"
p2 = "./tmp/cp59_b.bin"
n1 = write_file(p1, "abc\0def")
puts(n1)
append_file(p1, "XY")
puts(read_file(p1).length)
puts(read_file(p1) == "abc\0defXY")
write_file(p2, "")
puts(read_file(p2).length)
n2 = append_file(p2, "zz")
puts(n2)
puts(read_file(p2))
