#!/bin/sh
# tests/gen_www.sh — CP-45 : génère ./www (index.html 100 Ko +
# img0..img15 de 500 Ko) pour les benchmarks de gros payloads.
set -u
cd "$(dirname "$0")/.."
mkdir -p www
head -c 100000 /dev/urandom | base64 > www/index.html
i=0
while [ "$i" -lt 16 ]; do
  head -c 500000 /dev/urandom | base64 > "www/img$i.bin"
  i=$((i + 1))
done
du -sh www
