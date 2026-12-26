/* Direct C FFI parity & two-reference accuracy/compatibility test for OSQP csc_Atxpy:
 *   1. Live OSQP C `csc_Atxpy` (upstream or native backport)
 *   2. Proved Rattle scalar baseline `osqp_rattle_csc_atxpy_base`
 *   3. Proved Rattle AVX2+FMA 4-way `osqp_rattle_csc_atxpy_opt`
 *   4. Independent 80-bit `long double` reference
 */
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "osqp.h"
#include "csc_math.h"
#include "osqp_rattle.h"

#include "problems/cvxqp2_s.h"
#include "problems/hs21.h"
#include "problems/hs35.h"
#include "problems/largeqp.h"
#include "problems/primalc1.h"
#include "problems/qpcblend.h"
#include "problems/qptest.h"

static uint64_t f64_bits(double v) {
    uint64_t u;
    memcpy(&u, &v, sizeof(u));
    return u;
}

static void ref_ld_atxpy(const OSQPCscMatrix* A, const double* x, const double* y_in,
                         long double* y_out, double alpha, double beta) {
    OSQPInt j, k;
    for (j = 0; j < A->n; j++) {
        long double acc = (beta == 0.0) ? 0.0L : ((long double)beta * (long double)y_in[j]);
        if (A->p[A->n] != 0 && alpha != 0.0) {
            long double dot = 0.0L;
            for (k = A->p[j]; k < A->p[j + 1]; k++) {
                dot += (long double)A->x[k] * (long double)x[A->i[k]];
            }
            acc += (long double)alpha * dot;
        }
        y_out[j] = acc;
    }
}

typedef struct {
    int total_elems;
    int c_vs_rbase_diffs;
    int c_vs_ropt_diffs;
    double max_c_vs_rbase;
    double max_c_vs_ropt;
    double max_c_vs_ref;
    double max_rbase_vs_ref;
    double max_ropt_vs_ref;
    int ropt_closer;
    int ropt_farther;
    int c_closer_than_rbase;
    int c_farther_than_rbase;
    double worst_c_val;
    double worst_rbase_val;
    double worst_ropt_val;
    long double worst_ref_val;
    const char* worst_case;
    OSQPInt worst_col;
} stats_t;

static void check_matrix(const char* name, const OSQPCscMatrix* A, double alpha, double beta,
                         int expect_c_eq_rbase, stats_t* st) {
    size_t m = (size_t)A->m;
    size_t n = (size_t)A->n;
    size_t nnz = (size_t)A->p[A->n];
    uint32_t* ap32 = (uint32_t*)malloc((n + 1) * sizeof(uint32_t));
    uint32_t* ai32 = (uint32_t*)malloc((nnz > 0 ? nnz : 1) * sizeof(uint32_t));
    double* ax64 = (double*)malloc((nnz > 0 ? nnz : 1) * sizeof(double));
    double* x = (double*)malloc((m > 0 ? m : 1) * sizeof(double));
    double* y_init = (double*)malloc((n > 0 ? n : 1) * sizeof(double));
    double* y_c = (double*)malloc((n > 0 ? n : 1) * sizeof(double));
    double* y_rb = (double*)malloc((n > 0 ? n : 1) * sizeof(double));
    double* y_ro = (double*)malloc((n > 0 ? n : 1) * sizeof(double));
    long double* y_ref = (long double*)malloc((n > 0 ? n : 1) * sizeof(long double));

    for (size_t j = 0; j <= n; j++) ap32[j] = (uint32_t)A->p[j];
    for (size_t k = 0; k < nnz; k++) {
        ai32[k] = (uint32_t)A->i[k];
        ax64[k] = (double)A->x[k];
    }
    for (size_t i = 0; i < m; i++) x[i] = sin((double)(i + 1) * 0.37) * 1.7 + 0.125;
    for (size_t j = 0; j < n; j++) y_init[j] = cos((double)(j + 1) * 0.19) * 2.3 - 0.5;

    if (n > 0) {
        memcpy(y_c, y_init, n * sizeof(double));
        memcpy(y_rb, y_init, n * sizeof(double));
        memcpy(y_ro, y_init, n * sizeof(double));
    }

    csc_Atxpy(A, x, y_c, alpha, beta);
    osqp_rattle_csc_atxpy_base(m, n, nnz, ap32, n + 1, ai32, nnz, ax64, nnz,
                               x, m, y_rb, n, alpha, beta);
    osqp_rattle_csc_atxpy_opt(m, n, nnz, ap32, n + 1, ai32, nnz, ax64, nnz,
                              x, m, y_ro, n, alpha, beta);
    ref_ld_atxpy(A, x, y_init, y_ref, alpha, beta);

    for (size_t j = 0; j < n; j++) {
        st->total_elems++;
        double d_cb = fabs(y_c[j] - y_rb[j]);
        double d_co = fabs(y_c[j] - y_ro[j]);
        double e_c = (double)fabsl((long double)y_c[j] - y_ref[j]);
        double e_rb = (double)fabsl((long double)y_rb[j] - y_ref[j]);
        double e_ro = (double)fabsl((long double)y_ro[j] - y_ref[j]);
        double scale = 1.0 + (double)fabsl(y_ref[j]);

        if (f64_bits(y_c[j]) != f64_bits(y_rb[j])) {
            st->c_vs_rbase_diffs++;
            if (expect_c_eq_rbase) {
                fprintf(stderr, "FAIL: 0-ULP mismatch on %s col=%zu a=%g b=%g: C=%.17g (0x%016llx) vs rattle-base=%.17g (0x%016llx)\n",
                        name, j, alpha, beta, y_c[j], (unsigned long long)f64_bits(y_c[j]),
                        y_rb[j], (unsigned long long)f64_bits(y_rb[j]));
                exit(1);
            }
            if (e_c < e_rb) st->c_closer_than_rbase++;
            else if (e_c > e_rb) st->c_farther_than_rbase++;
        }
        if (f64_bits(y_c[j]) != f64_bits(y_ro[j])) {
            st->c_vs_ropt_diffs++;
            if (e_ro < e_rb) st->ropt_closer++;
            else if (e_ro > e_rb) st->ropt_farther++;
        }
        if (d_cb > st->max_c_vs_rbase) {
            st->max_c_vs_rbase = d_cb;
            st->worst_c_val = y_c[j];
            st->worst_rbase_val = y_rb[j];
            st->worst_ropt_val = y_ro[j];
            st->worst_ref_val = y_ref[j];
            st->worst_case = name;
            st->worst_col = (OSQPInt)j;
        }
        if (d_co > st->max_c_vs_ropt) st->max_c_vs_ropt = d_co;
        if (e_c > st->max_c_vs_ref) st->max_c_vs_ref = e_c;
        if (e_rb > st->max_rbase_vs_ref) st->max_rbase_vs_ref = e_rb;
        if (e_ro > st->max_ropt_vs_ref) st->max_ropt_vs_ref = e_ro;

        /* Regime C relative error guard: must stay well within 1e-12 relative to |ref| */
        if (e_c > 1e-12 * scale || e_ro > 1e-12 * scale) {
            fprintf(stderr, "FAIL: accuracy exceeded on %s col=%zu: e_c=%.3e e_ro=%.3e scale=%.3e\n",
                    name, j, e_c, e_ro, scale);
            exit(1);
        }
    }

    free(ap32); free(ai32); free(ax64); free(x);
    free(y_init); free(y_c); free(y_rb); free(y_ro); free(y_ref);
}

static OSQPCscMatrix make_len_sweep(void) {
    /* 18 columns with lengths 0, 1, 2, ..., 17 (nnz = 153), m = 25 */
    OSQPCscMatrix M;
    OSQPInt n = 18, m = 25, nnz = 18 * 17 / 2;
    M.m = m; M.n = n; M.nzmax = nnz; M.nz = -1; M.owned = 0;
    M.p = (OSQPInt*)malloc((size_t)(n + 1) * sizeof(OSQPInt));
    M.i = (OSQPInt*)malloc((size_t)nnz * sizeof(OSQPInt));
    M.x = (OSQPFloat*)malloc((size_t)nnz * sizeof(OSQPFloat));
    OSQPInt pos = 0;
    for (OSQPInt j = 0; j < n; j++) {
        M.p[j] = pos;
        for (OSQPInt t = 0; t < j; t++) {
            M.i[pos] = (pos * 7 + 3) % m;
            M.x[pos] = ((double)((pos * 13) % 29) - 14.0) * 0.375;
            pos++;
        }
    }
    M.p[n] = pos;
    return M;
}

static OSQPCscMatrix make_synth(OSQPInt m, OSQPInt n, OSQPInt nnz_per_col) {
    OSQPCscMatrix M;
    OSQPInt nnz = n * nnz_per_col;
    M.m = m; M.n = n; M.nzmax = nnz; M.nz = -1; M.owned = 0;
    M.p = (OSQPInt*)malloc((size_t)(n + 1) * sizeof(OSQPInt));
    M.i = (OSQPInt*)malloc((size_t)(nnz > 0 ? nnz : 1) * sizeof(OSQPInt));
    M.x = (OSQPFloat*)malloc((size_t)(nnz > 0 ? nnz : 1) * sizeof(OSQPFloat));
    uint64_t rng = 0x123456789abcdef0ULL;
    for (OSQPInt j = 0; j < n; j++) {
        M.p[j] = j * nnz_per_col;
        for (OSQPInt t = 0; t < nnz_per_col; t++) {
            rng ^= rng >> 12; rng ^= rng << 25; rng ^= rng >> 27;
            uint64_t r = rng * 2685821657736338717ULL;
            M.i[j * nnz_per_col + t] = (OSQPInt)(r % (uint64_t)m);
            M.x[j * nnz_per_col + t] = ((double)(r & 0xffff) / 32768.0) - 1.0;
        }
    }
    M.p[n] = nnz;
    return M;
}

int main(int argc, char** argv) {
    int expect_exact = (argc > 1 && strcmp(argv[1], "--exact-upstream") == 0);
    stats_t st;
    memset(&st, 0, sizeof(st));

    const double alphas[] = {0.0, 1.0, -1.0, 2.5, -0.375};
    const double betas[]  = {0.0, 1.0, -1.0, 0.5, -1.75};

    /* Edge matrices: 0 cols, 0 rows, 0 nnz */
    OSQPInt p_empty_n0[1] = {0};
    OSQPCscMatrix M_nocols = {5, 0, p_empty_n0, NULL, NULL, 0, -1, 0};
    OSQPInt p_empty_m0[4] = {0, 0, 0, 0};
    OSQPCscMatrix M_norows = {0, 3, p_empty_m0, NULL, NULL, 0, -1, 0};
    OSQPCscMatrix M_empty  = {4, 3, p_empty_m0, NULL, NULL, 0, -1, 0};
    OSQPCscMatrix M_sweep  = make_len_sweep();
    OSQPCscMatrix M_s16    = make_synth(2000, 1000, 16);
    OSQPCscMatrix M_s64    = make_synth(1000, 500, 64);

    for (size_t ia = 0; ia < sizeof(alphas) / sizeof(alphas[0]); ia++) {
        for (size_t ib = 0; ib < sizeof(betas) / sizeof(betas[0]); ib++) {
            double a = alphas[ia], b = betas[ib];
            check_matrix("nocols",   &M_nocols, a, b, expect_exact, &st);
            check_matrix("norows",   &M_norows, a, b, expect_exact, &st);
            check_matrix("empty",    &M_empty,  a, b, expect_exact, &st);
            check_matrix("len0..17", &M_sweep,  a, b, expect_exact, &st);
            check_matrix("cvxqp2_s", &cvxqp2_s_data_A_csc, a, b, expect_exact, &st);
            check_matrix("qptest",   &qptest_data_A_csc,   a, b, expect_exact, &st);
            check_matrix("hs21",     &hs21_data_A_csc,     a, b, expect_exact, &st);
            check_matrix("hs35",     &hs35_data_A_csc,     a, b, expect_exact, &st);
        }
    }

    /* Larger matrices across representative (alpha, beta) pairs */
    const double pair_a[] = {1.0, -1.0, 2.5, 0.0};
    const double pair_b[] = {0.0,  1.0, 0.5, -1.0};
    for (size_t i = 0; i < 4; i++) {
        check_matrix("qpcblend",  &qpcblend_data_A_csc, pair_a[i], pair_b[i], expect_exact, &st);
        check_matrix("largeqp",   &largeqp_data_A_csc,  pair_a[i], pair_b[i], expect_exact, &st);
        check_matrix("primalc1",  &primalc1_data_A_csc, pair_a[i], pair_b[i], expect_exact, &st);
        check_matrix("synth_16",  &M_s16,               pair_a[i], pair_b[i], expect_exact, &st);
        check_matrix("synth_64",  &M_s64,               pair_a[i], pair_b[i], expect_exact, &st);
    }

    printf("PASS test_rattle_ffi (%s): checked %d output elements\n",
           expect_exact ? "exact-upstream" : "regime-C", st.total_elems);
    printf("  C vs rattle-base: diffs=%d/%d, max_abs=%.3e (C closer=%d, farther=%d vs long double)\n",
           st.c_vs_rbase_diffs, st.total_elems, st.max_c_vs_rbase,
           st.c_closer_than_rbase, st.c_farther_than_rbase);
    printf("  C vs rattle-opt:  diffs=%d/%d, max_abs=%.3e (rattle-opt closer=%d, farther=%d vs rattle-base)\n",
           st.c_vs_ropt_diffs, st.total_elems, st.max_c_vs_ropt,
           st.ropt_closer, st.ropt_farther);
    printf("  Max abs vs long double ref: C=%.3e, rattle-base=%.3e, rattle-opt=%.3e\n",
           st.max_c_vs_ref, st.max_rbase_vs_ref, st.max_ropt_vs_ref);
    if (st.worst_case) {
        printf("  Worst C vs rattle-base: %s col=%lld | C=%.17g | rbase=%.17g | ropt=%.17g | ref=%.21Lg\n",
               st.worst_case, (long long)st.worst_col,
               st.worst_c_val, st.worst_rbase_val, st.worst_ropt_val, st.worst_ref_val);
    }

    free(M_sweep.p); free(M_sweep.i); free(M_sweep.x);
    free(M_s16.p);   free(M_s16.i);   free(M_s16.x);
    free(M_s64.p);   free(M_s64.i);   free(M_s64.x);
    return 0;
}
