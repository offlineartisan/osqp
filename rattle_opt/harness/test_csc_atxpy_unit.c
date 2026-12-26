/* Standalone C unit & cross-arch parity test for csc_Atxpy (supports --dump / --compare). */
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "osqp.h"
#include "csc_math.h"
#include "problems/cvxqp2_s.h"
#include "problems/hs21.h"
#include "problems/hs35.h"
#include "problems/largeqp.h"
#include "problems/primalc1.h"
#include "problems/qpcblend.h"
#include "problems/qptest.h"

static OSQPCscMatrix make_len_sweep(void) {
    OSQPCscMatrix M;
    OSQPInt n = 18, m = 25, nnz = 18 * 17 / 2;
    OSQPInt pos = 0, j, t;
    M.m = m; M.n = n; M.nzmax = nnz; M.nz = -1; M.owned = 0;
    M.p = (OSQPInt*)malloc((size_t)(n + 1) * sizeof(OSQPInt));
    M.i = (OSQPInt*)malloc((size_t)nnz * sizeof(OSQPInt));
    M.x = (OSQPFloat*)malloc((size_t)nnz * sizeof(OSQPFloat));
    for (j = 0; j < n; j++) {
        M.p[j] = pos;
        for (t = 0; t < j; t++) {
            M.i[pos] = (pos * 7 + 3) % m;
            M.x[pos] = (OSQPFloat)(((pos * 13) % 29) - 14) * (OSQPFloat)0.375;
            pos++;
        }
    }
    M.p[n] = pos;
    return M;
}

static OSQPCscMatrix make_synth(OSQPInt m, OSQPInt n, OSQPInt nnz_per_col) {
    OSQPCscMatrix M;
    OSQPInt nnz = n * nnz_per_col;
    OSQPInt j, t;
    uint64_t rng = 0x123456789abcdef0ULL;
    M.m = m; M.n = n; M.nzmax = nnz; M.nz = -1; M.owned = 0;
    M.p = (OSQPInt*)malloc((size_t)(n + 1) * sizeof(OSQPInt));
    M.i = (OSQPInt*)malloc((size_t)nnz * sizeof(OSQPInt));
    M.x = (OSQPFloat*)malloc((size_t)nnz * sizeof(OSQPFloat));
    for (j = 0; j < n; j++) {
        M.p[j] = j * nnz_per_col;
        for (t = 0; t < nnz_per_col; t++) {
            uint64_t r;
            rng ^= rng >> 12; rng ^= rng << 25; rng ^= rng >> 27;
            r = rng * 2685821657736338717ULL;
            M.i[j * nnz_per_col + t] = (OSQPInt)(r % (uint64_t)m);
            M.x[j * nnz_per_col + t] = (OSQPFloat)(((double)(r & 0xffff) / 32768.0) - 1.0);
        }
    }
    M.p[n] = nnz;
    return M;
}

typedef struct {
    FILE* dump_fp;
    FILE* cmp_fp;
    int total;
    int bit_diffs;
    double max_abs_diff;
    double max_rel_err;
} ctx_t;

static void run_one(const char* name, const OSQPCscMatrix* A, OSQPFloat alpha, OSQPFloat beta, ctx_t* ctx) {
    OSQPInt m = A->m, n = A->n, i, j, k;
    OSQPFloat* x = (OSQPFloat*)malloc((size_t)(m > 0 ? m : 1) * sizeof(OSQPFloat));
    OSQPFloat* y_init = (OSQPFloat*)malloc((size_t)(n > 0 ? n : 1) * sizeof(OSQPFloat));
    OSQPFloat* y = (OSQPFloat*)malloc((size_t)(n > 0 ? n : 1) * sizeof(OSQPFloat));
#ifdef OSQP_USE_FLOAT
    const double rel_tol = 5e-5;
#else
    const double rel_tol = 1e-12;
#endif
    for (i = 0; i < m; i++) x[i] = (OSQPFloat)(sin((double)(i + 1) * 0.37) * 1.7 + 0.125);
    for (j = 0; j < n; j++) y_init[j] = (OSQPFloat)(cos((double)(j + 1) * 0.19) * 2.3 - 0.5);
    if (n > 0) memcpy(y, y_init, (size_t)n * sizeof(OSQPFloat));

    csc_Atxpy(A, x, y, alpha, beta);

    for (j = 0; j < n; j++) {
        long double ref = (beta == (OSQPFloat)0.0) ? 0.0L : ((long double)beta * (long double)y_init[j]);
        if (A->p[n] != 0 && alpha != (OSQPFloat)0.0) {
            long double dot = 0.0L;
            for (k = A->p[j]; k < A->p[j + 1]; k++) {
                dot += (long double)A->x[k] * (long double)x[A->i[k]];
            }
            ref += (long double)alpha * dot;
        }
        double err = (double)fabsl((long double)y[j] - ref);
        double scale = 1.0 + (double)fabsl(ref);
        double rel = err / scale;
        if (rel > ctx->max_rel_err) ctx->max_rel_err = rel;
        if (rel > rel_tol) {
            fprintf(stderr, "FAIL %s col=%lld a=%g b=%g: got=%.17g ref=%.21Lg rel=%.3e\n",
                    name, (long long)j, (double)alpha, (double)beta, (double)y[j], ref, rel);
            exit(1);
        }
        ctx->total++;
        if (ctx->dump_fp) {
            double v = (double)y[j];
            fwrite(&v, sizeof(double), 1, ctx->dump_fp);
        }
        if (ctx->cmp_fp) {
            double ref_v = 0.0;
            double got_v = (double)y[j];
            uint64_t b0, b1;
            if (fread(&ref_v, sizeof(double), 1, ctx->cmp_fp) != 1) {
                fprintf(stderr, "FAIL: truncated ref file\n");
                exit(1);
            }
            memcpy(&b0, &ref_v, sizeof(b0));
            memcpy(&b1, &got_v, sizeof(b1));
            if (b0 != b1) {
                double d = fabs(got_v - ref_v);
                ctx->bit_diffs++;
                if (d > ctx->max_abs_diff) ctx->max_abs_diff = d;
                if (d > rel_tol * scale) {
                    fprintf(stderr, "FAIL cmp %s col=%lld: got=%.17g ref=%.17g diff=%.3e\n",
                            name, (long long)j, got_v, ref_v, d);
                    exit(1);
                }
            }
        }
    }
    free(x); free(y_init); free(y);
}

int main(int argc, char** argv) {
    ctx_t ctx;
    memset(&ctx, 0, sizeof(ctx));
    if (argc == 3 && strcmp(argv[1], "--dump") == 0) {
        ctx.dump_fp = fopen(argv[2], "wb");
        if (!ctx.dump_fp) return 2;
    } else if (argc == 3 && strcmp(argv[1], "--compare") == 0) {
        ctx.cmp_fp = fopen(argv[2], "rb");
        if (!ctx.cmp_fp) return 2;
    }

    const OSQPFloat alphas[] = {(OSQPFloat)0.0, (OSQPFloat)1.0, (OSQPFloat)-1.0, (OSQPFloat)2.5, (OSQPFloat)-0.375};
    const OSQPFloat betas[]  = {(OSQPFloat)0.0, (OSQPFloat)1.0, (OSQPFloat)-1.0, (OSQPFloat)0.5, (OSQPFloat)-1.75};

    OSQPInt p_n0[1] = {0};
    OSQPInt p_z[4]  = {0, 0, 0, 0};
    OSQPCscMatrix M_nocols = {5, 0, p_n0, NULL, NULL, 0, -1, 0};
    OSQPCscMatrix M_norows = {0, 3, p_z,  NULL, NULL, 0, -1, 0};
    OSQPCscMatrix M_empty  = {4, 3, p_z,  NULL, NULL, 0, -1, 0};
    OSQPCscMatrix M_sweep  = make_len_sweep();
    OSQPCscMatrix M_s16    = make_synth(2000, 1000, 16);
    OSQPCscMatrix M_s64    = make_synth(1000,  500, 64);

    for (size_t ia = 0; ia < 5; ia++) {
        for (size_t ib = 0; ib < 5; ib++) {
            run_one("nocols",   &M_nocols, alphas[ia], betas[ib], &ctx);
            run_one("norows",   &M_norows, alphas[ia], betas[ib], &ctx);
            run_one("empty",    &M_empty,  alphas[ia], betas[ib], &ctx);
            run_one("len0..17", &M_sweep,  alphas[ia], betas[ib], &ctx);
#ifndef OSQP_USE_FLOAT
            run_one("cvxqp2_s", &cvxqp2_s_data_A_csc, alphas[ia], betas[ib], &ctx);
            run_one("qptest",   &qptest_data_A_csc,   alphas[ia], betas[ib], &ctx);
            run_one("hs21",     &hs21_data_A_csc,     alphas[ia], betas[ib], &ctx);
            run_one("hs35",     &hs35_data_A_csc,     alphas[ia], betas[ib], &ctx);
#endif
        }
    }
    const OSQPFloat pa[] = {(OSQPFloat)1.0, (OSQPFloat)-1.0, (OSQPFloat)2.5, (OSQPFloat)0.0};
    const OSQPFloat pb[] = {(OSQPFloat)0.0, (OSQPFloat) 1.0, (OSQPFloat)0.5, (OSQPFloat)-1.0};
    for (size_t i = 0; i < 4; i++) {
#ifndef OSQP_USE_FLOAT
        run_one("qpcblend", &qpcblend_data_A_csc, pa[i], pb[i], &ctx);
        run_one("largeqp",  &largeqp_data_A_csc,  pa[i], pb[i], &ctx);
        run_one("primalc1", &primalc1_data_A_csc, pa[i], pb[i], &ctx);
#endif
        run_one("synth_16", &M_s16, pa[i], pb[i], &ctx);
        run_one("synth_64", &M_s64, pa[i], pb[i], &ctx);
    }

    if (ctx.dump_fp) fclose(ctx.dump_fp);
    if (ctx.cmp_fp) fclose(ctx.cmp_fp);
    printf("PASS unit: total=%d max_rel_vs_ld=%.3e", ctx.total, ctx.max_rel_err);
    if (ctx.cmp_fp || (argc == 3 && strcmp(argv[1], "--compare") == 0)) {
        printf(" | vs_upstream bit_diffs=%d/%d max_abs=%.3e", ctx.bit_diffs, ctx.total, ctx.max_abs_diff);
    }
    printf("\n");
    free(M_sweep.p); free(M_sweep.i); free(M_sweep.x);
    free(M_s16.p);   free(M_s16.i);   free(M_s16.x);
    free(M_s64.p);   free(M_s64.i);   free(M_s64.x);
    return 0;
}
