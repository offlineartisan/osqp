# Flow Ledger — `osqp/osqp` (`csc_Atxpy`)

## 1. Session & Policy Audit (Step 1)

- **Date:** 2026-12-25
- **Repo:** `osqp/osqp` (`upstream/master` = `1572ae06`)
- **Host:** Linux x86-64, AMD Ryzen 9 7900X3D 12-Core Processor (AVX2 + FMA + AVX-512)
- **Compilers / Tools:**
  - GCC `16.2.1 20260810`
  - Clang `23.1.5`
  - Zig `0.17.1` (`zig cc -target aarch64-linux-musl`)
  - QEMU `qemu-aarch64-static` `11.1.3`
  - Bazel `8.4.2`
- **License:** Apache-2.0 (root `LICENSE`, `NOTICE`; zero copyleft in touched files). `rattle-opt` may remain local/private.
- **AI policy:** None stated.
- **Issue-first rule:** None.
- **Base branch:** `master` (`upstream/master`).
- **Open/recent PR conflicts on `algebra/_common/csc_math.c`:** None (verified across last 50 PRs via `gh pr list`).
- **Upstream unit test note:** `OSQP_BUILD_UNITTESTS=ON` requires Python `scipy` (`>= 0.17.0`) for `tests/generate_tests_data.py`, which is not installed on this host (`numpy 2.5.5` is present). `osqp_demo`, `osqp_simple_demo`, `osqp_codegen_demo`, embedded builds, and standalone C/Catch2-equivalent unit & regression tests run directly.
- **Jev proof match:** Attempted `jev_proof_match.py match algebra/_common/csc_math.c`; script failed locally parsing `dsp_core` (`failed to locate body for pub fn load_f64x4`). Inspected `$RATTLE_DSP/proofs/dsp_core/` directly (per `rattlecage/SKILL.md` §2.2) and matched:
  - `dsp_core::valid_csr`, `dsp_core::u32_at` (`specs/Csr.antt`)
  - `dsp_core::fir_mac64`, `dsp_core::fir_mac_fma64`, `dsp_core::fir_mac_fma_f64x4`, `dsp_core::dot4_fma64`, `dsp_core::dot_seq_q`, `dsp_core::dot_lane4_q` (`specs/Dot.antt`, `src/lib.rt`)
  - `dsp_core::load_f64x4` (`src/lib.rt`)
  - `Rattle.dsp_core.specs.Lemmas.DotAlgebra.dot_4way_eq_seq_q` (`lemmas/DotAlgebra.antt`)
- **Upstream codegen diagnosis (`objdump -d` on default `-O3 -fPIC` GCC 16.2.1 build):**
  - Inner loop of `csc_Atxpy` emits `movsd %xmm1, (%rcx)` storing `y[j]` to memory on **every single nonzero**, plus a 4-cycle serial FP add/sub dependency chain and an extra full pass over `y` (`vec_set_scalar`) when `beta == 0`.
- **Prototype 1-way vs 4-way experiment (`taskset -c 0`, 21 rounds, default `-O3 -fPIC`):**
  - 1-way hoisted accumulator (`h1f`, Regime B `0 ULP` for `alpha=±1`): `1.04x–1.43x` (GCC) / `1.03x–1.41x` (Clang); plateaus at `1.04x–1.05x` on longer columns (`64–128` nnz/col) due to serial FP add latency.
  - 4-way striped unrolled hoisted accumulator (`t4`, threshold `>= 4`, Regime C via `dot_4way_eq_seq_q`): `1.12x–1.74x` (GCC) / `1.34x–2.01x` (Clang) on `largeqp`, `primalc1`, and `4..128` nnz/col QPs, with GCC emitting SSE2 `mulpd`/`addpd` auto-vectorization even under default x86-64 flags.
  - **Decision:** Adopt 4-way striped hoisted accumulator (`Regime C`) for both `rattle_opt/opt/` and the C89 native backport, recording exact compatibility & independent-reference accuracy deltas.

## 2. Rattle Proofs & FFI (`stage: rattle-base` & `stage: rattle-opt`)

*(To be populated after Bazel proof checks, 0-axiom & `dup_scan.py` audits, planted-bug rejection, and direct FFI parity.)*

## 3. Native C Backport & Verification (`stage: backport`)

*(To be populated after implementing `perf/csc-atxpy-accumulator` and running full multi-target verification, sanitizers, stack audit, QEMU ARM64, planted-bug checks, and pinned CPU-0 benchmarks.)*
