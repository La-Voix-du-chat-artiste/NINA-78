# CP-59 : chemin >= 4096 octets -> SP_ERR_LIMIT (exit 16).
long = "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"
while long.length < 5000
  long = long + long
end
write_file(long, "x")
