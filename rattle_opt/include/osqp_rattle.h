/*------------------------------------------------------------------------------
 * osqp_rattle.h : C ABI header for proved Rattle OSQP `csc_Atxpy` kernels
 *
 * Links against `libosqp_rattle.so` built from `rattle_opt/` on x86-64 Linux.
 * Every slice parameter in Rattle (`&[u32]`, `&[f64]`, `&mut [f64]`) crosses
 * the C ABI as an explicit `(pointer, element_count)` pair.
 *
 * Preconditions (required by `dsp_core::valid_csr ap ai nnz m n` in `src/lib.rt`):
 *   - All pointers are non-NULL and valid for at least `*_len` elements.
 *   - `y_ptr` does not alias `ax_ptr` or `x_ptr`.
 *   - `ap_len == n + 1`, `ai_len == nnz`, `ax_len >= nnz`, `x_len >= m`, `y_len >= n`.
 *   - For all `0 <= j < n`: `ap[j] <= ap[j + 1] <= nnz`.
 *   - For all `0 <= p < nnz`: `ai[p] < m`.
 *----------------------------------------------------------------------------*/
#ifndef OSQP_RATTLE_H
#define OSQP_RATTLE_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * Proved scalar baseline `csc_Atxpy`: `y = alpha * A^T * x + beta * y`.
 * Preserves exact upstream IEEE-754 operation order (`0 ULP` under `-ffp-contract=off`).
 */
void osqp_rattle_csc_atxpy_base(
    size_t          m,
    size_t          n,
    size_t          nnz,
    const uint32_t* ap_ptr, size_t ap_len,
    const uint32_t* ai_ptr, size_t ai_len,
    const double*   ax_ptr, size_t ax_len,
    const double*   x_ptr,  size_t x_len,
    double*         y_ptr,  size_t y_len,
    double          alpha,
    double          beta);

/**
 * Proved AVX2 `f64x4` + FMA 4-way striped `csc_Atxpy`: `y = alpha * A^T * x + beta * y`.
 * Algebraically equivalent to `osqp_rattle_csc_atxpy_base` over Q via `dsp_core::dot_4way_eq_seq_q`.
 */
void osqp_rattle_csc_atxpy_opt(
    size_t          m,
    size_t          n,
    size_t          nnz,
    const uint32_t* ap_ptr, size_t ap_len,
    const uint32_t* ai_ptr, size_t ai_len,
    const double*   ax_ptr, size_t ax_len,
    const double*   x_ptr,  size_t x_len,
    double*         y_ptr,  size_t y_len,
    double          alpha,
    double          beta);

#ifdef __cplusplus
}
#endif

#endif /* OSQP_RATTLE_H */
