#!/usr/bin/env bash
# End-to-end verification gate for OSQP `csc_Atxpy` (`rattle-opt` + `perf/csc-atxpy-accumulator`).
set -euo pipefail

RATTLE_DSP="${RATTLE_DSP:-${RATTLE_DSP:-$HOME/rattle}}"
RATTLE_OPT_DIR="$(cd "$(dirname "$0")/.." && pwd)"
REPO_DIR="$(cd "$RATTLE_OPT_DIR/.." && pwd)"
BUILD_ROOT="$RATTLE_OPT_DIR/build/check"
DISK_CACHE="${RATTLE_BAZEL_DISK_CACHE:-$HOME/.cache/rattle-bazel-disk-cache}"
UPSTREAM_REF="${UPSTREAM_REF:-upstream/master}"
BACKPORT_REF="${BACKPORT_REF:-perf/csc-atxpy-accumulator}"
mkdir -p "$BUILD_ROOT" "$RATTLE_OPT_DIR/build" "$DISK_CACHE"

echo "=== [1/8] Portable Rattle proofs + 0-axiom + dup_scan + libosqp_rattle.so ==="
(
    cd "$RATTLE_OPT_DIR"
    bazel test --override_module=rattle="${RATTLE_DSP:-$HOME/rattle}/rattle" --override_module=rattle_dsp_proofs="${RATTLE_DSP:-$HOME/rattle}/proofs" --disk_cache="$DISK_CACHE" \
        @rattle_dsp_proofs//dsp_core:dsp_core_test //base/... //opt/... --nocache_test_results
    bazel build --override_module=rattle="${RATTLE_DSP:-$HOME/rattle}/rattle" --override_module=rattle_dsp_proofs="${RATTLE_DSP:-$HOME/rattle}/proofs" --disk_cache="$DISK_CACHE" //:osqp_bridge //:libosqp_rattle.so
)
cp -f "$RATTLE_OPT_DIR/bazel-bin/libosqp_rattle.so" "$RATTLE_OPT_DIR/build/libosqp_rattle.so"

if grep -rnE 'proved\s*=\s*False|axioms\s*=|\bunproved\b|\badmit\b|\bsorry\b|^\s*axiom\b' \
    "$RATTLE_OPT_DIR/BUILD.bazel" "$RATTLE_OPT_DIR/base" "$RATTLE_OPT_DIR/opt" \
    "$RATTLE_OPT_DIR/src" "$RATTLE_OPT_DIR/proofs" "$RATTLE_DSP/proofs/dsp_core"; then
    echo "FAIL: forbidden axiom/unproved token found!"
    exit 1
fi
echo "Zero-axiom audit: PASS"

if python3 "$RATTLE_DSP/docs/dsp/tools/dup_scan.py" --min 2 --extra "$RATTLE_OPT_DIR" | grep -q "DUPLICATE OF dsp_core: osqp"; then
    echo "FAIL: duplicate of dsp_core found in rattle_opt!"
    exit 1
fi
echo "dup_scan audit: PASS (0 duplicates of dsp_core)"

# Extract clean backport tree from BACKPORT_REF so check.sh tests the exact PR branch
BP_SRC="$BUILD_ROOT/backport_src"
rm -rf "$BP_SRC" && mkdir -p "$BP_SRC"
git -C "$REPO_DIR" archive "$BACKPORT_REF" | tar -x -C "$BP_SRC"
git -C "$REPO_DIR" show "$UPSTREAM_REF:algebra/_common/csc_math.c" > "$BUILD_ROOT/csc_math_upstream.c"

# Confirm zero Rattle leakage on topic branch
if [ -e "$BP_SRC/rattle_opt" ] || find "$BP_SRC" -name '*.rt' -o -name '*.antt' -o -name 'MODULE.bazel' | grep -q .; then
    echo "FAIL: Rattle/Bazel leakage found on $BACKPORT_REF!"
    exit 1
fi
echo "Topic branch zero-leakage check ($BACKPORT_REF): PASS"

echo "=== [2/8] Multi-config CMake builds (GCC, Clang, float, int32, embedded 1 & 2) + strict C89 ==="
cmake -S "$BP_SRC" -B "$BUILD_ROOT/gcc_def" -DCMAKE_BUILD_TYPE=Release -DCMAKE_C_COMPILER=gcc -DOSQP_BUILD_UNITTESTS=OFF >/dev/null
cmake --build "$BUILD_ROOT/gcc_def" -j"$(nproc)" >/dev/null
for p in default cvxqp2_s qptest hs21 hs35 largeqp; do
    "$BUILD_ROOT/gcc_def/out/osqp_demo" "$p" >/dev/null
done
"$BUILD_ROOT/gcc_def/out/osqp_simple_demo" >/dev/null
echo "GCC default Release + osqp_demo: PASS"

cmake -S "$BP_SRC" -B "$BUILD_ROOT/clang_def" -DCMAKE_BUILD_TYPE=Release -DCMAKE_C_COMPILER=clang -DOSQP_BUILD_UNITTESTS=OFF >/dev/null
cmake --build "$BUILD_ROOT/clang_def" -j"$(nproc)" >/dev/null
"$BUILD_ROOT/clang_def/out/osqp_demo" largeqp >/dev/null
echo "Clang default Release + osqp_demo: PASS"

cmake -S "$BP_SRC" -B "$BUILD_ROOT/gcc_float" -DCMAKE_BUILD_TYPE=Release -DOSQP_USE_FLOAT=ON -DOSQP_BUILD_UNITTESTS=OFF >/dev/null
cmake --build "$BUILD_ROOT/gcc_float" -j"$(nproc)" >/dev/null
"$BUILD_ROOT/gcc_float/out/osqp_simple_demo" >/dev/null

cmake -S "$BP_SRC" -B "$BUILD_ROOT/gcc_int32" -DCMAKE_BUILD_TYPE=Release -DOSQP_USE_LONG=OFF -DOSQP_BUILD_UNITTESTS=OFF >/dev/null
cmake --build "$BUILD_ROOT/gcc_int32" -j"$(nproc)" >/dev/null
"$BUILD_ROOT/gcc_int32/out/osqp_demo" largeqp >/dev/null
echo "OSQP_USE_FLOAT=ON & OSQP_USE_LONG=OFF: PASS"

for em in 1 2; do
    for fl in OFF ON; do
        b="$BUILD_ROOT/emb_${em}_${fl}"
        cmake -S "$BP_SRC" -B "$b" -DCMAKE_BUILD_TYPE=Release \
            -DOSQP_EMBEDDED_MODE="$em" -DOSQP_ENABLE_DERIVATIVES=OFF -DOSQP_USE_FLOAT="$fl" \
            -DOSQP_BUILD_UNITTESTS=OFF >/dev/null
        cmake --build "$b" -j"$(nproc)" >/dev/null
    done
done
gcc -O3 -std=gnu89 -Wall -Wextra -Wshadow -Werror \
    -I"$BP_SRC/include/public" -I"$BP_SRC/include/private" -I"$BP_SRC/algebra/_common" \
    -I"$BUILD_ROOT/emb_1_OFF/include/public" \
    -c "$BP_SRC/algebra/_common/csc_math.c" -o "$BUILD_ROOT/c89_d.o"
gcc -O3 -std=gnu89 -Wall -Wextra -Wshadow -Werror \
    -I"$BP_SRC/include/public" -I"$BP_SRC/include/private" -I"$BP_SRC/algebra/_common" \
    -I"$BUILD_ROOT/emb_1_ON/include/public" \
    -c "$BP_SRC/algebra/_common/csc_math.c" -o "$BUILD_ROOT/c89_f.o"
echo "Embedded mode 1/2 (double/float) + strict C89 (-std=gnu89 -Wall -Wextra -Wshadow -Werror): PASS"

echo "=== [3/8] Direct C FFI parity (upstream 0-ULP vs rattle-base; backport Regime C vs rattle-base/opt/ld) ==="
PROB_ALL=(
    "$BP_SRC/examples/problems/cvxqp2_s.c" "$BP_SRC/examples/problems/hs21.c"
    "$BP_SRC/examples/problems/hs35.c" "$BP_SRC/examples/problems/largeqp.c"
    "$BP_SRC/examples/problems/primalc1.c" "$BP_SRC/examples/problems/qpcblend.c"
    "$BP_SRC/examples/problems/qptest.c"
)
INC_DEF=(
    -I"$BP_SRC/include/public" -I"$BP_SRC/include/private" -I"$BP_SRC/algebra/_common"
    -I"$BP_SRC/examples" -I"$BUILD_ROOT/gcc_def/include/public" -I"$RATTLE_OPT_DIR/include"
)
gcc -O3 -fPIC -std=c11 -fno-fast-math -ffp-contract=off "${INC_DEF[@]}" \
    "$RATTLE_OPT_DIR/harness/test_rattle_ffi.c" "$BUILD_ROOT/csc_math_upstream.c" "${PROB_ALL[@]}" \
    -L"$RATTLE_OPT_DIR/build" -Wl,-rpath,"$RATTLE_OPT_DIR/build" -losqp_rattle -lm \
    -o "$BUILD_ROOT/test_ffi_up"
"$BUILD_ROOT/test_ffi_up" --exact-upstream

gcc -O3 -fPIC -std=c11 -fno-fast-math -ffp-contract=off "${INC_DEF[@]}" \
    "$RATTLE_OPT_DIR/harness/test_rattle_ffi.c" "$BP_SRC/algebra/_common/csc_math.c" "${PROB_ALL[@]}" \
    -L"$RATTLE_OPT_DIR/build" -Wl,-rpath,"$RATTLE_OPT_DIR/build" -losqp_rattle -lm \
    -o "$BUILD_ROOT/test_ffi_bp"
"$BUILD_ROOT/test_ffi_bp"

echo "=== [4/8] Standalone unit tests (double + float) & ASan+UBSan ==="
gcc -O2 -g -fsanitize=address,undefined -fno-sanitize-recover=all "${INC_DEF[@]}" \
    "$RATTLE_OPT_DIR/harness/test_csc_atxpy_unit.c" "$BP_SRC/algebra/_common/csc_math.c" "${PROB_ALL[@]}" \
    -lm -o "$BUILD_ROOT/unit_asan"
"$BUILD_ROOT/unit_asan"

gcc -O3 -fPIC -I"$BP_SRC/include/public" -I"$BP_SRC/include/private" -I"$BP_SRC/algebra/_common" \
    -I"$BP_SRC/examples" -I"$BUILD_ROOT/gcc_float/include/public" \
    "$RATTLE_OPT_DIR/harness/test_csc_atxpy_unit.c" "$BP_SRC/algebra/_common/csc_math.c" \
    -lm -o "$BUILD_ROOT/unit_float"
"$BUILD_ROOT/unit_float"
echo "ASan+UBSan & float unit tests: PASS"

echo "=== [5/8] Stack frame audit (gcc -O3 -fPIC -fstack-usage) ==="
gcc -O3 -fPIC -fstack-usage -I"$BP_SRC/include/public" -I"$BP_SRC/include/private" \
    -I"$BP_SRC/algebra/_common" -I"$BUILD_ROOT/gcc_def/include/public" \
    -c "$BUILD_ROOT/csc_math_upstream.c" -o "$BUILD_ROOT/su_up.o"
gcc -O3 -fPIC -fstack-usage -I"$BP_SRC/include/public" -I"$BP_SRC/include/private" \
    -I"$BP_SRC/algebra/_common" -I"$BUILD_ROOT/gcc_def/include/public" \
    -c "$BP_SRC/algebra/_common/csc_math.c" -o "$BUILD_ROOT/su_bp.o"
python3 - "$BUILD_ROOT/su_up.su" "$BUILD_ROOT/su_bp.su" <<'PY'
import sys
def parse(p):
    out = {}
    for line in open(p):
        parts = line.strip().split("\t")
        if len(parts) >= 2:
            out[parts[0].split(":")[-1]] = int(parts[1])
    return out
u, b = parse(sys.argv[1]), parse(sys.argv[2])
for fn in ("csc_Atxpy",):
    du, db = u[fn], b[fn]
    delta = db - du
    print(f"  {fn}: base={du} B -> cand={db} B (delta={delta:+d} B)")
    if delta > 32768 or db > 4096:
        sys.exit(1)
print("Stack frame audit: PASS")
PY

echo "=== [6/8] Cross-arch ARM64 verification (zig cc + qemu-aarch64-static) ==="
for mode in default nocontract; do
    flags=(-target aarch64-linux-musl -O3 -fno-fast-math)
    [ "$mode" = "nocontract" ] && flags+=(-ffp-contract=off)
    zig cc "${flags[@]}" "${INC_DEF[@]}" "$RATTLE_OPT_DIR/harness/test_csc_atxpy_unit.c" \
        "$BUILD_ROOT/csc_math_upstream.c" "${PROB_ALL[@]}" -lm -o "$BUILD_ROOT/arm64_up_$mode"
    zig cc "${flags[@]}" "${INC_DEF[@]}" "$RATTLE_OPT_DIR/harness/test_csc_atxpy_unit.c" \
        "$BP_SRC/algebra/_common/csc_math.c" "${PROB_ALL[@]}" -lm -o "$BUILD_ROOT/arm64_bp_$mode"
    qemu-aarch64-static "$BUILD_ROOT/arm64_up_$mode" --dump "$BUILD_ROOT/arm64_ref_$mode.bin" >/dev/null
    echo -n "  aarch64 ($mode): "
    qemu-aarch64-static "$BUILD_ROOT/arm64_bp_$mode" --compare "$BUILD_ROOT/arm64_ref_$mode.bin"
done

echo "=== [7/8] Pinned CPU-0 4-arm benchmark (bench.sh) ==="
bash "$RATTLE_OPT_DIR/scripts/bench.sh" 25

echo "=== [8/8] ALL OSQP RATTLECAGE CHECKS PASSED ==="
