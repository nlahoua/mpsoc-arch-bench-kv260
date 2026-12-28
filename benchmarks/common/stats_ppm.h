/* SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0 */
#ifndef STATS_PPM_H
#define STATS_PPM_H

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

/* Log-spaced CCDF curve down to 1 PPM (1e-6) */
#define PPM_CCDF_POINTS 48

typedef struct {
    size_t   n;
    double   min_ns;
    double   max_ns;
    double   mean_ns;
    double   std_ns;
    double   p50_ns;
    double   p90_ns;
    double   p99_ns;
    double   p999_ns;    /* 1,000 PPM tail */
    double   p9999_ns;   /* 100 PPM tail */
    double   p99999_ns;  /* 10 PPM tail */
    double   p999999_ns; /* 1 PPM tail */
    double   ccdf_x_ns[PPM_CCDF_POINTS];
    double   ccdf_y[PPM_CCDF_POINTS]; /* fraction > x (1.0 .. 1e-6) */
} PpmStats;

void stats_compute_ns(const double *samples_ns, size_t n, PpmStats *out);
void stats_compute_cyc(const uint64_t *samples_cyc, size_t n, double ns_per_cyc, PpmStats *out);
void stats_write_json(FILE *fp, const PpmStats *st);

#endif /* STATS_PPM_H */
