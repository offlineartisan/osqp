# Flow Ledger — `osqp/osqp` (`csc_Atxpy`)

## 1. Session & Policy Audit (Step 1)

- **Date:** 2026-12-25
- **Repo:** `osqp/osqp` (`upstream/master` = `1572ae068e9ce9ca723cf8223548ade1ff7acc29`)
- **Clean PR topic branch:** `perf/csc-atxpy-accumulator` (`e2b618127d7ad2074a313ea4cb89c6c8d8433ae1`)
- **Host:** Linux x86-64, AMD Ryzen 9 7900X3D 12-Core Processor (AVX2 + FMA + AVX-512)
- **Compilers & Tools:**
  - GCC `16.2.1 20260810`
  - Clang `23.1.5`
  - Zig `0.17.1` (`zig cc -target aarch64-linux-musl`)
  - QEMU `qemu-aarch64-static` `11.1.3`
  - Bazel `8.4.2`
- **License:** Apache-2.0 (root `LICENSE`, `NOTICE`; zero copyleft in touched files). `rattle-opt` is permissive and kept local on branch `rattle-opt`.
- **AI policy:** None stated.
- **Issue-first rule:** None.
- **Base branch:** `master` (`upstream/master`).
- **Open/recent PR conflicts on `algebra/_common/csc_math.c`:** None (verified across last 50 PRs via `gh pr list`).
- **Upstream unit test note:** `OSQP_BUILD_UNITTESTS=ON` requires Python `scipy >= 0.17.0` for `tests/generate_tests_data.py`, which is not installed on this host (`numpy 2.5.5` is present). Verified via `osqp_demo` (all 7 valid problems), `osqp_simple_demo`, embedded modes 1 & 2, standalone C unit/regression suite, and a Catch2-compatible harness executing the newly added `TEST_CASE` in `tests/lin_alg/test_mat_vec.cpp`.
- **Jev proof match:** Attempted `jev_proof_match.py match algebra/_common/csc_math.c`; script failed locally parsing `dsp_core` (`failed to locate body for pub fn load_f64x4`). Inspected `$RATTLE_DSP/proofs/dsp_core/` directly and reused:
  - `dsp_core::valid_csr`, `dsp_core::u32_at`
  - `dsp_core::fir_mac64`, `dsp_core::fir_mac_fma64`, `dsp_core::fir_mac_fma_f64x4`, `dsp_core::dot4_fma64`, `dsp_core::load_f64x4`
  - `dsp_core::dot_seq_q`, `dsp_core::dot_lane4_q`, `Rattle.dsp_core.specs.Lemmas.DotAlgebra.dot_4way_eq_seq_q`
  - `Rattle.dsp_core.specs.Lemmas.Canon.canon`
- **Upstream codegen diagnosis (`objdump -d` on default `-O3 -fPIC` GCC 16.2.1):**
  - Inner loop of `csc_Atxpy` emits `movsd %xmm1, (%rcx)` writing `y[j]` to memory on every nonzero, paired with a 4-cycle serial FP add/sub dependency chain and a separate `vec_set_scalar` pass over `y` when `beta == 0`.
- **1-way hoisting vs 4-way unrolling decision:**
  - 1-way hoisted accumulator (`Regime B`, `0 ULP` for `alpha=±1`) only reached `1.04x–1.05x` on 64–128 nnz/col matrices due to the serial FP recurrence chain.
  - 4-way striped hoisted accumulator (`Regime C`, algebraically equivalent over $\mathbb{Q}$ via `dsp_core::dot_4way_eq_seq_q`) broke the serial recurrence chain, enabled SSE2 `mulpd`/`addpd` auto-vectorization under OSQP's default x86-64 `-O3 -fPIC` flags, and delivered `1.16x–1.85x` (GCC) and `1.41x–1.98x` (Clang) on real OSQP matrices (`largeqp`, `primalc1`) and sparse QP matrices (`4..128` nnz/col).

## 2. Rattle Proofs & Direct C FFI (`stage: rattle-base` & `stage: rattle-opt`)

- **Proved crates (`#![targets("x86_64-linux")]`, `#![total]`, `proved = True`, 0 axioms, Trust Tier 1 for `.so` FFI boundary / Tier 2 for pure Rattle library targets):**
  - `@rattle_dsp_proofs//dsp_core:dsp_core_test` — **PASS** (`0` axioms)
  - `//base:osqp_base` / `//base:osqp_base_test` — **PASS** (`0` axioms): proves `scale_y_base`, `col_acc_pos_base`, `col_acc_neg_base`, `col_acc_gen_base`, `csc_atxpy_base` under `dsp_core::valid_csr`, exact IEEE-754 `col_acc_{pos,neg,gen}64` contracts, plus `osqp_alpha_scale_q` over $\mathbb{Q}$.
  - `//opt:osqp_opt` / `//opt:osqp_opt_test` — **PASS** (`0` axioms): proves `col_dot_opt` (reusing `load_f64x4`, `dot4_fma64`, `fir_mac_fma_f64x4`, `fir_mac_fma64`) against exact `col_dot_opt_ieee` and `csc_atxpy_opt` under `dsp_core::valid_csr`, plus `osqp_col_4way_with_tail_q` (directly reusing `dot_4way_eq_seq_q`) and `osqp_col_dot4_eq_seq_q` over $\mathbb{Q}$.
  - `//:osqp_bridge` & `//:libosqp_rattle.so` (`rattle_join(o3 = True, whole_program = True)`) — **BUILT** (`0` axioms).
- **Zero-axiom audit:** PASS across `rattle_opt/` and `proofs/dsp_core/`.
- **`dup_scan.py --min 2 --extra rattle_opt`:** PASS (`0` duplicates of `dsp_core`).
- **Disassembly audit (`objdump -d rattle_opt/bazel-bin/libosqp_rattle.so`):**
  - `osqp_base::csc_atxpy_base`: `0` `ud2` traps.
  - `osqp_opt::csc_atxpy_opt`: `0` `ud2` traps; emits packed `vfmadd231pd` and fused scalar `vfmadd231sd` instructions.
- **Rattle planted-bug checks:**
  1. `base/src/lib.rt` (`col_acc_pos_base`: `fir_mac64` -> `sub64`): **REFUSED** by `bazel test //base:osqp_base_test`, restored.
  2. `opt/src/lib.rt` (`col_dot_opt`: `add64(lanes[2], lanes[3])` -> `add64(lanes[1], lanes[3])`): **REFUSED** by `bazel test //opt:osqp_opt_test`, restored.
- **Direct C FFI parity (`rattle_opt/harness/test_rattle_ffi.c`, `-ffp-contract=off`, 11,167 output elements across edge matrices, column lengths `0..17`, all 7 OSQP demo matrices, and synthetic 16/64 nnz/col matrices):**
  - Unmodified upstream C vs `rattle-base`: **0 / 11,167 diffs** (`0 ULP`, `max_abs = 0.000e+00`).
  - Unmodified upstream C vs `rattle-opt`: `4,991 / 11,167` diffs, `max_abs = 1.455e-11` (`rattle-opt` closer to 80-bit `long double` on `3,008` elements, farther on `1,979`).
  - Native backport vs `rattle-base` (`upstream` oracle): `4,864 / 11,167` diffs, `max_abs = 1.455e-11` (native backport closer to 80-bit `long double` on **2,790** elements, farther on **2,071**).
  - Worst individual case (`primalc1`, col 10): `C_backport = 50568.460429903113`, `rattle-base (upstream) = 50568.460429903098`, `rattle-opt = 50568.460429903113`, `long double ref = 50568.4604299031038472` (relative error `1.8e-16`, ~1–2 ULP).

## 3. Native C Backport & Multi-Target Verification (`stage: backport`)

### Optimization triage
- **Bucket A (backported to C89 `algebra/_common/csc_math.c`):**
  - Hoist `y[j]` accumulator out of inner loop into local registers (eliminating per-nonzero `movsd %xmm1, (%rcx)` store).
  - 4-way striped unrolled column dot accumulation (`s0..s3`, combined `(s0 + s1) + (s2 + s3)` + scalar remainder) for columns with `>= 4` nonzeros; direct scalar loop for `< 4` nonzeros.
  - Fused `beta == 0 && alpha == 1` fast path (`y[j] = sum`, avoiding a redundant `vec_set_scalar` pass over `y`).
  - Hoist general `alpha` multiplication out of the inner column loop (`y[j] += alpha * sum`).
- **Bucket B (Rattle-only, not forced into C89 upstream):**
  - Proof-discharged bounds-check elimination under `dsp_core::valid_csr`.
  - Explicit AVX2 `f64x4` `vfmadd231pd` intrinsics (upstream `algebra/_common/` is portable C89 without SIMD intrinsics).
  - Formal machine-code refinement verdict (`x86-model`).

### Verification Matrix

| Check / Target | Configuration | Status | Result |
|---|---|---|---|
| Default Release (GCC 16.2.1) | `builtin`, double, `OSQP_USE_LONG=ON`, `-O3 -fPIC` | **Run** | `osqp_demo` (7 problems incl. `primalc1` 557,850 iters) + `osqp_simple_demo` identical status/iters/obj |
| Default Release (Clang 23.1.5) | `builtin`, double, `OSQP_USE_LONG=ON`, `-O3 -fPIC` | **Run** | `osqp_demo` (7 problems incl. `primalc1`) identical status/iters/obj |
| Single precision (`OSQP_USE_FLOAT=ON`) | GCC 16.2.1, `-O3 -fPIC` | **Run** | `osqp_simple_demo` PASS; standalone float unit test `6,600` elems `max_rel_vs_ld=2.875e-06` |
| 32-bit index (`OSQP_USE_LONG=OFF`) | GCC 16.2.1, `-O3 -fPIC` | **Run** | `osqp_demo largeqp` PASS |
| Embedded modes 1 & 2 (double + float) | `OSQP_EMBEDDED_MODE=1,2`, `OSQP_ENABLE_DERIVATIVES=OFF` | **Run (compiled)** | All 4 static libs build cleanly |
| Strict C89 warning gate | `gcc` & `clang` `-O3 -std=gnu89 -Wall -Wextra -Wshadow -Werror` | **Run (compiled)** | 0 warnings on double & float (`csc_Atxpy` also 0 `-Wdouble-promotion` warnings) |
| Catch2 unit test (`tests/lin_alg/test_mat_vec.cpp`) | `g++ -O2 -std=c++14` via Catch2 shim against `libosqpstatic.a` | **Run** | New `TEST_CASE` (len `0..17`, 16 `(alpha, beta)` combos) PASS |
| ASan + UBSan | `-fsanitize=address,undefined -fno-sanitize-recover=all` | **Run** | `osqp_demo` (6 problems), `osqp_simple_demo`, and 11,167-elem standalone unit test PASS |
| Stack usage audit | `gcc -O3 -fPIC -fstack-usage` | **Run** | `csc_Atxpy`: `80 B -> 96 B` (`+16 B`, static; well below 4 KB / 32 KB limits) |
| ARM64 emulated (`default`, FP contraction ON) | `zig cc -target aarch64-linux-musl -O3` + `qemu-aarch64-static` | **Run (emulated, correctness only)** | `11,167` elems PASS, `max_rel_vs_ld=3.248e-15`, `5,129` bit-diffs vs upstream, `max_abs=2.183e-11` |
| ARM64 emulated (`-ffp-contract=off`) | `zig cc -target aarch64-linux-musl -O3 -ffp-contract=off` + `qemu-aarch64-static` | **Run (emulated, correctness only)** | `11,167` elems PASS, `max_rel_vs_ld=2.489e-15`, `4,873` bit-diffs vs upstream, `max_abs=1.455e-11` |
| Real ARM64 / macOS hardware | — | **Not tested** | No linked ARM/macOS hardware in this run |
| MKL / CUDA backends | — | **Not tested** | Bypass `algebra/_common/csc_math.c` |

### Native planted-bug checks (all 6 caught RED in both standalone unit test and Catch2 `test_mat_vec.cpp`)
1. Drop `s3` in `((s0) + (s1)) + ((s2) + (s3))` -> RED, restored.
2. Zero out tail loop accumulation `(sum) += (OSQPFloat)0.0` -> RED, restored.
3. Flip `alpha == -1` branch `y[j] -= sum` -> `y[j] += sum` -> RED, restored.
4. Drop `alpha` multiply in general branch `y[j] += sum` -> RED, restored.
5. Flip `(beta == 0, alpha == 1)` fast path `y[j] = -sum` -> RED, restored.
6. Corrupt `alpha == 0` early-return `beta == -1` branch (`vec_negate` -> `vec_set_scalar`) -> RED, restored.

### Pinned CPU-0 4-Arm Benchmark (`rattle_opt/scripts/bench.sh`, 25 rounds, `taskset -c 0`)
**Machine:** Linux x86-64, AMD Ryzen 9 7900X3D 12-Core Processor  
**Default configuration:** `OSQP_ALGEBRA_BACKEND=builtin`, `OSQP_USE_FLOAT=OFF` (double), `OSQP_USE_LONG=ON` (64-bit `OSQPInt`), `-O3 -fPIC`

#### GCC 16.2.1 (`-O3 -fPIC`)
| Workload | nnz | `upstream-shipped` | `native-backport` | Backport speedup | `rattle-base` (FFI) | `rattle-opt` (FFI) | Rattle-opt speedup |
|---|---:|---:|---:|---:|---:|---:|---:|
| `cvxqp2_s(a=1,b=0)` | 174 | 112.9 ns | 84.5 ns | **1.34x** | 128.0 ns | 145.2 ns | 0.78x (FFI overhead) |
| `largeqp(a=1,b=0)` | 1,770 | 857.2 ns | 549.6 ns | **1.56x** | 573.5 ns | 561.5 ns | 1.53x |
| `primalc1(a=1,b=0)` | 2,300 | 1200.9 ns | 806.4 ns | **1.49x** | 781.9 ns | 842.7 ns | 1.43x |
| `synth_4nnz(a=1,b=0)` | 8,000 | 4743.3 ns | 4089.5 ns | **1.16x** | 3714.3 ns | 2813.5 ns | 1.69x |
| `synth_16nnz(a=1,b=0)` | 16,000 | 6434.7 ns | 4854.9 ns | **1.33x** | 5123.2 ns | 4717.0 ns | 1.36x |
| `synth_16nnz(a=-1,b=1)` | 16,000 | 6298.6 ns | 4789.9 ns | **1.31x** | 5071.8 ns | 4641.0 ns | 1.36x |
| `synth_64nnz(a=1,b=0)` | 32,000 | 13010.1 ns | 7321.9 ns | **1.78x** | 12137.8 ns | 7707.8 ns | 1.69x |
| `synth_64nnz(a=2.5,b=.5)` | 32,000 | 13860.9 ns | 7476.5 ns | **1.85x** | 11944.5 ns | 7773.3 ns | 1.78x |
| `synth_128nnz(a=1,b=0)` | 64,000 | 31721.2 ns | 17210.5 ns | **1.84x** | 26861.2 ns | 15582.5 ns | 2.04x |

*Note on `rattle-opt` vs `native-backport` gap:* On `synth_4nnz` (`2813.5 ns` vs `4089.5 ns`) and `synth_128nnz` (`15582.5 ns` vs `17210.5 ns`), `rattle-opt` uses explicit AVX2 `f64x4` + FMA (`vfmadd231pd`/`vfmadd231sd`) and `u32` indices, whereas `native-backport` targets portable C89 SSE2 (`mulpd`/`addpd`) with 64-bit `OSQPInt` indices. On `largeqp`, `primalc1`, and `synth_64nnz`, `native-backport` matches or beats `rattle-opt` due to zero FFI boundary overhead.

#### Clang 23.1.5 (`-O3 -fPIC`)
| Workload | nnz | `upstream-shipped` | `native-backport` | Backport speedup |
|---|---:|---:|---:|---:|
| `cvxqp2_s(a=1,b=0)` | 174 | 100.0 ns | 109.3 ns | 0.91x (+9.3 ns on 1.74 nnz/col) |
| `largeqp(a=1,b=0)` | 1,770 | 638.3 ns | 452.6 ns | **1.41x** |
| `primalc1(a=1,b=0)` | 2,300 | 950.2 ns | 643.9 ns | **1.48x** |
| `synth_4nnz(a=1,b=0)` | 8,000 | 4752.7 ns | 3071.3 ns | **1.55x** |
| `synth_16nnz(a=1,b=0)` | 16,000 | 5943.4 ns | 3867.4 ns | **1.54x** |
| `synth_16nnz(a=-1,b=1)` | 16,000 | 5858.0 ns | 3885.1 ns | **1.51x** |
| `synth_64nnz(a=1,b=0)` | 32,000 | 12863.9 ns | 7107.3 ns | **1.81x** |
| `synth_64nnz(a=2.5,b=.5)` | 32,000 | 13815.5 ns | 7177.0 ns | **1.92x** |
| `synth_128nnz(a=1,b=0)` | 64,000 | 31735.5 ns | 16007.3 ns | **1.98x** |

#### Single-precision (`OSQP_USE_FLOAT=ON`, GCC 16.2.1, `-O3 -fPIC`)
| Workload | `upstream-float` | `backport-float` | Speedup |
|---|---:|---:|---:|
| `float_16nnz(a=1,b=0)` | 7758.8 ns | 4445.8 ns | **1.75x** |
| `float_64nnz(a=1,b=0)` | 12850.4 ns | 8021.8 ns | **1.60x** |

### Complete Cost (GCC 16.2.1 `-O3 -fPIC`, minimal linked program calling `csc_Atxpy`)
- **Linked `.text` size (`size`):** `6,406 B -> 8,242 B` (`+1,836 B`; `csc_Atxpy` symbol `631 B -> 2,421 B`, `+1,790 B`)
- **Runtime helpers (`nm -u` diff):** `0` new symbols
- **Stack frame (`-fstack-usage`):** `80 B -> 96 B` (`+16 B`, static)
- **Maintenance:** `+79/-28` lines in `algebra/_common/csc_math.c` (one local C89 helper macro `#undef`'d immediately after `csc_Atxpy`, zero new options or target-specific branches), `+75` lines in `tests/lin_alg/test_mat_vec.cpp`.
