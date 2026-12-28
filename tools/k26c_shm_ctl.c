/* SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0 */
/*
 * Lightweight CLI controller for /dev/shm/kv260_bench_state (K26cTelemetryShm v2).
 * Allows shell runner scripts to update live HDMI & Webserver UI state in < 1 ms.
 */
#define _POSIX_C_SOURCE 200809L
#include "../benchmarks/common/shm_reporter.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

static uint64_t now_mono_ns(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ULL + (uint64_t)ts.tv_nsec;
}

static void init_campaign(K26cTelemetryShm *s) {
    uint32_t saved_seq = s->seq;
    uint32_t saved_cam_seq = s->cam_seq;
    float yaw = (s->cam_dist > 1.0f) ? s->cam_yaw_deg : 32.0f;
    float pit = (s->cam_dist > 1.0f) ? s->cam_pitch_deg : 26.0f;
    float dst = (s->cam_dist > 1.5f) ? s->cam_dist : 6.1f;
    float exp = (s->cam_dist > 1.0f) ? s->explode_factor : 0.85f;
    float pwr = s->power_w, v = s->voltage_v, a = s->current_a;
    float tl = s->temp_lpd_c, tf = s->temp_fpd_c, tp = s->temp_pl_c;

    memset(s, 0, sizeof(*s));
    s->magic = K26C_SHM_MAGIC;
    s->version = K26C_SHM_VERSION;
    s->seq = saved_seq + 1U;
    s->frontend_mode = 3U; /* PF3 ISOL-RT */
    s->runner_state = RUNNER_IDLE;
    s->total_modules = K26C_NUM_MODULES;
    s->active_paths = PATH_ACP_L2 | PATH_IRQ_PL_A53 | PATH_IPC_BRAM;
    s->core_mode[0] = CORE_MODE_SMP;
    s->core_mode[1] = CORE_MODE_SMP;
    s->core_mode[2] = CORE_MODE_ISOL_RT;
    s->core_mode[3] = CORE_MODE_ISOL_RT;
    s->core_mode[4] = CORE_MODE_R5F_TCM;
    s->core_mode[5] = CORE_MODE_R5F_TCM;
    s->core_freq_mhz[4] = 381.07f;
    s->core_freq_mhz[5] = 381.07f;
    snprintf(s->phase_label, sizeof(s->phase_label), "K26C READY");
    snprintf(s->subtest_label, sizeof(s->subtest_label), "Waiting for benchmark start (HDMI + Web UI)");
    for (uint32_t i = 0; i < K26C_NUM_MODULES; ++i) {
        s->mod_status[i] = MOD_PENDING;
        s->mod_progress[i] = 0.0f;
        snprintf(s->mod_summary[i], sizeof(s->mod_summary[i]), "Waiting...");
    }
    s->power_w = pwr; s->voltage_v = v; s->current_a = a;
    s->temp_lpd_c = tl; s->temp_fpd_c = tf; s->temp_pl_c = tp;
    s->cam_yaw_deg = yaw; s->cam_pitch_deg = pit; s->cam_dist = dst; s->explode_factor = exp;
    s->cam_seq = saved_cam_seq;
    s->timestamp_ns = now_mono_ns();
    shm_reporter_push_log(s, "Live Cockpit v3 ready - 4x A53 + Dual R5F_0/1 (M01-M10)");
}

int main(int argc, char **argv) {
    K26cTelemetryShm *s = shm_reporter_open();
    if (!s) {
        fprintf(stderr, "[k26c_shm_ctl] Failed to open %s\n", K26C_SHM_FILE);
        return 1;
    }

    int mod_idx = 0;
    int has_mod_status = 0;
    uint32_t mod_status = MOD_PENDING;
    int has_mod_pct = 0;
    float mod_pct = 0.0f;
    const char *mod_summary = NULL;

    for (int i = 1; i < argc; ++i) {
        if (!strcmp(argv[i], "--init")) {
            init_campaign(s);
        } else if (!strcmp(argv[i], "--reset-mods")) {
            for (uint32_t m = 0; m < K26C_NUM_MODULES; ++m) {
                s->mod_status[m] = MOD_PENDING;
                s->mod_progress[m] = 0.0f;
                snprintf(s->mod_summary[m], sizeof(s->mod_summary[m]), "Waiting...");
            }
            s->completed_modules = 0U;
            s->overall_progress_pct = 0U;
            s->elapsed_sec = 0U;
        } else if (!strcmp(argv[i], "--runner-state") && i + 1 < argc) {
            s->runner_state = (uint32_t)strtoul(argv[++i], NULL, 0);
        } else if (!strcmp(argv[i], "--overall") && i + 1 < argc) {
            uint32_t v = (uint32_t)strtoul(argv[++i], NULL, 0);
            s->overall_progress_pct = (v > 100U) ? 100U : v;
        } else if (!strcmp(argv[i], "--elapsed") && i + 1 < argc) {
            s->elapsed_sec = (uint32_t)strtoul(argv[++i], NULL, 0);
        } else if (!strcmp(argv[i], "--completed") && i + 1 < argc) {
            s->completed_modules = (uint32_t)strtoul(argv[++i], NULL, 0);
        } else if (!strcmp(argv[i], "--module") && i + 1 < argc) {
            s->active_module = (uint32_t)strtoul(argv[++i], NULL, 0);
        } else if (!strcmp(argv[i], "--paths") && i + 1 < argc) {
            s->active_paths = (uint32_t)strtoul(argv[++i], NULL, 0);
        } else if (!strcmp(argv[i], "--progress") && i + 1 < argc) {
            uint32_t v = (uint32_t)strtoul(argv[++i], NULL, 0);
            s->progress_pct = (v > 100U) ? 100U : v;
        } else if (!strcmp(argv[i], "--frontend-mode") && i + 1 < argc) {
            s->frontend_mode = (uint32_t)strtoul(argv[++i], NULL, 0);
        } else if (!strcmp(argv[i], "--phase") && i + 1 < argc) {
            snprintf(s->phase_label, sizeof(s->phase_label), "%s", argv[++i]);
        } else if (!strcmp(argv[i], "--subtest") && i + 1 < argc) {
            snprintf(s->subtest_label, sizeof(s->subtest_label), "%s", argv[++i]);
        } else if (!strcmp(argv[i], "--bw") && i + 1 < argc) {
            s->throughput_mbs = strtof(argv[++i], NULL);
        } else if (!strcmp(argv[i], "--p50") && i + 1 < argc) {
            s->lat_p50_ns = strtof(argv[++i], NULL);
        } else if (!strcmp(argv[i], "--p99") && i + 1 < argc) {
            s->lat_p99_ns = strtof(argv[++i], NULL);
        } else if (!strcmp(argv[i], "--p9999") && i + 1 < argc) {
            s->lat_p9999_ns = strtof(argv[++i], NULL);
        } else if (!strcmp(argv[i], "--max") && i + 1 < argc) {
            s->lat_max_ns = strtof(argv[++i], NULL);
        } else if (!strcmp(argv[i], "--l1") && i + 1 < argc) {
            s->l1_miss_pct = strtof(argv[++i], NULL);
        } else if (!strcmp(argv[i], "--l2") && i + 1 < argc) {
            s->l2_miss_pct = strtof(argv[++i], NULL);
        } else if (!strcmp(argv[i], "--mod-idx") && i + 1 < argc) {
            mod_idx = atoi(argv[++i]);
        } else if (!strcmp(argv[i], "--mod-status") && i + 1 < argc) {
            mod_status = (uint32_t)strtoul(argv[++i], NULL, 0);
            has_mod_status = 1;
        } else if (!strcmp(argv[i], "--mod-pct") && i + 1 < argc) {
            mod_pct = strtof(argv[++i], NULL);
            has_mod_pct = 1;
        } else if (!strcmp(argv[i], "--mod-summary") && i + 1 < argc) {
            mod_summary = argv[++i];
        } else if (!strcmp(argv[i], "--core-modes") && i + 1 < argc) {
            unsigned int m[6] = {1, 1, 2, 2, 4, 4};
            int n = sscanf(argv[++i], "%u,%u,%u,%u,%u,%u", &m[0], &m[1], &m[2], &m[3], &m[4], &m[5]);
            if (n == 6) shm_reporter_set_core_modes6(s, m[0], m[1], m[2], m[3], m[4], m[5]);
            else if (n == 5) shm_reporter_set_core_modes(s, m[0], m[1], m[2], m[3], m[4]);
        } else if (!strcmp(argv[i], "--log") && i + 1 < argc) {
            shm_reporter_push_log(s, argv[++i]);
        } else if (!strcmp(argv[i], "--snap")) {
            uint32_t req = __atomic_load_n(&s->reserved[0], __ATOMIC_ACQUIRE) + 1U;
            __atomic_store_n(&s->reserved[0], req, __ATOMIC_RELEASE);
            __atomic_fetch_add(&s->seq, 1U, __ATOMIC_RELEASE);
            int ok = 0;
            for (int w = 0; w < 150; ++w) {
                if (__atomic_load_n(&s->reserved[1], __ATOMIC_ACQUIRE) == req) {
                    ok = 1;
                    break;
                }
                struct timespec ts = {0, 10000000L};
                nanosleep(&ts, NULL);
            }
            if (!ok) {
                fprintf(stderr, "[k26c_shm_ctl] --snap timeout (req=%u ack=%u)\n",
                        req, s->reserved[1]);
                shm_reporter_close(s);
                return 2;
            }
            shm_reporter_close(s);
            return 0;
        } else if (!strcmp(argv[i], "--sizeof")) {
            printf("%zu\n", sizeof(K26cTelemetryShm));
        }
    }

    if (mod_idx >= 1 && mod_idx <= (int)K26C_NUM_MODULES) {
        uint32_t st = has_mod_status ? mod_status : s->mod_status[mod_idx - 1];
        float pct = has_mod_pct ? mod_pct : s->mod_progress[mod_idx - 1];
        shm_reporter_set_mod_summary(s, (uint32_t)mod_idx, st, pct, mod_summary);
    }

    s->total_modules = K26C_NUM_MODULES;
    s->timestamp_ns = now_mono_ns();
    __atomic_fetch_add(&s->seq, 1U, __ATOMIC_RELEASE);
    shm_reporter_close(s);
    return 0;
}
