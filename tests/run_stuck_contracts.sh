#!/bin/sh
# Stück contracts gate (D13): coverage audit of stuck/lib classes,
# positive on/off output parity (interpreter + compiled), and violation
# fixtures (precondition/invariant) under --contracts=all vs off.
set -u
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
cd "$ROOT"
BIN="./${SP_BUILD:-build}/NINA-78"
WORK="tmp/stuck_test/contracts"
FAILS=0

fail() { echo "FAIL: $*"; FAILS=$((FAILS + 1)); }
ok() { echo "OK   $*"; }

rm -rf "$WORK"
mkdir -p "$WORK/site"
cp -R tests/stuck/site/. "$WORK/site/"
rm -rf tmp/stuck_test/contracts_site
cp -R tests/stuck/site tmp/stuck_test/contracts_site

echo "== coverage audit: every def has require/ensure or # contract: not expressible"
python3 - <<'PY'
import re, glob, sys
missing = []
for path in sorted(glob.glob('stuck/lib/*.nina')):
    lines = open(path).read().split('\n')
    for i, line in enumerate(lines):
        if not re.match(r'^  def ', line):
            continue
        j = i - 1
        while j >= 0 and lines[j].strip() == '':
            j -= 1
        prev = lines[j].strip() if j >= 0 else ''
        k = i + 1
        has_clause = False
        depth = 0
        while k < len(lines):
            if re.match(r'^  def ', lines[k]) or re.match(r'^class ', lines[k]):
                break
            if re.match(r'^\s+(require|ensure)\b', lines[k]):
                has_clause = True
            k += 1
        if not prev.startswith('# contract:') and not has_clause:
            missing.append(path + ': ' + line.strip())
if missing:
    print('\n'.join(missing))
    sys.exit(1)
PY
if [ $? -eq 0 ]; then ok "contract coverage audit"; else fail "contract coverage audit"; fi

echo "== positive parity: interpreter all/off and compiled all/off"
"$BIN" tests/stuck/contracts/core_probe.nina >"$WORK/interp_all.out" 2>"$WORK/interp_all.err"
rc1=$?
"$BIN" --contracts=off tests/stuck/contracts/core_probe.nina >"$WORK/interp_off.out" 2>"$WORK/interp_off.err"
rc2=$?
"$BIN" compile tests/stuck/contracts/core_probe.nina -o "$WORK/probe_bin" >"$WORK/compile.out" 2>"$WORK/compile.err"
rc3=$?
if [ "$rc1" -eq 0 ] && [ "$rc2" -eq 0 ] && [ "$rc3" -eq 0 ]; then ok "probe runs + compile"; else fail "probe runs/compile rc=$rc1/$rc2/$rc3"; fi
if cmp -s "$WORK/interp_all.out" "$WORK/interp_off.out"; then ok "interpreter all/off outputs identical"; else fail "interpreter all/off differ"; fi
"$WORK/probe_bin" --contracts=all >"$WORK/bin_all.out" 2>"$WORK/bin_all.err"
rc4=$?
"$WORK/probe_bin" --contracts=off >"$WORK/bin_off.out" 2>"$WORK/bin_off.err"
rc5=$?
if [ "$rc4" -eq 0 ] && [ "$rc5" -eq 0 ]; then ok "compiled probe all/off rc 0"; else fail "compiled probe rc=$rc4/$rc5"; fi
if cmp -s "$WORK/interp_all.out" "$WORK/bin_all.out" && cmp -s "$WORK/bin_all.out" "$WORK/bin_off.out"; then ok "compiled all/off outputs identical to interpreter"; else fail "compiled outputs differ"; fi

echo "== violations: precondition + invariant fail under all, skipped under off"
"$BIN" --contracts=all tests/stuck/contracts/precondition_violation.nina >"$WORK/pre_all.out" 2>"$WORK/pre_all.err"
pre_all=$?
"$BIN" --contracts=off tests/stuck/contracts/precondition_violation.nina >"$WORK/pre_off.out" 2>"$WORK/pre_off.err"
pre_off=$?
if [ "$pre_all" -eq 13 ] && grep -q 'SP_ERR_PRECONDITION' "$WORK/pre_all.err"; then ok "precondition fixture fails 13 under all"; else fail "precondition all rc=$pre_all"; fi
if [ "$pre_off" -eq 0 ] && grep -q '^99$' "$WORK/pre_off.out"; then ok "precondition fixture skipped under off"; else fail "precondition off rc=$pre_off"; fi
"$BIN" --contracts=all tests/stuck/contracts/invariant_violation.nina >"$WORK/inv_all.out" 2>"$WORK/inv_all.err"
inv_all=$?
"$BIN" --contracts=off tests/stuck/contracts/invariant_violation.nina >"$WORK/inv_off.out" 2>"$WORK/inv_off.err"
inv_off=$?
if [ "$inv_all" -eq 15 ] && grep -q 'SP_ERR_INVARIANT' "$WORK/inv_all.err"; then ok "invariant fixture fails 15 under all"; else fail "invariant all rc=$inv_all"; fi
if [ "$inv_off" -eq 0 ] && grep -q '^created$' "$WORK/inv_off.out"; then ok "invariant fixture skipped under off"; else fail "invariant off rc=$inv_off"; fi
"$WORK/probe_bin" --contracts=all tests/stuck/contracts/precondition_violation.nina >/dev/null 2>&1 || true
"$BIN" compile tests/stuck/contracts/precondition_violation.nina -o "$WORK/pre_bin" >/dev/null 2>"$WORK/pre_compile.err"
"$WORK/pre_bin" --contracts=all >"$WORK/prebin_all.out" 2>"$WORK/prebin_all.err"
pb_all=$?
"$WORK/pre_bin" --contracts=off >"$WORK/prebin_off.out" 2>"$WORK/prebin_off.err"
pb_off=$?
if [ "$pb_all" -eq 13 ] && grep -q 'SP_ERR_PRECONDITION' "$WORK/prebin_all.err"; then ok "compiled precondition fails under all"; else fail "compiled precondition all rc=$pb_all"; fi
if [ "$pb_off" -eq 0 ] && grep -q '^99$' "$WORK/prebin_off.out"; then ok "compiled precondition skipped under off"; else fail "compiled precondition off rc=$pb_off"; fi

if [ "$FAILS" -ne 0 ]; then
    echo "STUCK CONTRACTS: $FAILS FAILURE(S)"
    exit 1
fi
echo "STUCK CONTRACTS: TOUT OK"
