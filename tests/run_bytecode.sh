#!/bin/sh
# tests/run_bytecode.sh — CP-41 : compile --bytecode -> .nbc -> run,
# la sortie doit être identique à l'interpréteur.
set -u
cd "$(dirname "$0")/.."

cat > tmp/bc_hello.rb << 'EOF'
class C
  def initialize(x)
    @v = x
  end
  def v
    @v
  end
end
c = C.new(41)
puts(c.v + 1)
i = 0
while i < 3
  puts(i)
  i = i + 1
end
EOF

./build/NINA-78 tmp/bc_hello.rb > tmp/bc_interp.out || exit 1
./build/NINA-78 compile --bytecode tmp/bc_hello.rb -o tmp/bc_hello.nbc || exit 1
./build/NINA-78 run tmp/bc_hello.nbc > tmp/bc_run.out || exit 1
./build/NINA-78 --bytecode tmp/bc_hello.rb > tmp/bc_flag.out || exit 1

fail=0
cmp -s tmp/bc_interp.out tmp/bc_run.out || { echo "FAIL run != interprete"; fail=1; }
cmp -s tmp/bc_interp.out tmp/bc_flag.out || { echo "FAIL --bytecode != interprete"; fail=1; }
sh tests/run_golden_bc.sh > /dev/null 2>&1 || { echo "FAIL golden bytecode"; fail=1; }
if [ "$fail" = "0" ]; then
  echo "BYTECODE: TOUT OK"
else
  echo "BYTECODE: ECHEC"
fi
exit $fail
