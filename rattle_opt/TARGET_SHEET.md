# Target Sheet — `osqp/osqp` (`csc_Atxpy`)

## 1. Repository & Upstream Policy

- **Upstream repository:** `https://github.com/osqp/osqp`
- **Fork repository:** `https://github.com/offlineartisan/osqp`
- **Base / integration branch:** `master` (`upstream/master` at `1572ae06`, verified via `git branch -r` and `.github/workflows/algebra-builtin.yml`)
- **License & copyleft boundary:**
  - Root `LICENSE`: **Apache-2.0**
  - `NOTICE`: OSQP (Apache-2.0), bundled QDLDL (Apache-2.0), bundled AMD (BSD-3-Clause)
  - Target file `algebra/_common/csc_math.c` and header `algebra/_common/csc_math.h`: covered by repo-root **Apache-2.0** (zero copyleft)
  - `rattle-opt` branch status: permissive (Apache-2.0); kept strictly local on branch `rattle-opt` and never leaked onto PR topic branches.
- **AI policy:** None stated in `README.md`, `docs/`, or `.github/`.
- **Issue-first policy:** None (`README.md` welcomes bug reports, feature requests, and PRs directly).
- **Formatter & style rules:**
  - `.editorconfig`: `charset = utf-8`, `indent_style = space`, `indent_size = 2`, `end_of_line = lf`, `trim_trailing_whitespace = true` for `*.{c,h,cpp,hpp}`.
  - No `.clang-format` in repository.
  - `.pre-commit-config.yaml`: `check-yaml` only.
- **Coding conventions (from `algebra/_common/csc_math.c` & `CMakeLists.txt`):**
  - **C89 compliance required** for embedded/codegen builds (`CMakeLists.txt:185`: *"our embedded code must be C89 compliant"*). All local variables must be declared at the top of their block; avoid C99 `for`-loop declarations, `restrict`, `inline`, and architecture-specific SIMD intrinsics in `algebra/_common/csc_math.c`.
  - Uses `OSQPInt` (`long long` if `OSQP_USE_LONG`, else `int`) and `OSQPFloat` (`float` if `OSQP_USE_FLOAT`, else `double`).
  - `algebra/_common/csc_math.c` is copied verbatim into `codegen_src/src/` when `OSQP_CODEGEN=ON`.
- **Work in flight (queried via `gh pr list --repo osqp/osqp --state all --limit 50`):**
  - **0 open or recent PRs touch `algebra/_common/csc_math.c`.**
  - Open PRs `#812` (`algebra/builtin/matrix.c`, `algebra/mkl/matrix.c`) and `#813` (`src/auxil.c`) touch different files and have no conflict with `csc_Atxpy` in `algebra/_common/csc_math.c`.

## 2. Intended Execution Environments & Build Matrix

| Target / Preset | Hot-Path Backend | Compiler / Arch | Default FP Contraction | Stack Constraints | Verification Method |
|---|---|---|---|---|---|
| Default Release (`builtin-double`) | `builtin` (`csc_math.c`) | GCC 16.2.1 / Clang 23.1.5, x86-64 Linux (`-O3 -fPIC`) | Off (SSE2 baseline, no `-mfma`) | Desktop/server stack | **Run (native)** |
| Single-precision (`builtin-float`, `OSQP_USE_FLOAT=ON`) | `builtin` (`csc_math.c`) | GCC 16.2.1 / Clang 23.1.5, x86-64 Linux | Off (SSE2 baseline) | Desktop/server stack | **Run (native)** |
| 32-bit index (`OSQP_USE_LONG=OFF`) | `builtin` (`csc_math.c`) | GCC 16.2.1 / Clang 23.1.5, x86-64 Linux | Off | Desktop/server stack | **Run (native)** |
| Embedded Mode 1 & 2 (`OSQP_EMBEDDED_MODE=1,2`) | `builtin` (`csc_math.c`, C89, `OSQP_USE_LONG=OFF`) | GCC 16.2.1 (`-O3`, plus `-std=gnu89` / C89 check) | Off | Small MCU SRAM; keep frame tiny (< 256 B) | **Run (native compile + static link test)** |
| ASan + UBSan (`-fsanitize=address,undefined`) | `builtin` (`csc_math.c`) | GCC 16.2.1, x86-64 Linux | Off | Desktop | **Run (native)** |
| ARM64 Linux / Apple Silicon proxy | `builtin` (`csc_math.c`) | `zig cc -target aarch64-linux-musl -O3` | **ON by default** (tested both default and `-ffp-contract=off`) | Standard | **Run (emulated via `qemu-aarch64-static`, correctness/FP only; no speed claims)** |
| Real macOS / ARM64 hardware | `builtin` (`csc_math.c`) | Apple Clang / GCC arm64 | ON by default | Standard | **Not tested** (no linked hardware in this subagent run) |
| MKL (`OSQP_ALGEBRA_BACKEND=mkl`) | `algebra/mkl/matrix.c` (`mkl_sparse_d_mv`) | x86-64 | N/A | N/A | **Not tested** (bypasses `csc_Atxpy`) |
| CUDA (`OSQP_ALGEBRA_BACKEND=cuda`) | `algebra/cuda/matrix.cu` (`cusparseSpMV`) | nvcc | N/A | N/A | **Not tested** (bypasses `csc_Atxpy`) |

## 3. Configuration Options

| Option | Default | Effect on output | Effect on speed or memory | Upstream tests that build it |
|---|---|---|---|---|
| `OSQP_ALGEBRA_BACKEND` | `builtin` | Selects `builtin` / `mkl` / `cuda` SpMV | `builtin` runs `csc_Atxpy` on CPU | `algebra-builtin.yml` (default) |
| `OSQP_USE_FLOAT` | `OFF` (double) | `float` (binary32) vs `double` (binary64) | 2x smaller arrays, faster memory traffic | `algebra-builtin.yml` (`ON` and `OFF`), `embedded.yaml` |
| `OSQP_USE_LONG` | `ON` (64-bit `long long` on 64-bit) | `OSQPInt` width (`int` when `OFF` or embedded) | 2x smaller index arrays when `OFF` | `algebra-builtin.yml` (`ON` and `OFF`), `embedded.yaml` (`OFF`) |
| `OSQP_EMBEDDED_MODE` | unset (`OFF`) | Disables malloc/printing/timing/interrupts; forces C89 & `OSQP_USE_LONG=OFF` | Static allocation only | `embedded.yaml` (modes `1` and `2`, float `ON`/`OFF`) |
| `OSQP_CODEGEN` | `ON` (non-embedded builtin) | Copies `csc_math.c` into `codegen_src/src/` | None on runtime | `algebra-builtin.yml`, `codegen.yaml` |
| `OSQP_BUILD_UNITTESTS` | `OFF` | Enables Catch2 suite (requires Python `scipy` for codegen; not installed on host) | Build only | `algebra-builtin.yml` |
| `OSQP_ASAN` | `OFF` | Enables AddressSanitizer | Slower instrumentation | `CMakePresets.json` (`*-debug`) |

**Default configuration (tested and benchmarked first):**
`cmake -S . -B build -DCMAKE_BUILD_TYPE=Release` (`OSQP_ALGEBRA_BACKEND=builtin`, `OSQP_USE_FLOAT=OFF`, `OSQP_USE_LONG=ON`, `OSQP_EMBEDDED_MODE` unset, compiler flags `-O3 -fPIC`).

## 4. Shipped-Build Impact Truth Table

| Target / Call Site | Executes `algebra/_common/csc_math.c:csc_Atxpy`? | Notes |
|---|---|---|
| `builtin` algebra (`OSQPMatrix_Atxpy`, `A->symmetry == NONE`) | **YES** | Reached from `src/auxil.c:394` (`compute_dual_res`, `alpha=1, beta=0`), `src/auxil.c:497` (`is_primal_infeasible`, `alpha=1, beta=0`), `src/polish.c:224` (`polish`, `alpha=-1, beta=1`), and `algebra/_common/reduced_kkt.c:23,64` (`alpha=1, beta=1`). |
| `builtin` embedded mode 1 & 2 / codegen | **YES** | `csc_math.c` is compiled directly into embedded static library. |
| `builtin` symmetric (`A->symmetry == TRIU`) | **NO** | Dispatches to `csc_Axpy_sym_triu`. |
| `mkl` algebra | **NO** | Dispatches to `algebra/mkl/matrix.c` (`mkl_sparse_d_mv`). |
| `cuda` algebra | **NO** | Dispatches to `algebra/cuda/matrix.cu` (`cusparseSpMV`). |

## 5. Numerical & Cross-Backend API Contract

- **Two references:**
  1. **Previous implementation (compatibility):** Unmodified upstream `csc_Atxpy` (`1572ae06`), which evaluates `y[j] = beta * y[j]` then sequentially adds/subtracts `Ax[k] * x[Ai[k]]` (or `alpha * Ax[k] * x[Ai[k]]`) into `y[j]` for `k = Ap[j] .. Ap[j+1]-1`.
  2. **Independent reference (accuracy):** Exact extended-precision (`long double` / 80-bit x87 on x86-64 and Python `fractions.Fraction` exact rational arithmetic in offline oracle checks) computation of $\beta y_j + \alpha \sum_{k=A_p[j]}^{A_p[j+1]-1} A_x[k]\, x[A_i[k]]$.
- **Precision regime decision (1-way hoisting vs 4-way striped unrolling):**
  - **1-way hoisted accumulator** preserves exact IEEE-754 summation order (`Regime B`, `0 ULP` for `alpha == ±1`), eliminating only the per-nonzero store `movsd %xmm1, (%rcx)`, yielding only `1.04x–1.08x` on columns with `>= 64` nonzeros due to the 4-cycle serial `addsd` recurrence dependency chain.
  - **4-way striped unrolled hoisted accumulator + hoisted `alpha` multiply + fused `beta == 0, alpha == 1` fast path** breaks the serial FP latency chain (4 independent accumulators `s0..s3` combined as `(s0 + s1) + (s2 + s3)` plus scalar tail), enabling SSE2 `mulpd`/`addpd` auto-vectorization on default x86-64 builds and achieving **1.18x–1.74x** (GCC) and **1.34x–2.01x** (Clang) across real OSQP matrices (`largeqp`, `primalc1`) and sparse QP workloads (`4..128` nnz/col), with zero regressions on ultra-sparse matrices (`cvxqp2_s`).
  - **Contract:** **Regime C** — algebraically identical over $\mathbb{Q}$ (`dsp_core::dot_4way_eq_seq_q` proves `(dot_lane4_q x y 0 b + dot_lane4_q x y 1 b) + (dot_lane4_q x y 2 b + dot_lane4_q x y 3 b) ≡ dot_seq_q x y (b * 4)`), with `IsFinite`/`NotNan` and pairwise-like forward rounding error $\le \gamma_{\lceil L/4 \rceil + 3} \sum |A_x[k]\, x[A_i[k]]|$ (tighter worst-case bound than sequential summation for long columns). For columns with `< 4` nonzeros and `alpha == ±1`, outputs are bit-exact (`0 ULP`) against upstream under `-ffp-contract=off`.
- **Edge cases preserved:**
  - `An == 0` (no columns) or `Ap[An] == 0` (empty matrix) or `alpha == 0.0`: only applies `beta` scaling (`0 -> zero`, `1 -> noop`, `-1 -> negate`, else `y[j] *= beta`) and returns without dereferencing `Ai`/`Ax`/`x`.
  - Empty columns (`Ap[j] == Ap[j + 1]`): `y[j]` receives `beta * y[j]` (or `0.0` when `beta == 0`).
  - Column lengths `0..17` (all remainders mod 4, boundary at length 4).

## 6. Stack Frame Budget

- **Baseline `gcc -O3 -fPIC -fstack-usage` (`algebra/_common/csc_math.c`):**
  - `csc_Atxpy`: **80 bytes** (static)
  - `csc_Axpy`: 80 bytes, `csc_Axpy_sym_triu`: 80 bytes
- **Budget:** Hard fail if frame grows by `> 32 KB` or exceeds `4 KB` on any entry point; target `<= 128 bytes` for embedded MCU compatibility.

## 7. Role of Rattle on Each Target

- **x86-64 Linux (`rattle-opt` branch only):** Proved `#![total]`, `proved = True`, 0-axiom Rattle crates (`//base:osqp_base`, `//opt:osqp_opt`, `//:osqp_bridge`, `//:libosqp_rattle.so`) reusing `@rattle_dsp_proofs//dsp_core` (`valid_csr`, `u32_at`, `fir_mac64`, `dot_seq_q`, `dot_4way_eq_seq_q`, `dot4_fma64`, `load_f64x4`, `fir_mac_fma_f64x4`), serving as the formal mathematical specification & AVX2 performance ceiling via direct C FFI.
- **Native upstream PR (`perf/csc-atxpy-accumulator`):** Zero-Rattle, C89-compatible native C optimization in `algebra/_common/csc_math.c` + regression tests, portable across x86-64, ARM64, macOS, Windows/MSVC, and embedded MCUs.
