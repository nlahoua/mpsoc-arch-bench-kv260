/* SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0 */
#define _POSIX_C_SOURCE 200809L
#include "shm_reporter.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

static uint64_t now_mono_ns(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ULL + (uint64_t)ts.tv_nsec;
}

K26cTelemetryShm *shm_reporter_open(void) {
    int fd = shm_open(K26C_SHM_PATH, O_RDWR, 0666);
    if (fd < 0 && errno == ENOENT) {
        fd = shm_open(K26C_SHM_PATH, O_CREAT | O_RDWR, 0666);
        if (fd >= 0) (void)fchmod(fd, 0666);
    }
    if (fd < 0) return NULL;
    if (ftruncate(fd, (off_t)sizeof(K26cTelemetryShm)) != 0) {
        close(fd);
        return NULL;
    }
    void *p = mmap(NULL, sizeof(K26cTelemetryShm), PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    close(fd);
    if (p == MAP_FAILED) return NULL;
    K26cTelemetryShm *s = (K26cTelemetryShm *)p;
    if (s->magic != K26C_SHM_MAGIC || s->version != K26C_SHM_VERSION) {
        memset(s, 0, sizeof(*s));
        s->magic = K26C_SHM_MAGIC;
        s->version = K26C_SHM_VERSION;
        s->frontend_mode = 3U;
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
        s->cam_yaw_deg = 32.0f;
        s->cam_pitch_deg = 26.0f;
        s->cam_dist = 6.1f;
        s->explode_factor = 0.85f;
        snprintf(s->phase_label, sizeof(s->phase_label), "K26C READY");
        snprintf(s->subtest_label, sizeof(s->subtest_label), "Ready for live benchmark");
        for (uint32_t i = 0; i < K26C_NUM_MODULES; ++i) {
            s->mod_status[i] = MOD_PENDING;
            s->mod_progress[i] = 0.0f;
            snprintf(s->mod_summary[i], sizeof(s->mod_summary[i]), "Waiting...");
        }
        s->timestamp_ns = now_mono_ns();
    }
    return s;
}

void shm_reporter_update(K26cTelemetryShm *s,
                         uint32_t module_id,
                         uint32_t active_paths,
                         uint32_t progress_pct,
                         const char *phase,
                         const char *subtest,
                         float throughput_mbs,
                         const PpmStats *lat,
                         float l1_miss_pct,
                         float l2_miss_pct) {
    if (!s) return;
    if (progress_pct > 100U) progress_pct = 100U;
    s->active_module = module_id;
    s->active_paths  = active_paths;
    s->progress_pct  = progress_pct;
    s->total_modules = K26C_NUM_MODULES;
    if (module_id >= 1U && module_id <= K26C_NUM_MODULES) {
        s->mod_status[module_id - 1U] = (progress_pct >= 100U) ? MOD_DONE : MOD_RUNNING;
        s->mod_progress[module_id - 1U] = (float)progress_pct;
    }
    if (phase) {
        strncpy(s->phase_label, phase, sizeof(s->phase_label) - 1);
        s->phase_label[sizeof(s->phase_label) - 1] = '\0';
    }
    if (subtest) {
        strncpy(s->subtest_label, subtest, sizeof(s->subtest_label) - 1);
        s->subtest_label[sizeof(s->subtest_label) - 1] = '\0';
    }
    if (throughput_mbs >= 0.0f) {
        s->throughput_mbs = throughput_mbs;
    }
    if (lat) {
        s->lat_p50_ns   = (float)lat->p50_ns;
        s->lat_p99_ns   = (float)lat->p99_ns;
        s->lat_p9999_ns = (float)lat->p9999_ns;
        s->lat_max_ns   = (float)lat->max_ns;
        for (int i = 0; i < (int)K26C_SHM_PPM_BINS && i < PPM_CCDF_POINTS; ++i) {
            s->hist_x_ns[i] = (float)lat->ccdf_x_ns[i];
            s->hist_ccdf[i] = (float)lat->ccdf_y[i];
        }
    }
    s->l1_miss_pct  = l1_miss_pct;
    s->l2_miss_pct  = l2_miss_pct;
    s->timestamp_ns = now_mono_ns();
    __atomic_fetch_add(&s->seq, 1U, __ATOMIC_RELEASE);
}

void shm_reporter_set_mod_summary(K26cTelemetryShm *s,
                                  uint32_t module_id,
                                  uint32_t status,
                                  float pct,
                                  const char *summary) {
    if (!s || module_id < 1U || module_id > K26C_NUM_MODULES) return;
    uint32_t idx = module_id - 1U;
    if (pct < 0.0f) pct = 0.0f;
    if (pct > 100.0f) pct = 100.0f;
    s->mod_status[idx] = status;
    s->mod_progress[idx] = pct;
    if (summary) {
        strncpy(s->mod_summary[idx], summary, sizeof(s->mod_summary[idx]) - 1);
        s->mod_summary[idx][sizeof(s->mod_summary[idx]) - 1] = '\0';
    }
    s->timestamp_ns = now_mono_ns();
    __atomic_fetch_add(&s->seq, 1U, __ATOMIC_RELEASE);
}

void shm_reporter_push_log(K26cTelemetryShm *s, const char *msg) {
    if (!s || !msg) return;
    for (uint32_t i = 0; i + 1U < K26C_LIVE_LOG_LINES; ++i) {
        memcpy(s->live_log[i], s->live_log[i + 1U], sizeof(s->live_log[i]));
    }
    char *dst = s->live_log[K26C_LIVE_LOG_LINES - 1U];
    size_t len = strlen(msg);
    while (len > 0 && (msg[len - 1] == '\n' || msg[len - 1] == '\r')) len--;
    if (len >= sizeof(s->live_log[0])) len = sizeof(s->live_log[0]) - 1U;
    memcpy(dst, msg, len);
    dst[len] = '\0';
    s->timestamp_ns = now_mono_ns();
    __atomic_fetch_add(&s->log_seq, 1U, __ATOMIC_RELEASE);
    __atomic_fetch_add(&s->seq, 1U, __ATOMIC_RELEASE);
}

void shm_reporter_set_core_modes(K26cTelemetryShm *s,
                                 uint32_t c0, uint32_t c1,
                                 uint32_t c2, uint32_t c3, uint32_t r5) {
    if (!s) return;
    s->core_mode[0] = c0;
    s->core_mode[1] = c1;
    s->core_mode[2] = c2;
    s->core_mode[3] = c3;
    s->core_mode[4] = r5;
    s->timestamp_ns = now_mono_ns();
    __atomic_fetch_add(&s->seq, 1U, __ATOMIC_RELEASE);
}

void shm_reporter_set_core_modes6(K26cTelemetryShm *s,
                                  uint32_t c0, uint32_t c1,
                                  uint32_t c2, uint32_t c3,
                                  uint32_t r50, uint32_t r51) {
    if (!s) return;
    s->core_mode[0] = c0;
    s->core_mode[1] = c1;
    s->core_mode[2] = c2;
    s->core_mode[3] = c3;
    s->core_mode[4] = r50;
    s->core_mode[5] = r51;
    s->timestamp_ns = now_mono_ns();
    __atomic_fetch_add(&s->seq, 1U, __ATOMIC_RELEASE);
}

void shm_reporter_close(K26cTelemetryShm *s) {
    if (s) munmap(s, sizeof(K26cTelemetryShm));
}
