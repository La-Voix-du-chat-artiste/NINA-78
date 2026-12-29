#!/bin/sh
# RV32/S31 target-profile acceptance gate.
#
# Builds and runs the bare-metal RV32IMA QEMU target (hand-written assembly
# kernels, src/mach.c compiled for RV32, NINA .nbc target-profile VM) and a
# host reference build of the same transcript program, then diffs them.
# Also checks that examples/rv32_sum.nina produces the same output via the
# host bytecode VM and the RV32 VM, and that the wire fixture was produced
# by NINA-78's NXWireWriter.
set -u
cd "$(dirname "$0")/.."

BUILD_DIR="${SP_BUILD:-build-sdl}"
B="./$BUILD_DIR/NINA-78"
W="./tmp/rv32"
O="./build-rv32"
failures=0

if [ ! -x "$B" ]; then
    echo "ERROR: NINA-78 build missing: $B"
    echo "  make NINA78_GFX_SDL=1 BUILD=build-sdl SP_BUILD=build-sdl -j2 \\"
    echo "       build-sdl/NINA-78 build-sdl/native_gfx_sdl"
    exit 1
fi
for tool in python3 zig qemu-system-riscv32 cc; do
    if ! command -v "$tool" >/dev/null 2>&1; then
        echo "ERROR: required tool not found: $tool"
        exit 1
    fi
done

mkdir -p "$W" "$O"
mkdir -p "$O/zig-local-cache" "$O/zig-global-cache"

# 1. Host NINA: generate the create_window wire fixture and compile the
#    integer example to .nbc.
if ! "$B" examples/nexs31_wire_fixture.nina "$W/fixture.bin" \
        >"$W/fixture.out" 2>"$W/fixture.err"; then
    echo "FAIL: NINA wire fixture generation"
    cat "$W/fixture.err"
    exit 1
fi
fixture_size=$(wc -c <"$W/fixture.bin" | tr -d ' ')
if [ "$fixture_size" -ne 82 ]; then
    echo "FAIL: fixture.bin size $fixture_size != 82"
    failures=$((failures + 1))
fi
for ex in rv32_sum rv32_objects nexs31_transport rv32_gfx rv32_gfx565 rv32_surface565; do
    if ! "$B" compile --bytecode "examples/$ex.nina" -o "$W/$ex.nbc" \
            >"$W/${ex}_compile.out" 2>"$W/${ex}_compile.err"; then
        echo "FAIL: NINA compile --bytecode examples/$ex.nina"
        cat "$W/${ex}_compile.err"
        exit 1
    fi
    if ! "$B" run "$W/$ex.nbc" >"$W/nina_${ex}.out" 2>"$W/nina_${ex}.err"; then
        echo "FAIL: NINA run $ex.nbc"
        cat "$W/nina_${ex}.err"
        exit 1
    fi
done
# The desktop demo is interactive without `--bounded` args, and `NINA-78 run`
# does not forward program arguments, so it is compiled for the target VM but
# not executed through `NINA-78 run`; its bounded host reference is run from
# source below (when an SDL backend build is available).
if ! "$B" compile --bytecode examples/nexs31_desktop.nina \
        -o "$W/nexs31_desktop.nbc" \
        >"$W/nexs31_desktop_compile.out" 2>"$W/nexs31_desktop_compile.err"; then
    echo "FAIL: NINA compile --bytecode examples/nexs31_desktop.nina"
    cat "$W/nexs31_desktop_compile.err"
    exit 1
fi

python3 tools/bin2blob.py "$W/fixture.bin" "$O/fixture_blob.c" nexs31_fixture
python3 tools/bin2blob.py "$W/rv32_sum.nbc" "$O/nbc_blob.c" rv32_sum_nbc
python3 tools/bin2blob.py "$W/rv32_objects.nbc" "$O/objs_blob.c" \
    rv32_objects_nbc
python3 tools/bin2blob.py "$W/nexs31_transport.nbc" "$O/transport_blob.c" \
    nexs31_transport_nbc
python3 tools/bin2blob.py "$W/nexs31_desktop.nbc" "$O/desktop_blob.c" \
    nexs31_desktop_nbc
python3 tools/bin2blob.py "$W/rv32_gfx.nbc" "$O/gfx_blob.c" rv32_gfx_nbc
python3 tools/bin2blob.py "$W/rv32_gfx565.nbc" "$O/gfx565_blob.c" \
    rv32_gfx565_nbc
python3 tools/bin2blob.py "$W/rv32_surface565.nbc" "$O/surf565_blob.c" \
    rv32_surface565_nbc
# Embedded asset files for the target VM read_file(path).
python3 tools/files2blob.py "$O/assets_blob.c" assets/nxv/manifest.txt \
    assets/nxv/*.nxv

# 2. Host reference build of the same transcript program (kernels aliased
#    to rv32_ref.c).
if ! cc -O2 -std=c17 -DRV32_HOST_TEST -DSP_MACH_FREESTANDING -I src -I target/rv32 -I "$O" \
        target/rv32/rv32_main.c target/rv32/host_io.c target/rv32/rv32_ref.c \
        target/rv32/rv32_int64.c target/rv32/rv32_nbc.c src/mach.c \
        "$O/fixture_blob.c" "$O/nbc_blob.c" "$O/objs_blob.c" \
        "$O/transport_blob.c" "$O/desktop_blob.c" "$O/gfx_blob.c" \
        "$O/gfx565_blob.c" "$O/surf565_blob.c" "$O/assets_blob.c" \
        -o "$O/rv32_host_ref" \
        >"$W/host_build.out" 2>"$W/host_build.err"; then
    echo "FAIL: host reference build"
    cat "$W/host_build.err"
    exit 1
fi
if ! "$O/rv32_host_ref" >"$W/host.out" 2>"$W/host.err"; then
    echo "FAIL: host reference run"
    cat "$W/host.err"
    cat "$W/host.out"
    failures=$((failures + 1))
fi

# 3. RV32 bare-metal ELF: zig cross-compiles C and hand-written assembly for
#    rv32ima/ilp32 (S31 Linux preview float ABI); caches stay under build-rv32.
if ! ZIG_LOCAL_CACHE_DIR="$O/zig-local-cache" \
     ZIG_GLOBAL_CACHE_DIR="$O/zig-global-cache" \
     zig cc -target riscv32-freestanding-none -mcpu=baseline_rv32+m+a+c \
        -mabi=ilp32 -O2 -ffreestanding -fno-builtin -fno-pic -nostdlib \
        -Wl,-T,target/rv32/link.ld \
        -DSP_MACH_FREESTANDING -I src -I target/rv32 -I target/rv32/compat -I "$O" \
        target/rv32/start.S target/rv32/uart.c target/rv32/string.c \
        target/rv32/rv32_kernels.S target/rv32/rv32_ref.c \
        target/rv32/rv32_int64.c target/rv32/rv32_nbc.c \
        target/rv32/rv32_main.c src/mach.c \
        "$O/fixture_blob.c" "$O/nbc_blob.c" "$O/objs_blob.c" \
        "$O/transport_blob.c" "$O/desktop_blob.c" "$O/gfx_blob.c" \
        "$O/gfx565_blob.c" "$O/surf565_blob.c" "$O/assets_blob.c" \
        -o "$O/nexs31_rv32.elf" >"$W/rv32_build.out" 2>"$W/rv32_build.err"; then
    echo "FAIL: RV32 target build"
    cat "$W/rv32_build.err"
    exit 1
fi

# 4. Run under QEMU virt (sifive_test signals pass/fail; UART0 is stdout).
qemu-system-riscv32 -machine virt -bios none -kernel "$O/nexs31_rv32.elf" \
    -display none -monitor none -serial stdio -no-reboot \
    >"$W/target.out" 2>"$W/qemu.err"
qstatus=$?
if [ "$qstatus" -ne 0 ]; then
    echo "FAIL: QEMU RV32 run exited $qstatus"
    cat "$W/qemu.err"
    head -40 "$W/target.out"
    failures=$((failures + 1))
fi

# 5. Same sources with the S31 hard-float profile rv32imafc/ilp32f (single
#    float ABI): builds and produces the same transcript under QEMU -cpu rv32.
if ! ZIG_LOCAL_CACHE_DIR="$O/zig-local-cache" \
     ZIG_GLOBAL_CACHE_DIR="$O/zig-global-cache" \
     zig cc -target riscv32-freestanding-none -mcpu=baseline_rv32+m+a+f+c \
        -mabi=ilp32f -O2 -ffreestanding -fno-builtin -fno-pic -nostdlib \
        -Wl,-T,target/rv32/link.ld \
        -DSP_MACH_FREESTANDING -I src -I target/rv32 -I target/rv32/compat -I "$O" \
        target/rv32/start.S target/rv32/uart.c target/rv32/string.c \
        target/rv32/rv32_kernels.S target/rv32/rv32_ref.c \
        target/rv32/rv32_int64.c target/rv32/rv32_nbc.c \
        target/rv32/rv32_main.c src/mach.c \
        "$O/fixture_blob.c" "$O/nbc_blob.c" "$O/objs_blob.c" \
        "$O/transport_blob.c" "$O/desktop_blob.c" "$O/gfx_blob.c" \
        "$O/gfx565_blob.c" "$O/surf565_blob.c" "$O/assets_blob.c" \
        -o "$O/nexs31_rv32_f.elf" >"$W/rv32_f_build.out" 2>"$W/rv32_f_build.err"; then
    echo "FAIL: RV32 hard-float (ilp32f) build"
    cat "$W/rv32_f_build.err"
    failures=$((failures + 1))
else
    qemu-system-riscv32 -cpu rv32 -machine virt -bios none \
        -kernel "$O/nexs31_rv32_f.elf" -display none -monitor none \
        -serial stdio -no-reboot >"$W/target_f.out" 2>"$W/qemu_f.err"
    fstatus=$?
    if [ "$fstatus" -ne 0 ]; then
        echo "FAIL: QEMU RV32 hard-float run exited $fstatus"
        cat "$W/qemu_f.err"
        failures=$((failures + 1))
    elif ! diff -u "$W/host.out" "$W/target_f.out" \
            >"$W/transcript_f.diff"; then
        echo "FAIL: RV32 hard-float transcript differs from host reference"
        head -60 "$W/transcript_f.diff"
        failures=$((failures + 1))
    fi
fi

# 6. Target transcript must equal the host reference transcript bit for bit.
if ! diff -u "$W/host.out" "$W/target.out" >"$W/transcript.diff"; then
    echo "FAIL: RV32 target transcript differs from host reference"
    head -60 "$W/transcript.diff"
    failures=$((failures + 1))
fi

# 7. The .nbc output printed by the RV32 VM must equal host `NINA-78 run`
#    for all target-profile programs (including the full NeXS31 transport probe).
for section in sum objects transport gfx gfx565 surf565; do
    case "$section" in
        sum) ex=rv32_sum ;;
        objects) ex=rv32_objects ;;
        transport) ex=nexs31_transport ;;
        gfx) ex=rv32_gfx ;;
        gfx565) ex=rv32_gfx565 ;;
        surf565) ex=rv32_surface565 ;;
    esac
    awk -v tag="$section" \
        '$0 == ("nbc " tag " begin"){f=1;next} $0 ~ ("^nbc " tag " status="){f=0} f' \
        "$W/target.out" >"$W/vm_${section}.out"
    if ! cmp -s "$W/vm_${section}.out" "$W/nina_${ex}.out"; then
        echo "FAIL: RV32 VM output ($section) differs from host NINA-78 run"
        echo "  host: $(tr '\n' ' ' <"$W/nina_${ex}.out")"
        echo "  rv32: $(tr '\n' ' ' <"$W/vm_${section}.out")"
        failures=$((failures + 1))
    fi
done

# 8. Bounded NeXS31 desktop render on the RV32 target VM: the 11-line summary
#    must match the host test golden and the 8 presented frames must hash to
#    the same FNV-1a values as the host SDL logical frames (PPM RGB bytes).
cat >"$W/desktop.expected" <<'EOF'
13
8
false
0
1
140
88
false
ok
true
true
EOF
awk '/^nbc desktop begin$/{f=1;next} /^nbc desktop status=/{f=0} f' \
    "$W/target.out" >"$W/desktop.summary"
if ! cmp -s "$W/desktop.summary" "$W/desktop.expected"; then
    echo "FAIL: RV32 desktop summary differs from host golden"
    diff -u "$W/desktop.expected" "$W/desktop.summary" | head -30
    failures=$((failures + 1))
fi
cat >"$W/frames.expected" <<'EOF'
desktop frames=8
desktop frame=0 hash=f34ac82c
desktop frame=1 hash=07530713
desktop frame=2 hash=51226575
desktop frame=3 hash=a243b7bb
desktop frame=4 hash=727ffcb4
desktop frame=5 hash=e17e2d2c
desktop frame=6 hash=b2f548be
desktop frame=7 hash=2352895c
EOF
grep -E '^desktop (frames=|frame=)' "$W/target.out" >"$W/frames.got"
if ! cmp -s "$W/frames.expected" "$W/frames.got"; then
    echo "FAIL: RV32 desktop frame hashes differ from host golden"
    diff -u "$W/frames.expected" "$W/frames.got" | head -30
    failures=$((failures + 1))
fi

# Optional live cross-check: dump the host SDL logical frames and hash them.
rm -rf "$W/hostframes"
mkdir -p "$W/hostframes"
if SDL_VIDEODRIVER=dummy NINA_SDL_DUMP_PREFIX="$W/hostframes/frame" \
        "$B" examples/nexs31_desktop.nina --bounded 14 \
        >"$W/host_desktop.out" 2>"$W/host_desktop.err"; then
    cat >"$W/frames.py" <<'PYEOF'
import glob, os, sys
d = sys.argv[1]
prefix = sys.argv[2]
hashes = []
for p in sorted(glob.glob(os.path.join(d, prefix + "-*.ppm"))):
    data = open(p, "rb").read()
    i = data.find(b"\n255\n") + 5
    h = 2166136261
    for b in data[i:]:
        h ^= b
        h = (h * 16777619) & 0xffffffff
    hashes.append("%08x" % h)
print("desktop frames=%d" % len(hashes))
for idx, h in enumerate(hashes):
    print("desktop frame=%d hash=%s" % (idx, h))
PYEOF
    python3 "$W/frames.py" "$W/hostframes" frame >"$W/frames.live"
    if ! cmp -s "$W/frames.expected" "$W/frames.live"; then
        echo "FAIL: live host SDL frame hashes differ from golden list"
        diff -u "$W/frames.expected" "$W/frames.live" | head -30
        failures=$((failures + 1))
    fi
else
    echo "NOTE: host SDL desktop run skipped for live frame cross-check"
fi

if [ "$failures" -ne 0 ]; then
    echo "RV32 target checks: $failures failure(s)"
    exit 1
fi
echo "RV32 target checks: OK (rv32ima/ilp32 + rv32imafc/ilp32f ELFs, $(wc -l <"$W/target.out" | tr -d ' ') transcript lines, parity with host)"
echo "SCOPE: QEMU virt bare-metal profile; no ESP32-S31 hardware/esp-emu or LCD/PPA HAL in this increment."
exit 0
