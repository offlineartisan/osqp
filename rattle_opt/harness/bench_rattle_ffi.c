/* Pinned CPU-0 multi-arm benchmark harness for OSQP `csc_Atxpy`:
 *   arms: upstream-shipped | native-backport | rattle-base | rattle-opt
 * Measures median ns/call over >= 20 rounds after warm-up on identical deterministic inputs.
 */
#define _POSIX_C_SOURCE 200809L
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "osqp.h"
#include "csc_math.h"
#ifdef WITH_RATTLE_FFI
#include "osqp_rattle.h"
#endif

#include "problems/cvxqp2_s.h"
#include "problems/largeqp.h"
#include "problems/primalc1.h"

static double now_ns(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec * 1e9 + (double)ts.tv_nsec;
}

static int cmp_double(const void* a, const void* b) {
    double da = *(const double*)a;
    double db = *(const double*)b;
    return (da > db) - (da < db);
}

static OSQPCscMatrix make_synth(OSQPInt m, OSQPInt n, OSQPInt nnz_per_col) {
    OSQPCscMatrix M;
    OSQPInt nnz = n * nnz_per_col;
    M.m = m; M.n = n; M.nzmax = nnz; M.nz = -1; M.owned = 0;
    M.p = (OSQPInt*)malloc((size_t)(n + 1) * sizeof(OSQPInt));
    M.i = (OSQPInt*)malloc((size_t)nnz * sizeof(OSQPInt));
    M.x = (OSQPFloat*)malloc((size_t)nnz * sizeof(OSQPFloat));
    uint64_t rng = 0x123456789abcdef0ULL;
    for (OSQPInt j = 0; j < n; j++) {
        M.p[j] = j * nnz_per_col;
        for (OSQPInt t = 0; t < nnz_per_col; t++) {
            rng ^= rng >> 12; rng ^= rng << 25; rng ^= rng >> 27;
            uint64_t r = rng * 2685821657736338717ULL;
            M.i[j * nnz_per_col + t] = (OSQPInt)(r % (uint64_t)m);
            M.x[j * nnz_per_col + t] = (OSQPFloat)(((double)(r & 0xffff) / 32768.0) - 1.0);
        }
    }
    M.p[n] = nnz;
    return M;
}

static double run_workload(const char* arm, const char* wname, const OSQPCscMatrix* A,
                           OSQPFloat alpha, OSQPFloat beta, int rounds, int iters) {
    size_t m = (size_t)A->m;
    size_t n = (size_t)A->n;
    size_t nnz = (size_t)A->p[A->n];
    OSQPFloat* x = (OSQPFloat*)malloc(m * sizeof(OSQPFloat));
    OSQPFloat* y = (OSQPFloat*)malloc(n * sizeof(OSQPFloat));
    double* samples = (double*)malloc((size_t)rounds * sizeof(double));
#ifdef WITH_RATTLE_FFI
    uint32_t* ap32 = (uint32_t*)malloc((n + 1) * sizeof(uint32_t));
    uint32_t* ai32 = (uint32_t*)malloc(nnz * sizeof(uint32_t));
    for (size_t j = 0; j <= n; j++) ap32[j] = (uint32_t)A->p[j];
    for (size_t k = 0; k < nnz; k++) ai32[k] = (uint32_t)A->i[k];
#endif
    for (size_t i = 0; i < m; i++) x[i] = (OSQPFloat)sin((double)(i + 1) * 0.37);
    for (size_t j = 0; j < n; j++) y[j] = (OSQPFloat)cos((double)(j + 1) * 0.19);

    int use_rbase = (strcmp(arm, "rattle-base") == 0);
    int use_ropt  = (strcmp(arm, "rattle-opt") == 0);

    /* Warmup */
    for (int w = 0; w < 5; w++) {
#ifdef WITH_RATTLE_FFI
        if (use_rbase) {
            osqp_rattle_csc_atxpy_base(m, n, nnz, ap32, n + 1, ai32, nnz, A->x, nnz, x, m, y, n, alpha, beta);
        } else if (use_ropt) {
            osqp_rattle_csc_atxpy_opt(m, n, nnz, ap32, n + 1, ai32, nnz, A->x, nnz, x, m, y, n, alpha, beta);
        } else
#endif
        {
            csc_Atxpy(A, x, y, alpha, beta);
        }
    }

    volatile double sink = 0.0;
    for (int r = 0; r < rounds; r++) {
        double t0 = now_ns();
        for (int it = 0; it < iters; it++) {
#ifdef WITH_RATTLE_FFI
            if (use_rbase) {
                osqp_rattle_csc_atxpy_base(m, n, nnz, ap32, n + 1, ai32, nnz, A->x, nnz, x, m, y, n, alpha, beta);
            } else if (use_ropt) {
                osqp_rattle_csc_atxpy_opt(m, n, nnz, ap32, n + 1, ai32, nnz, A->x, nnz, x, m, y, n, alpha, beta);
            } else
#endif
            {
                csc_Atxpy(A, x, y, alpha, beta);
            }
        }
        double t1 = now_ns();
        samples[r] = (t1 - t0) / (double)iters;
        sink += (double)y[0];
    }
    (void)sink;

    qsort(samples, (size_t)rounds, sizeof(double), cmp_double);
    double med = samples[rounds / 2];
    printf("%-18s %-24s nnz=%6zu median=%9.1f ns\n", arm, wname, nnz, med);

#ifdef WITH_RATTLE_FFI
    free(ap32); free(ai32);
#endif
    free(x); free(y); free(samples);
    return med;
}

int main(int argc, char** argv) {
    const char* arm = (argc > 1) ? argv[1] : "c";
    int rounds = (argc > 2) ? atoi(argv[2]) : 25;
    if (rounds < 20) rounds = 20;

    OSQPCscMatrix s4   = make_synth(4000, 2000, 4);
    OSQPCscMatrix s16  = make_synth(2000, 1000, 16);
    OSQPCscMatrix s64  = make_synth(1000,  500, 64);
    OSQPCscMatrix s128 = make_synth(2000,  500, 128);

    run_workload(arm, "cvxqp2_s(a=1,b=0)",      &cvxqp2_s_data_A_csc, 1.0,  0.0, rounds, 2000);
    run_workload(arm, "largeqp(a=1,b=0)",       &largeqp_data_A_csc,  1.0,  0.0, rounds, 1000);
    run_workload(arm, "primalc1(a=1,b=0)",      &primalc1_data_A_csc, 1.0,  0.0, rounds, 1000);
    run_workload(arm, "synth_4nnz(a=1,b=0)",    &s4,                  1.0,  0.0, rounds, 500);
    run_workload(arm, "synth_16nnz(a=1,b=0)",   &s16,                 1.0,  0.0, rounds, 500);
    run_workload(arm, "synth_16nnz(a=-1,b=1)",  &s16,                -1.0,  1.0, rounds, 500);
    run_workload(arm, "synth_64nnz(a=1,b=0)",   &s64,                 1.0,  0.0, rounds, 200);
    run_workload(arm, "synth_64nnz(a=2.5,b=.5)",&s64,                 2.5,  0.5, rounds, 200);
    run_workload(arm, "synth_128nnz(a=1,b=0)",  &s128,                1.0,  0.0, rounds, 100);

    free(s4.p);   free(s4.i);   free(s4.x);
    free(s16.p);  free(s16.i);  free(s16.x);
    free(s64.p);  free(s64.i);  free(s64.x);
    free(s128.p); free(s128.i); free(s128.x);
    return 0;
}
