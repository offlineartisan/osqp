#!/usr/bin/env bash
# Pinned CPU-0 4-arm benchmark for OSQP `csc_Atxpy`:
#   upstream-shipped (upstream/master) vs native-backport (perf/csc-atxpy-accumulator)
#   vs rattle-base (FFI) vs rattle-opt (FFI)
# Runs in OSQP's default Release configuration (-O3 -fPIC, builtin double, OSQP_USE_LONG=ON)
# with both GCC and Clang, plus single-precision (OSQP_USE_FLOAT=ON), >= 25 rounds after warmup.
set -euo pipefail

RATTLE_OPT_DIR="$(cd "$(dirname "$0")/.." && pwd)"
REPO_DIR="$(cd "$RATTLE_OPT_DIR/.." && pwd)"
BUILD_ROOT="$RATTLE_OPT_DIR/build/bench"
ROUNDS="${1:-25}"
mkdir -p "$BUILD_ROOT"

UPSTREAM_REF="${UPSTREAM_REF:-upstream/master}"
BACKPORT_REF="${BACKPORT_REF:-perf/csc-atxpy-accumulator}"
DISK_CACHE="${RATTLE_BAZEL_DISK_CACHE:-$HOME/.cache/rattle-bazel-disk-cache}"

# Ensure libosqp_rattle.so is available
SO_DEST="$RATTLE_OPT_DIR/build/libosqp_rattle.so"
if [ ! -f "$SO_DEST" ]; then
    (
        cd "$RATTLE_OPT_DIR"
        bazel build --disk_cache="$DISK_CACHE" //:osqp_bridge //:libosqp_rattle.so
    )
    cp -f "$RATTLE_OPT_DIR/bazel-bin/libosqp_rattle.so" "$SO_DEST"
fi

# Extract exact upstream and backport csc_math.c from git
git -C "$REPO_DIR" show "$UPSTREAM_REF:algebra/_common/csc_math.c" > "$BUILD_ROOT/csc_math_upstream.c"
git -C "$REPO_DIR" show "$BACKPORT_REF:algebra/_common/csc_math.c" > "$BUILD_ROOT/csc_math_backport.c"

# Configure default (double + long) and float headers via CMake
cmake -S "$REPO_DIR" -B "$BUILD_ROOT/cfg_default" -DCMAKE_BUILD_TYPE=Release \
    -DOSQP_BUILD_UNITTESTS=OFF -DOSQP_BUILD_DEMO_EXE=OFF -DOSQP_BUILD_SHARED_LIB=OFF >/dev/null
cmake -S "$REPO_DIR" -B "$BUILD_ROOT/cfg_float" -DCMAKE_BUILD_TYPE=Release \
    -DOSQP_USE_FLOAT=ON -DOSQP_BUILD_UNITTESTS=OFF -DOSQP_BUILD_DEMO_EXE=OFF -DOSQP_BUILD_SHARED_LIB=OFF >/dev/null

COMMON_INC=(
    -I"$REPO_DIR/include/public"
    -I"$REPO_DIR/include/private"
    -I"$REPO_DIR/algebra/_common"
    -I"$REPO_DIR/examples"
)
PROB_SRCS=(
    "$REPO_DIR/examples/problems/cvxqp2_s.c"
    "$REPO_DIR/examples/problems/largeqp.c"
    "$REPO_DIR/examples/problems/primalc1.c"
)

echo "Host CPU: $(lscpu | awk -F: '/Model name/{gsub(/^ +/,"",$2); print $2; exit}')"
echo "Rounds: $ROUNDS (pinned to CPU 0 via taskset -c 0)"
echo "Upstream ref: $UPSTREAM_REF ($(git -C "$REPO_DIR" rev-parse --short "$UPSTREAM_REF"))"
echo "Backport ref: $BACKPORT_REF ($(git -C "$REPO_DIR" rev-parse --short "$BACKPORT_REF"))"

for cc in gcc clang; do
    if ! command -v "$cc" >/dev/null 2>&1; then
        continue
    fi
    echo ""
    echo "=== Default config (builtin double, OSQP_USE_LONG=ON, -O3 -fPIC) | $cc ($($cc --version | head -1)) ==="
    "$cc" -O3 -fPIC -std=c11 -fno-fast-math "${COMMON_INC[@]}" \
        -I"$BUILD_ROOT/cfg_default/include/public" \
        "$RATTLE_OPT_DIR/harness/bench_rattle_ffi.c" "$BUILD_ROOT/csc_math_upstream.c" \
        "${PROB_SRCS[@]}" -lm -o "$BUILD_ROOT/bench_up_$cc"

    "$cc" -O3 -fPIC -std=c11 -fno-fast-math -DWITH_RATTLE_FFI "${COMMON_INC[@]}" \
        -I"$BUILD_ROOT/cfg_default/include/public" -I"$RATTLE_OPT_DIR/include" \
        "$RATTLE_OPT_DIR/harness/bench_rattle_ffi.c" "$BUILD_ROOT/csc_math_backport.c" \
        "${PROB_SRCS[@]}" -L"$RATTLE_OPT_DIR/build" -Wl,-rpath,"$RATTLE_OPT_DIR/build" \
        -losqp_rattle -lm -o "$BUILD_ROOT/bench_bp_$cc"

    OUT_FILE="$BUILD_ROOT/results_${cc}.txt"
    {
        taskset -c 0 "$BUILD_ROOT/bench_up_$cc" upstream-shipped "$ROUNDS"
        taskset -c 0 "$BUILD_ROOT/bench_bp_$cc" native-backport  "$ROUNDS"
        if [ "$cc" = "gcc" ]; then
            taskset -c 0 "$BUILD_ROOT/bench_bp_$cc" rattle-base "$ROUNDS"
            taskset -c 0 "$BUILD_ROOT/bench_bp_$cc" rattle-opt  "$ROUNDS"
        fi
    } | tee "$OUT_FILE"

    python3 - "$OUT_FILE" <<'PY'
import re, sys
data = {}
order = []
for line in open(sys.argv[1]):
    m = re.match(r'^(\S+)\s+(\S+)\s+nnz=\s*(\d+)\s+median=\s*([0-9.]+)\s+ns', line.strip())
    if m:
        arm, wl, nnz, ns = m.group(1), m.group(2), int(m.group(3)), float(m.group(4))
        data.setdefault(wl, {})[arm] = ns
        if wl not in order:
            order.append(wl)
print("\nSummary speedups vs upstream-shipped:")
has_rattle = any("rattle-opt" in data[w] for w in order)
if has_rattle:
    print(f"  {'Workload':26s} {'upstream':>9s} {'backport':>9s} {'bp/up':>7s} {'r-base':>9s} {'r-opt':>9s} {'ro/up':>7s}")
    for w in order:
        d = data[w]
        u, b = d["upstream-shipped"], d["native-backport"]
        rb, ro = d["rattle-base"], d["rattle-opt"]
        print(f"  {w:26s} {u:8.1f}ns {b:8.1f}ns {u/b:6.2f}x {rb:8.1f}ns {ro:8.1f}ns {u/ro:6.2f}x")
else:
    print(f"  {'Workload':26s} {'upstream':>9s} {'backport':>9s} {'bp/up':>7s}")
    for w in order:
        d = data[w]
        u, b = d["upstream-shipped"], d["native-backport"]
        print(f"  {w:26s} {u:8.1f}ns {b:8.1f}ns {u/b:6.2f}x")
PY
done

echo ""
echo "=== Single-precision config (OSQP_USE_FLOAT=ON, -O3 -fPIC) | gcc ==="
cat <<'EOF' > "$BUILD_ROOT/bench_float.c"
#define _POSIX_C_SOURCE 200809L
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include "osqp.h"
#include "csc_math.h"

static double now_ns(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec * 1e9 + (double)ts.tv_nsec;
}
static int cmp_d(const void* a, const void* b) {
    double da = *(const double*)a, db = *(const double*)b;
    return (da > db) - (da < db);
}
static OSQPCscMatrix make_synth(OSQPInt m, OSQPInt n, OSQPInt nnz_col) {
    OSQPCscMatrix M;
    OSQPInt nnz = n * nnz_col, j, t;
    uint64_t rng = 0x123456789abcdef0ULL;
    M.m = m; M.n = n; M.nzmax = nnz; M.nz = -1; M.owned = 0;
    M.p = (OSQPInt*)malloc((size_t)(n + 1) * sizeof(OSQPInt));
    M.i = (OSQPInt*)malloc((size_t)nnz * sizeof(OSQPInt));
    M.x = (OSQPFloat*)malloc((size_t)nnz * sizeof(OSQPFloat));
    for (j = 0; j < n; j++) {
        M.p[j] = j * nnz_col;
        for (t = 0; t < nnz_col; t++) {
            uint64_t r;
            rng ^= rng >> 12; rng ^= rng << 25; rng ^= rng >> 27;
            r = rng * 2685821657736338717ULL;
            M.i[j * nnz_col + t] = (OSQPInt)(r % (uint64_t)m);
            M.x[j * nnz_col + t] = (OSQPFloat)(((double)(r & 0xffff) / 32768.0) - 1.0);
        }
    }
    M.p[n] = nnz;
    return M;
}
static void run_f(const char* arm, const char* w, const OSQPCscMatrix* A, int rounds, int iters) {
    OSQPFloat* x = (OSQPFloat*)malloc((size_t)A->m * sizeof(OSQPFloat));
    OSQPFloat* y = (OSQPFloat*)malloc((size_t)A->n * sizeof(OSQPFloat));
    double* s = (double*)malloc((size_t)rounds * sizeof(double));
    for (OSQPInt i = 0; i < A->m; i++) x[i] = (OSQPFloat)sin((double)(i + 1) * 0.37);
    for (OSQPInt j = 0; j < A->n; j++) y[j] = (OSQPFloat)cos((double)(j + 1) * 0.19);
    for (int k = 0; k < 5; k++) csc_Atxpy(A, x, y, 1.0f, 0.0f);
    volatile float sink = 0.0f;
    for (int r = 0; r < rounds; r++) {
        double t0 = now_ns();
        for (int it = 0; it < iters; it++) csc_Atxpy(A, x, y, 1.0f, 0.0f);
        double t1 = now_ns();
        s[r] = (t1 - t0) / (double)iters;
        sink += y[0];
    }
    (void)sink;
    qsort(s, (size_t)rounds, sizeof(double), cmp_d);
    printf("%-18s %-22s median=%8.1f ns\n", arm, w, s[rounds / 2]);
    free(x); free(y); free(s);
}
int main(int argc, char** argv) {
    const char* arm = (argc > 1) ? argv[1] : "c";
    int rounds = (argc > 2) ? atoi(argv[2]) : 25;
    OSQPCscMatrix s16 = make_synth(2000, 1000, 16);
    OSQPCscMatrix s64 = make_synth(1000,  500, 64);
    run_f(arm, "float_16nnz(a=1,b=0)", &s16, rounds, 500);
    run_f(arm, "float_64nnz(a=1,b=0)", &s64, rounds, 200);
    free(s16.p); free(s16.i); free(s16.x);
    free(s64.p); free(s64.i); free(s64.x);
    return 0;
}
EOF
gcc -O3 -fPIC -std=c11 -fno-fast-math "${COMMON_INC[@]}" -I"$BUILD_ROOT/cfg_float/include/public" \
    "$BUILD_ROOT/bench_float.c" "$BUILD_ROOT/csc_math_upstream.c" -lm -o "$BUILD_ROOT/bench_float_up"
gcc -O3 -fPIC -std=c11 -fno-fast-math "${COMMON_INC[@]}" -I"$BUILD_ROOT/cfg_float/include/public" \
    "$BUILD_ROOT/bench_float.c" "$BUILD_ROOT/csc_math_backport.c" -lm -o "$BUILD_ROOT/bench_float_bp"
taskset -c 0 "$BUILD_ROOT/bench_float_up" upstream-float "$ROUNDS"
taskset -c 0 "$BUILD_ROOT/bench_float_bp" backport-float "$ROUNDS"
