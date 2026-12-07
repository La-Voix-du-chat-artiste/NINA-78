#!/bin/sh
# CP-56 : génère www/index.html (100 Ko) référençant img0..img15 comme
# ressources <img> — le benchmark sert l'ensemble page + images.
set -u
cd "$(dirname "$0")/.."
mkdir -p www
{
  printf '<!DOCTYPE html><html><head><title>NINA-78 www</title></head><body>\n'
  i=0
  while [ "$i" -lt 16 ]; do
    printf '<img src="img%d.bin" alt="img%d">\n' "$i" "$i"
    i=$((i + 1))
  done
  # padding aléatoire pour atteindre ~100 Ko
  head -c 100000 /dev/urandom | base64
  printf '\n</body></html>\n'
} > www/index.html
i=0
while [ "$i" -lt 16 ]; do
  head -c 500000 /dev/urandom | base64 > "www/img$i.bin"
  i=$((i + 1))
done
ls -la www/index.html | awk '{print "index.html:", $5, "octets"}'
du -sh www
