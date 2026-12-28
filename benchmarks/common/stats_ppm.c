/* SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0 */
#include "stats_ppm.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

static int cmp_double(const void *a, const void *b) {
    double x = *(const double *)a;
    double y = *(const double *)b;
    return (x > y) - (x < y);
}

static double pick_pct(const double *sorted, size_t n, double p) {
    if (n == 0) return 0.0;
    double idx = p * (double)(n - 1);
    size_t lo = (size_t)idx;
    size_t hi = (lo + 1 < n) ? (lo + 1) : lo;
    double frac = idx - (double)lo;
    return sorted[lo] * (1.0 - frac) + sorted[hi] * frac;
}

void stats_compute_ns(const double *samples_ns, size_t n, PpmStats *out) {
    memset(out, 0, sizeof(*out));
    if (n == 0) return;

    double *tmp = (double *)malloc(n * sizeof(double));
    if (!tmp) return;
    memcpy(tmp, samples_ns, n * sizeof(double));
    qsort(tmp, n, sizeof(double), cmp_double);

    double sum = 0.0;
    for (size_t i = 0; i < n; ++i) sum += tmp[i];
    double mean = sum / (double)n;
    double var = 0.0;
    for (size_t i = 0; i < n; ++i) {
        double d = tmp[i] - mean;
        var += d * d;
    }
    var = (n > 1) ? (var / (double)(n - 1)) : 0.0;

    out->n          = n;
    out->min_ns     = tmp[0];
    out->max_ns     = tmp[n - 1];
    out->mean_ns    = mean;
    out->std_ns     = sqrt(var);
    out->p50_ns     = pick_pct(tmp, n, 0.50);
    out->p90_ns     = pick_pct(tmp, n, 0.90);
    out->p99_ns     = pick_pct(tmp, n, 0.99);
    out->p999_ns    = pick_pct(tmp, n, 0.999);
    out->p9999_ns   = pick_pct(tmp, n, 0.9999);
    out->p99999_ns  = pick_pct(tmp, n, 0.99999);
    out->p999999_ns = pick_pct(tmp, n, 0.999999);

    /* Generate 48 log-spaced CCDF tail points spanning p=0..1-1/n */
    double lo_exp = 0.0; /* 10^0 = 1.0 */
    double hi_exp = -log10((double)n);
    if (hi_exp < -6.0) hi_exp = -6.0;
    for (int i = 0; i < PPM_CCDF_POINTS; ++i) {
        double frac = (double)i / (double)(PPM_CCDF_POINTS - 1);
        double tail = pow(10.0, lo_exp + frac * (hi_exp - lo_exp));
        double p = 1.0 - tail;
        if (p < 0.0) p = 0.0;
        if (p > 1.0) p = 1.0;
        out->ccdf_y[i] = tail;
        out->ccdf_x_ns[i] = pick_pct(tmp, n, p);
    }

    free(tmp);
}

void stats_compute_cyc(const uint64_t *samples_cyc, size_t n, double ns_per_cyc, PpmStats *out) {
    if (n == 0) {
        memset(out, 0, sizeof(*out));
        return;
    }
    double *buf = (double *)malloc(n * sizeof(double));
    if (!buf) return;
    for (size_t i = 0; i < n; ++i) buf[i] = (double)samples_cyc[i] * ns_per_cyc;
    stats_compute_ns(buf, n, out);
    free(buf);
}

void stats_write_json(FILE *fp, const PpmStats *st) {
    fprintf(fp,
        "{\"n\":%zu,\"min_ns\":%.3f,\"max_ns\":%.3f,\"mean_ns\":%.3f,\"std_ns\":%.3f,"
        "\"p50_ns\":%.3f,\"p90_ns\":%.3f,\"p99_ns\":%.3f,\"p999_ns\":%.3f,"
        "\"p9999_ns\":%.3f,\"p99999_ns\":%.3f,\"p999999_ns\":%.3f,\"ccdf_x_ns\":[",
        st->n, st->min_ns, st->max_ns, st->mean_ns, st->std_ns,
        st->p50_ns, st->p90_ns, st->p99_ns, st->p999_ns,
        st->p9999_ns, st->p99999_ns, st->p999999_ns);
    for (int i = 0; i < PPM_CCDF_POINTS; ++i)
        fprintf(fp, "%s%.3f", i ? "," : "", st->ccdf_x_ns[i]);
    fprintf(fp, "],\"ccdf_y\":[");
    for (int i = 0; i < PPM_CCDF_POINTS; ++i)
        fprintf(fp, "%s%.6g", i ? "," : "", st->ccdf_y[i]);
    fprintf(fp, "]}");
}
