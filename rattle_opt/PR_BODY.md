> **AI disclosure:** AI agents wrote this patch, its tests and this description, working under my direction.

Users of OSQP's default built-in algebra get 1.3x to 1.9x faster `csc_Atxpy` (`y = alpha * A^T * x + beta * y`) on sparse matrices with at least 4 nonzeros per column. On OSQP's bundled `primalc1` and `largeqp` matrices, `csc_Atxpy` runs 1.49x to 1.56x faster under GCC 16.2.1 (`-O3 -fPIC`).

## What users get

Before this patch, `csc_Atxpy` updated `y[j]` through a pointer on every nonzero. GCC 16.2.1 emitted a memory store (`movsd %xmm1, (%rcx)`) inside the inner loop. Accumulation also followed a single serial chain. For `beta == 0`, the function ran an extra `vec_set_scalar` pass over `y`. In the general `alpha` branch, it multiplied by `alpha` on every nonzero.

This patch accumulates each column in four local registers for columns with at least 4 nonzeros. It removes the inner-loop store and breaks the serial dependency chain. It also fuses `beta == 0, alpha == 1` into a single pass and lifts general `alpha` scaling outside the inner loop. The code stays C89-compatible for embedded code generation.

All timings below are medians over 25 rounds after warm-up, pinned to CPU 0 (`taskset -c 0`). Host: AMD Ryzen 9 7900X3D, Linux x86-64. Build: default Release (`OSQP_ALGEBRA_BACKEND=builtin`, `OSQP_USE_FLOAT=OFF`, `OSQP_USE_LONG=ON`, `-O3 -fPIC`).

GCC 16.2.1 (`-O3 -fPIC`):

| Matrix (`alpha, beta`) | nnz | Before | After | Speedup |
|---|---:|---:|---:|---:|
| `cvxqp2_s` (`1, 0`) | 174 | 112.9 ns | 84.5 ns | 1.34x |
| `largeqp` (`1, 0`) | 1770 | 857.2 ns | 549.6 ns | 1.56x |
| `primalc1` (`1, 0`) | 2300 | 1200.9 ns | 806.4 ns | 1.49x |
| `4000x2000, 4/col` (`1, 0`) | 8000 | 4743.3 ns | 4089.5 ns | 1.16x |
| `2000x1000, 16/col` (`1, 0`) | 16000 | 6434.7 ns | 4854.9 ns | 1.33x |
| `2000x1000, 16/col` (`-1, 1`) | 16000 | 6298.6 ns | 4789.9 ns | 1.31x |
| `1000x500, 64/col` (`1, 0`) | 32000 | 13010.1 ns | 7321.9 ns | 1.78x |
| `1000x500, 64/col` (`2.5, 0.5`) | 32000 | 13860.9 ns | 7476.5 ns | 1.85x |
| `2000x500, 128/col` (`1, 0`) | 64000 | 31721.2 ns | 17210.5 ns | 1.84x |

Clang 23.1.5 (`-O3 -fPIC`):

| Matrix (`alpha, beta`) | nnz | Before | After | Speedup |
|---|---:|---:|---:|---:|
| `cvxqp2_s` (`1, 0`) | 174 | 100.0 ns | 109.3 ns | 0.91x |
| `largeqp` (`1, 0`) | 1770 | 638.3 ns | 452.6 ns | 1.41x |
| `primalc1` (`1, 0`) | 2300 | 950.2 ns | 643.9 ns | 1.48x |
| `4000x2000, 4/col` (`1, 0`) | 8000 | 4752.7 ns | 3071.3 ns | 1.55x |
| `2000x1000, 16/col` (`1, 0`) | 16000 | 5943.4 ns | 3867.4 ns | 1.54x |
| `2000x1000, 16/col` (`-1, 1`) | 16000 | 5858.0 ns | 3885.1 ns | 1.51x |
| `1000x500, 64/col` (`1, 0`) | 32000 | 12863.9 ns | 7107.3 ns | 1.81x |
| `1000x500, 64/col` (`2.5, 0.5`) | 32000 | 13815.5 ns | 7177.0 ns | 1.92x |
| `2000x500, 128/col` (`1, 0`) | 64000 | 31735.5 ns | 16007.3 ns | 1.98x |

Under `OSQP_USE_FLOAT=ON` (GCC 16.2.1 `-O3 -fPIC`), `csc_Atxpy` runs 1.75x faster on `2000x1000, 16/col` (7758.8 ns -> 4445.8 ns) and 1.60x faster on `1000x500, 64/col` (12850.4 ns -> 8021.8 ns). Under Clang 23.1.5, ultra-sparse `cvxqp2_s` (1.74 nnz/col average) is 9.3 ns slower (100.0 ns -> 109.3 ns) due to the `>= 4` length check.

**Who sees no change:** builds using the MKL (`algebra/mkl/matrix.c`) or CUDA (`algebra/cuda/matrix.cu`) backends. Calls on symmetric upper-triangular matrices (`A->symmetry == TRIU`) also see no change because they call `csc_Axpy_sym_triu`.

**Cost (GCC 16.2.1 `-O3 -fPIC`):**
- Linked `.text` size of a minimal caller: 6,406 B -> 8,242 B (+1,836 B). The `csc_Atxpy` symbol grows from 631 B to 2,421 B.
- Stack frame (`gcc -O3 -fPIC -fstack-usage`): 80 B -> 96 B (+16 B, static).
- Runtime helpers (`nm -u` diff): 0 new symbols.
- Code footprint: +79/-28 lines in `algebra/_common/csc_math.c` (one local C89 macro, `#undef`'d right after `csc_Atxpy`, no new options) and +75 lines in `tests/lin_alg/test_mat_vec.cpp`.

## What changed

- `algebra/_common/csc_math.c`: rewrote `csc_Atxpy` in C89 with 4-way register accumulation for columns with at least 4 nonzeros and a scalar path for shorter columns. Fused `beta == 0 && alpha == 1` and lifted general `alpha` multiplication out of the inner loop.
  - Reached through `OSQPMatrix_Atxpy` (`algebra/builtin/matrix.c`) from `compute_dual_res` (`src/auxil.c`), `is_primal_infeasible` (`src/auxil.c`), `polish` (`src/polish.c`), and `algebra/_common/reduced_kkt.c`.
- `tests/lin_alg/test_mat_vec.cpp`: added a Catch2 `TEST_CASE` sweeping column lengths 0 to 17 across all 16 combinations of `alpha` in `{0, 1, -1, 2.5}` and `beta` in `{0, 1, -1, 0.5}`.

## Testing

Four-way accumulation reassociates floating-point sums on columns with at least 4 nonzeros and lifts `alpha` scaling. Outputs therefore differ from sequential summation by rounding noise on long columns. Across 11,167 test elements under `-ffp-contract=off`, 4,864 elements differed from upstream with a max absolute delta of `1.455e-11`. The worst case was `primalc1` column 10: patched `50568.460429903113`, upstream `50568.460429903098`, 80-bit `long double` reference `50568.4604299031038472` (relative error `1.8e-16`). Against that `long double` reference, 2,790 outputs moved closer and 2,071 moved farther. All 7 bundled `osqp_demo` problems (including `primalc1` at 557,850 iterations) solve to the same status, iteration count, and objective.

Configurations covered:
- **Run (x86-64 Linux, GCC 16.2.1 & Clang 23.1.5):** default Release (`builtin`, double, `OSQP_USE_LONG=ON`) `osqp_demo` and `osqp_simple_demo`. Also ran `OSQP_USE_FLOAT=ON` (max relative error `2.875e-06` vs `long double` across 6,600 elements) and `OSQP_USE_LONG=OFF`.
- **Run (sanitizers & unit tests):** ASan + UBSan (`-fsanitize=address,undefined -fno-sanitize-recover=all`) passed on `osqp_demo`, `osqp_simple_demo`, and an 11,167-element standalone C suite. The new Catch2 `TEST_CASE` in `tests/lin_alg/test_mat_vec.cpp` passed against `libosqpstatic.a`. Full `OSQP_BUILD_UNITTESTS=ON` generation did not run because Python `scipy` is not installed on this host.
- **Compiled only (x86-64 Linux):** `OSQP_EMBEDDED_MODE=1` and `2` (double and float, `-DOSQP_ENABLE_DERIVATIVES=OFF`), plus strict C89 builds (`gcc`/`clang -O3 -std=gnu89 -Wall -Wextra -Wshadow -Werror`).
- **Run under emulation (`zig cc -target aarch64-linux-musl -O3` + `qemu-aarch64-static`, correctness only):** passed 11,167 elements with default FP contraction (`max_rel = 3.248e-15`, `max_abs = 2.183e-11` vs upstream) and `-ffp-contract=off` (`max_rel = 2.489e-15`, `max_abs = 1.455e-11`).
- **Not tested:** real ARM64, macOS, and Windows hardware, plus the MKL and CUDA backends.

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DOSQP_BUILD_UNITTESTS=OFF
cmake --build build -j
for p in default cvxqp2_s qptest hs21 hs35 primalc1 largeqp; do ./build/out/osqp_demo "$p"; done
./build/out/osqp_simple_demo
```

## Proof

> **Proof scope:** the proofs cover our separate Rattle kernels, not this patch.

Our separate Rattle kernels (`osqp_base::csc_atxpy_base` and `osqp_opt::csc_atxpy_opt` on local branch `rattle-opt`, not yet pushed) prove memory safety, termination, and exact IEEE-754 lane and tail accumulation under `dsp_core::valid_csr`. They also prove that 4-way striped column accumulation with tail and lifted `alpha` scaling equals the sequential dot product over Q (reusing `dsp_core::dot_4way_eq_seq_q`), with 0 axioms. Checked locally with `bazel test @rattle_dsp_proofs//dsp_core:dsp_core_test //base/... //opt/...`.
