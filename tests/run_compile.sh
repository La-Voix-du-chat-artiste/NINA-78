#!/bin/sh
# tests/run_compile.sh — CP-32 : `NINA-78 compile` produit un exécutable
# autonome qui a la même sortie que l'interpréteur.
set -u
cd "$(dirname "$0")/.."

cat > tmp/compile_hello.rb << 'EOF'
puts("hello from compiled NINA-78")
i = 0
while i < 3
  puts(i)
  i = i + 1
end
EOF

./build/NINA-78 tmp/compile_hello.rb > tmp/compile_interp.out || exit 1
./build/NINA-78 compile tmp/compile_hello.rb -o build/compile_hello || exit 1
./build/compile_hello > tmp/compile_exec.out || exit 1

if cmp -s tmp/compile_interp.out tmp/compile_exec.out; then
  echo "OK   sortie identique interpreteur vs compile"
else
  echo "FAIL sorties differentes"
  diff tmp/compile_interp.out tmp/compile_exec.out
  exit 1
fi
echo "COMPILE: TOUT OK"
