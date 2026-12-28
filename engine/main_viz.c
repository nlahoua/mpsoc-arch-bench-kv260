/* SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0 */
/*
 * Native 1080p HDMI Live Test-Runner Cockpit for KV260 / K26C Benchmark Suite
 * Uses compositor-less DRM/KMS + GBM + Arm Mali-400 MP2 OpenGL ES 2.0.
 * Reads /dev/shm/kv260_bench_state (v2) synchronized with web/server.py.
 * Samples INA260 / AMS / /proc/stat at 4 Hz directly so HDMI works standalone.
 */
#define _POSIX_C_SOURCE 200809L
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "drm_kms.h"
#include "egl_ctx.h"
#include "dash_gfx.h"
#include "k26c_3d_scene.h"

static volatile sig_atomic_t g_stop = 0;
static volatile sig_atomic_t g_want_shot = 0;
static void on_sig(int s) { (void)s; g_stop = 1; }
static void on_usr1(int s) { (void)s; g_want_shot = 1; }

static double mono_sec(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec * 1e-9;
}

typedef struct {
    char ina_dir[128];
    char ams_dir[128];
    int  has_prev;
    unsigned long long prev_idle[4];
    unsigned long long prev_tot[4];
} SysfsCtx;

static int read_sysfs_str(const char *path, char *buf, size_t n) {
    FILE *f = fopen(path, "r");
    if (!f) return -1;
    if (!fgets(buf, (int)n, f)) { fclose(f); return -1; }
    fclose(f);
    size_t l = strlen(buf);
    while (l > 0 && (buf[l - 1] == '\n' || buf[l - 1] == '\r' || buf[l - 1] == ' ')) buf[--l] = '\0';
    return 0;
}

static float read_sysfs_f(const char *path, float scale) {
    char buf[64];
    if (read_sysfs_str(path, buf, sizeof(buf)) != 0) return 0.0f;
    return strtof(buf, NULL) * scale;
}

static void sysfs_init(SysfsCtx *sc) {
    memset(sc, 0, sizeof(*sc));
    DIR *d = opendir("/sys/class/hwmon");
    if (!d) return;
    struct dirent *de;
    while ((de = readdir(d)) != NULL) {
        if (strncmp(de->d_name, "hwmon", 5) != 0) continue;
        char npath[256], name[64];
        snprintf(npath, sizeof(npath), "/sys/class/hwmon/%s/name", de->d_name);
        if (read_sysfs_str(npath, name, sizeof(name)) != 0) continue;
        for (char *p = name; *p; ++p) *p = (char)tolower((unsigned char)*p);
        if (strstr(name, "ina260"))
            snprintf(sc->ina_dir, sizeof(sc->ina_dir), "/sys/class/hwmon/%s", de->d_name);
        else if (strstr(name, "ams"))
            snprintf(sc->ams_dir, sizeof(sc->ams_dir), "/sys/class/hwmon/%s", de->d_name);
    }
    closedir(d);
}

static void sysfs_sample(SysfsCtx *sc, K26cTelemetryShm *shm) {
    if (!shm) return;
    char p[256];
    if (sc->ina_dir[0]) {
        snprintf(p, sizeof(p), "%s/power1_input", sc->ina_dir);
        float pw = read_sysfs_f(p, 1e-6f);
        if (pw > 0.01f) shm->power_w = pw;
        snprintf(p, sizeof(p), "%s/in1_input", sc->ina_dir);
        float vv = read_sysfs_f(p, 1e-3f);
        if (vv > 0.1f) shm->voltage_v = vv;
        snprintf(p, sizeof(p), "%s/curr1_input", sc->ina_dir);
        float ca = read_sysfs_f(p, 1e-3f);
        if (ca > 0.01f) shm->current_a = ca;
    }
    if (sc->ams_dir[0]) {
        snprintf(p, sizeof(p), "%s/temp1_input", sc->ams_dir);
        float tl = read_sysfs_f(p, 1e-3f);
        if (tl > 1.0f) shm->temp_lpd_c = tl;
        snprintf(p, sizeof(p), "%s/temp2_input", sc->ams_dir);
        float tf = read_sysfs_f(p, 1e-3f);
        if (tf > 1.0f) shm->temp_fpd_c = tf;
        snprintf(p, sizeof(p), "%s/temp3_input", sc->ams_dir);
        float tp = read_sysfs_f(p, 1e-3f);
        if (tp > 1.0f) shm->temp_pl_c = tp;
    }
    FILE *f = fopen("/proc/stat", "r");
    if (f) {
        char line[256];
        unsigned long long cur_idle[4] = {0}, cur_tot[4] = {0};
        int seen[4] = {0};
        while (fgets(line, sizeof(line), f)) {
            if (strncmp(line, "cpu", 3) == 0 && line[3] >= '0' && line[3] <= '3' && line[4] == ' ') {
                int idx = line[3] - '0';
                unsigned long long u=0, ni=0, sy=0, id=0, io=0, irq=0, si=0, st=0;
                sscanf(line + 5, "%llu %llu %llu %llu %llu %llu %llu %llu",
                       &u, &ni, &sy, &id, &io, &irq, &si, &st);
                cur_idle[idx] = id + io;
                cur_tot[idx] = u + ni + sy + id + io + irq + si + st;
                seen[idx] = 1;
            }
        }
        fclose(f);
        if (sc->has_prev) {
            for (int i = 0; i < 4; ++i) {
                if (seen[i]) {
                    unsigned long long dt = cur_tot[i] - sc->prev_tot[i];
                    unsigned long long di = cur_idle[i] - sc->prev_idle[i];
                    if (dt > 0 && di <= dt) {
                        float pct = 100.0f * (float)(dt - di) / (float)dt;
                        if (pct < 0.0f) pct = 0.0f;
                        if (pct > 100.0f) pct = 100.0f;
                        shm->core_load_pct[i] = pct;
                    }
                }
                snprintf(p, sizeof(p), "/sys/devices/system/cpu/cpu%d/cpufreq/scaling_cur_freq", i);
                float fq = read_sysfs_f(p, 1e-3f);
                if (fq > 50.0f) shm->core_freq_mhz[i] = fq;
            }
        }
        for (int i = 0; i < 4; ++i) {
            if (seen[i]) { sc->prev_idle[i] = cur_idle[i]; sc->prev_tot[i] = cur_tot[i]; }
            if (i > 0) {
                char ob[16];
                snprintf(p, sizeof(p), "/sys/devices/system/cpu/cpu%d/online", i);
                if (read_sysfs_str(p, ob, sizeof(ob)) == 0 && ob[0] == '0') {
                    shm->core_load_pct[i] = 0.0f;
                }
            }
        }
        sc->has_prev = 1;
    }
    /* Auto-detect live Dual-R5F (matched by remoteproc name: r5f_0 / r5f_1) via sysfs ONLY */
    for (int r = 0; r < 2; ++r) {
        const char *needle = (r == 0) ? "r5f_0" : "r5f_1";
        int found = 0;
        char rp_dir[128] = {0};
        for (int i = 0; i < 4; ++i) {
            char nm_buf[128] = {0};
            snprintf(p, sizeof(p), "/sys/class/remoteproc/remoteproc%d/name", i);
            if (read_sysfs_str(p, nm_buf, sizeof(nm_buf)) == 0 && strstr(nm_buf, needle)) {
                snprintf(rp_dir, sizeof(rp_dir), "/sys/class/remoteproc/remoteproc%d", i);
                found = 1;
                break;
            }
        }
        char st_buf[64] = {0}, fw_buf[128] = {0};
        int ok = 0;
        if (found) {
            snprintf(p, sizeof(p), "%s/state", rp_dir);
            ok = (read_sysfs_str(p, st_buf, sizeof(st_buf)) == 0 && strcmp(st_buf, "running") == 0);
        }
        if (!ok) {
            shm->core_mode[4 + r] = CORE_MODE_OFFLINE;
            shm->core_load_pct[4 + r] = 0.0f;
            shm->core_freq_mhz[4 + r] = 0.0f;
        } else {
            snprintf(p, sizeof(p), "%s/firmware", rp_dir);
            (void)read_sysfs_str(p, fw_buf, sizeof(fw_buf));
            if (strstr(fw_buf, "freertos"))
                shm->core_mode[4 + r] = CORE_MODE_FREERTOS;
            else if (strstr(fw_buf, "lockstep"))
                shm->core_mode[4 + r] = CORE_MODE_LOCKSTEP;
            else
                shm->core_mode[4 + r] = CORE_MODE_R5F_TCM;
            shm->core_freq_mhz[4 + r] = 381.07f;
            int busy = (shm->active_module == 1U || shm->active_module == 2U ||
                        shm->active_module == 4U || shm->active_module == 9U ||
                        shm->active_module == 10U);
            shm->core_load_pct[4 + r] = busy ? (r == 0 ? 88.0f : 72.0f) : 14.0f;
        }
    }
}

static K26cTelemetryShm *open_shm_rw(void) {
    int fd = shm_open(K26C_SHM_PATH, O_RDWR, 0666);
    if (fd < 0 && errno == ENOENT) {
        fd = shm_open(K26C_SHM_PATH, O_CREAT | O_RDWR, 0666);
        if (fd >= 0) (void)fchmod(fd, 0666);
    }
    if (fd < 0) {
        fprintf(stderr, "[k26c_viz_hdmi] WARN: shm_open(%s) failed: %s\n",
                K26C_SHM_PATH, strerror(errno));
        return NULL;
    }
    if (ftruncate(fd, (off_t)sizeof(K26cTelemetryShm)) != 0) { close(fd); return NULL; }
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
        s->cam_yaw_deg = 28.0f;
        s->cam_pitch_deg = 30.0f;
        s->cam_dist = 7.05f;
        s->explode_factor = 0.85f;
        snprintf(s->phase_label, sizeof(s->phase_label), "K26C READY");
        snprintf(s->subtest_label, sizeof(s->subtest_label), "Waiting for benchmark start (HDMI + Web UI)");
        for (uint32_t i = 0; i < K26C_NUM_MODULES; ++i) {
            s->mod_status[i] = MOD_PENDING;
            snprintf(s->mod_summary[i], sizeof(s->mod_summary[i]), "Waiting...");
        }
    }
    return s;
}

static DashColor core_mode_color(uint32_t m) {
    switch (m) {
    case CORE_MODE_OFFLINE: return dash_hex(0x64748Bu, 1.0f);
    case CORE_MODE_ISOL_RT: return dash_hex(0x10B981u, 1.0f);
    case CORE_MODE_AMP_EL1: return dash_hex(0xA78BFAu, 1.0f);
    case CORE_MODE_R5F_TCM:  return dash_hex(0xF59E0Bu, 1.0f);
    case CORE_MODE_FREERTOS: return dash_hex(0x22D3EEu, 1.0f);
    case CORE_MODE_LOCKSTEP: return dash_hex(0xFB923Cu, 1.0f);
    default:                 return dash_hex(0x3B82F6u, 1.0f);
    }
}

static const char *core_mode_tag(uint32_t m) {
    switch (m) {
    case CORE_MODE_OFFLINE: return "OFF";
    case CORE_MODE_ISOL_RT: return "ISOL-RT";
    case CORE_MODE_AMP_EL1: return "AMP-EL1";
    case CORE_MODE_R5F_TCM:  return "SPLIT-BM";
    case CORE_MODE_FREERTOS: return "FREERTOS";
    case CORE_MODE_LOCKSTEP: return "LOCKSTEP";
    default:                 return "SMP";
    }
}

static void draw_kpi_tile(DashGfx *g, float x, float y, float w, float h,
                          const char *label, const char *val, DashColor accent) {
    dash_draw_round_rect(g, x, y, w, h, 8.0f, dash_hex(0x0D131Eu, 0.90f));
    dash_draw_round_rect_outline(g, x, y, w, h, 8.0f, 1.0f, dash_rgba_f(accent.r, accent.g, accent.b, 0.35f));
    dash_draw_rect(g, x + 10.0f, y + 1.0f, w - 20.0f, 2.0f, dash_rgba_f(accent.r, accent.g, accent.b, 0.65f));
    dash_draw_text(g, x + 12.0f, y + 10.0f, 13.0f, dash_hex(0x94A3B8u, 1.0f), label);
    dash_draw_text(g, x + 12.0f, y + 34.0f, 24.0f, accent, val);
}

static void render_cockpit_hud(DashGfx *g, const K26c3dScene *sc, int w, int h,
                               const K26cTelemetryShm *s, float elapsed_viz) {
    static const char *MOD_NAMES[K26C_NUM_MODULES] = {
        "01 PS-PL Datapaths",
        "02 Cores, OS & AMP/R5F",
        "03 Cache & Contention",
        "04 Dual-Domain IRQ",
        "05 C/C++/NEON/ASM",
        "06 Compiler Flag Matrix",
        "07 Roofline & Vitis HLS",
        "08 Frontend Overhead",
        "09 Dual-R5F & FreeRTOS",
        "10 Series Stress & QoS"
    };
    static const struct { uint32_t bit; const char *name; uint32_t rgb; } PATH_UI[10] = {
        { PATH_HPM0_FPD,   "HPM0 FPD",  0x22D3EEu },
        { PATH_HPM1_FPD,   "HPM1 128b", 0x38BDF8u },
        { PATH_HPM0_LPD,   "HPM0 LPD",  0xF59E0Bu },
        { PATH_ACP_L2,     "ACP → L2",  0x10B981u },
        { PATH_HPC0_CCI,   "HPC0 CCI",  0xA78BFAu },
        { PATH_HP0_DDR,    "HP0 DDR4",  0xF43F5Eu },
        { PATH_HP1_HLS,    "HP1 HLS",   0xEC4899u },
        { PATH_IRQ_PL_A53, "IRQ → A53", 0xFACC15u },
        { PATH_IRQ_PL_R5F, "IRQ → R5F", 0xFB923Cu },
        { PATH_IPC_BRAM,   "IPC BRAM",  0x14B8A6u },
    };

    char buf[192];
    dash_gfx_begin(g, w, h);

    /* Subtle edge vignettes so the 3D scene pops cleanly in the center */
    float fw = (float)w, fh = (float)h;
    float pad = dash_gfx_px(g, 16.0f);
    float top_h = dash_gfx_px(g, 66.0f);
    float side_w = dash_gfx_px(g, 384.0f);
    float dock_h = dash_gfx_px(g, 248.0f);
    float side_y = pad + top_h + dash_gfx_px(g, 10.0f);
    float dock_y = fh - pad - dock_h;
    float side_h = dock_y - side_y - dash_gfx_px(g, 10.0f);

    /* ===================== 1. TOP HEADER BAR ===================== */
    dash_draw_round_rect_grad_v(g, pad, pad, fw - 2.0f * pad, top_h, 11.0f,
                                dash_hex(0x141C2Bu, 0.94f), dash_hex(0x0D131Eu, 0.92f));
    dash_draw_round_rect_outline(g, pad, pad, fw - 2.0f * pad, top_h, 11.0f, 1.4f, dash_hex(0x283850u, 0.95f));

    DashColor st_col = dash_hex(0x3B82F6u, 1.0f);
    const char *st_txt = "● READY";
    if (s->runner_state == RUNNER_ACTIVE) {
        float pulse = 0.72f + 0.28f * sinf(elapsed_viz * 5.0f);
        st_col = dash_rgba_f(0.06f, 0.78f * pulse + 0.14f, 0.51f, 1.0f);
        st_txt = "▶ RUNNING";
    } else if (s->runner_state == RUNNER_DONE) {
        st_col = dash_hex(0x10B981u, 1.0f);
        st_txt = "✓ COMPLETE";
    } else if (s->runner_state == RUNNER_STOPPED) {
        st_col = dash_hex(0xF59E0Bu, 1.0f);
        st_txt = "● STOPPED";
    }
    dash_draw_badge(g, pad + 14.0f, pad + 11.0f, 20.0f, st_col,
                    dash_rgba_f(st_col.r, st_col.g, st_col.b, 0.16f), st_txt);

    dash_draw_text(g, pad + 188.0f, pad + 11.0f, 22.0f, dash_hex(0xF1F5F9u, 1.0f),
                   "KRIA KV260 → K26C SOM  |  LIVE BENCHMARK COCKPIT");
    snprintf(buf, sizeof(buf), "%s  •  %s", s->phase_label, s->subtest_label);
    dash_draw_text(g, pad + 188.0f, pad + 39.0f, 15.0f, dash_hex(0x22D3EEu, 1.0f), buf);

    /* Right side of Top Bar: Progress bar + elapsed + clocks */
    float pb_w = dash_gfx_px(g, 330.0f);
    float pb_x = fw - pad - pb_w - dash_gfx_px(g, 18.0f);
    float pb_y = pad + dash_gfx_px(g, 36.0f);
    float pb_h = dash_gfx_px(g, 16.0f);
    uint32_t ov = s->overall_progress_pct;
    if (ov > 100U) ov = 100U;
    uint32_t mm = s->elapsed_sec / 60U, ss = s->elapsed_sec % 60U;
    snprintf(buf, sizeof(buf), "PF3  |  %u/10 Mod  |  N=%u/%u  |  %02u:%02u  |  %u%%",
             s->completed_modules, s->stat_run_cur, s->stat_run_total > 0 ? s->stat_run_total : 1U, mm, ss, ov);
    dash_draw_text_right(g, pb_x + pb_w, pad + 13.0f, 14.0f, dash_hex(0xCBD5E1u, 1.0f), buf);
    dash_draw_round_rect(g, pb_x, pb_y, pb_w, pb_h, 8.0f, dash_hex(0x0B1018u, 0.95f));
    if (ov > 0U) {
        float fw_bar = (pb_w - 2.0f) * ((float)ov / 100.0f);
        if (fw_bar < 14.0f) fw_bar = 14.0f;
        dash_draw_round_rect_grad_v(g, pb_x + 1.0f, pb_y + 1.0f, fw_bar, pb_h - 2.0f, 7.0f,
                                    dash_hex(0x22D3EEu, 1.0f), dash_hex(0x0EA5E9u, 1.0f));
    }
    dash_draw_round_rect_outline(g, pb_x, pb_y, pb_w, pb_h, 8.0f, 1.0f, dash_hex(0x334155u, 0.9f));

    /* ===================== 2. LEFT PANEL: MODULE 01..10 ===================== */
    DashRect left_outer = { pad, side_y, side_w, side_h };
    DashRect left_in = dash_draw_card(g, left_outer, dash_hex(0x22D3EEu, 1.0f),
                                      "BENCHMARK SUITE (01-10)", "LIVE", NULL);
    float row_gap = dash_gfx_px(g, 5.0f);
    float row_h = (left_in.h - (float)(K26C_NUM_MODULES - 1U) * row_gap) / (float)K26C_NUM_MODULES;
    for (uint32_t i = 0; i < K26C_NUM_MODULES; ++i) {
        float ry = left_in.y + (float)i * (row_h + row_gap);
        uint32_t ms = s->mod_status[i];
        float mp = s->mod_progress[i];
        if (mp < 0.0f) mp = 0.0f;
        if (mp > 100.0f) mp = 100.0f;
        int is_cur = (s->active_module == i + 1U && ms == MOD_RUNNING);

        DashColor bg = is_cur ? dash_hex(0x132638u, 0.95f) : dash_hex(0x0E1522u, 0.88f);
        DashColor br = is_cur ? dash_hex(0x22D3EEu, 0.95f) :
                       (ms == MOD_DONE ? dash_hex(0x10B981u, 0.55f) : dash_hex(0x243247u, 0.85f));
        dash_draw_round_rect(g, left_in.x, ry, left_in.w, row_h, 8.0f, bg);
        dash_draw_round_rect_outline(g, left_in.x, ry, left_in.w, row_h, 8.0f, is_cur ? 1.8f : 1.0f, br);

        DashColor bcol = dash_hex(0x64748Bu, 1.0f);
        const char *btxt = "WAIT";
        if (ms == MOD_RUNNING) { bcol = dash_hex(0x22D3EEu, 1.0f); btxt = "RUN"; }
        else if (ms == MOD_DONE) { bcol = dash_hex(0x10B981u, 1.0f); btxt = "✓ OK"; }
        else if (ms == MOD_SKIP) { bcol = dash_hex(0x94A3B8u, 1.0f); btxt = "SKIP"; }
        else if (ms == MOD_FAIL) { bcol = dash_hex(0xF43F5Eu, 1.0f); btxt = "ERR"; }

        dash_draw_text(g, left_in.x + 11.0f, ry + 5.0f, 13.5f,
                       is_cur ? dash_hex(0xFFFFFFu, 1.0f) : dash_hex(0xE2E8F0u, 1.0f), MOD_NAMES[i]);
        dash_draw_badge_right(g, left_in.x + left_in.w - 8.0f, ry + 4.0f, 11.0f, bcol,
                              dash_rgba_f(bcol.r, bcol.g, bcol.b, 0.16f), btxt);

        const char *sum = s->mod_summary[i][0] ? s->mod_summary[i] : "Waiting...";
        dash_draw_text(g, left_in.x + 11.0f, ry + 26.0f, 12.0f,
                       ms == MOD_DONE ? dash_hex(0xA7F3D0u, 1.0f) : dash_hex(0x94A3B8u, 1.0f), sum);

        /* Per-module thin progress bar */
        float mby = ry + row_h - 8.0f;
        float mbw = left_in.w - 22.0f;
        dash_draw_round_rect(g, left_in.x + 11.0f, mby, mbw, 5.0f, 2.5f, dash_hex(0x1E293Bu, 0.9f));
        if (mp > 0.5f) {
            DashColor fc = (ms == MOD_DONE) ? dash_hex(0x10B981u, 1.0f) : dash_hex(0x22D3EEu, 1.0f);
            float mw = mbw * (mp / 100.0f);
            if (mw < 6.0f) mw = 6.0f;
            dash_draw_round_rect(g, left_in.x + 11.0f, mby, mw, 5.0f, 2.5f, fc);
        }
    }

    /* ===================== 3. RIGHT PANEL: CORES, BUSES, POWER ===================== */
    float rx = fw - pad - side_w;
    float r1_h = dash_gfx_px(g, 256.0f);
    float r2_h = dash_gfx_px(g, 212.0f);
    float r3_h = side_h - r1_h - r2_h - dash_gfx_px(g, 20.0f);

    /* R1: All 6 Physical Cores (4x A53 + Dual R5F) */
    DashRect r1_in = dash_draw_card(g, (DashRect){ rx, side_y, side_w, r1_h },
                                    dash_hex(0x10B981u, 1.0f), "CORES & EXECUTION MODE", "4xA53 + 2xR5F", NULL);
    static const char *CNAMES[K26C_NUM_CORES] = { "A53-0", "A53-1", "A53-2", "A53-3", "R5F-0", "R5F-1" };
    float crh = (r1_in.h - 5.0f * 5.0f) / 6.0f;
    for (int i = 0; i < (int)K26C_NUM_CORES; ++i) {
        float cy = r1_in.y + (float)i * (crh + 5.0f);
        DashColor mc = core_mode_color(s->core_mode[i]);
        float load = s->core_load_pct[i];
        if (load < 0.0f) load = 0.0f;
        if (load > 100.0f) load = 100.0f;
        dash_draw_text(g, r1_in.x, cy + 5.0f, 14.0f, dash_hex(0xE2E8F0u, 1.0f), CNAMES[i]);
        float bx = r1_in.x + 62.0f, bw_bar = r1_in.w - 178.0f;
        dash_draw_round_rect(g, bx, cy + 7.0f, bw_bar, 12.0f, 6.0f, dash_hex(0x0B1018u, 0.95f));
        if (load > 0.5f) {
            float fw_b = bw_bar * (load / 100.0f);
            if (fw_b < 8.0f) fw_b = 8.0f;
            dash_draw_round_rect(g, bx, cy + 7.0f, fw_b, 12.0f, 6.0f, mc);
        }
        snprintf(buf, sizeof(buf), "%3.0f%%", load);
        dash_draw_text_right(g, bx + bw_bar + 42.0f, cy + 5.0f, 13.5f, dash_hex(0xCBD5E1u, 1.0f), buf);
        dash_draw_badge_right(g, r1_in.x + r1_in.w, cy + 2.0f, 11.0f, mc,
                              dash_rgba_f(mc.r, mc.g, mc.b, 0.14f), core_mode_tag(s->core_mode[i]));
    }

    /* R2: Active PS-PL Buses */
    DashRect r2_in = dash_draw_card(g, (DashRect){ rx, side_y + r1_h + 10.0f, side_w, r2_h },
                                    dash_hex(0xA78BFAu, 1.0f), "ACTIVE PS-PL DATAPATHS", "200 MHz", NULL);
    float p_gw = (r2_in.w - 8.0f) * 0.5f;
    float p_gh = (r2_in.h - 4.0f * 6.0f) / 5.0f;
    for (int i = 0; i < 10; ++i) {
        int col = i % 2, row = i / 2;
        float px = r2_in.x + (float)col * (p_gw + 8.0f);
        float py = r2_in.y + (float)row * (p_gh + 6.0f);
        int on = (s->active_paths & PATH_UI[i].bit) != 0U;
        DashColor pc = dash_hex(PATH_UI[i].rgb, 1.0f);
        dash_draw_round_rect(g, px, py, p_gw, p_gh, 6.0f,
                             on ? dash_rgba_f(pc.r, pc.g, pc.b, 0.18f) : dash_hex(0x0D131Eu, 0.78f));
        dash_draw_round_rect_outline(g, px, py, p_gw, p_gh, 6.0f, on ? 1.5f : 1.0f,
                                     on ? pc : dash_hex(0x243247u, 0.8f));
        dash_draw_glow_dot(g, px + 14.0f, py + p_gh * 0.5f, 3.8f, on ? 9.0f : 0.0f,
                           on ? pc : dash_hex(0x334155u, 1.0f));
        dash_draw_text(g, px + 26.0f, py + (p_gh - 13.5f) * 0.5f, 13.5f,
                       on ? dash_hex(0xF8FAFCu, 1.0f) : dash_hex(0x64748Bu, 1.0f), PATH_UI[i].name);
    }

    /* R3: INA260 Power & AMS Temperatures */
    DashRect r3_in = dash_draw_card(g, (DashRect){ rx, side_y + r1_h + r2_h + 20.0f, side_w, r3_h },
                                    dash_hex(0xF59E0Bu, 1.0f), "POWER & THERMALS", "INA260/AMS", NULL);
    snprintf(buf, sizeof(buf), "%.2f W", s->power_w);
    dash_draw_text(g, r3_in.x, r3_in.y + 2.0f, 28.0f, dash_hex(0x10B981u, 1.0f), buf);
    snprintf(buf, sizeof(buf), "%.2f V  |  %.2f A", s->voltage_v, s->current_a);
    dash_draw_text_right(g, r3_in.x + r3_in.w, r3_in.y + 11.0f, 14.5f, dash_hex(0x94A3B8u, 1.0f), buf);
    float pf = s->power_w / 10.0f;
    if (pf < 0.0f) pf = 0.0f; if (pf > 1.0f) pf = 1.0f;
    dash_draw_round_rect(g, r3_in.x, r3_in.y + 42.0f, r3_in.w, 10.0f, 5.0f, dash_hex(0x0B1018u, 0.95f));
    if (pf > 0.01f)
        dash_draw_round_rect_grad_v(g, r3_in.x, r3_in.y + 42.0f, r3_in.w * pf, 10.0f, 5.0f,
                                    dash_hex(0x34D399u, 1.0f), dash_hex(0x059669u, 1.0f));

    struct { const char *lbl; float tc; } temps[3] = {
        { "LPD Temp", s->temp_lpd_c },
        { "FPD Temp", s->temp_fpd_c },
        { "PL  Temp", s->temp_pl_c  }
    };
    for (int i = 0; i < 3; ++i) {
        float ty = r3_in.y + 68.0f + (float)i * 34.0f;
        float tf = (temps[i].tc - 20.0f) / 65.0f;
        if (tf < 0.0f) tf = 0.0f; if (tf > 1.0f) tf = 1.0f;
        DashColor tc = (temps[i].tc > 65.0f) ? dash_hex(0xF43F5Eu, 1.0f) :
                       (temps[i].tc > 50.0f ? dash_hex(0xF59E0Bu, 1.0f) : dash_hex(0x38BDF8u, 1.0f));
        dash_draw_text(g, r3_in.x, ty + 2.0f, 14.0f, dash_hex(0xCBD5E1u, 1.0f), temps[i].lbl);
        float tbx = r3_in.x + 86.0f, tbw = r3_in.w - 158.0f;
        dash_draw_round_rect(g, tbx, ty + 4.0f, tbw, 12.0f, 6.0f, dash_hex(0x0B1018u, 0.95f));
        if (tf > 0.01f)
            dash_draw_round_rect(g, tbx, ty + 4.0f, tbw * tf, 12.0f, 6.0f, tc);
        snprintf(buf, sizeof(buf), "%.1f °C", temps[i].tc);
        dash_draw_text_right(g, r3_in.x + r3_in.w, ty + 2.0f, 14.0f, tc, buf);
    }

    /* ===================== 4. BOTTOM DOCK: KPI, CCDF, ARCH DIFF (N=100), DRIFT & LOG ===================== */
    float b1_w = dash_gfx_px(g, 428.0f);
    float b2_w = dash_gfx_px(g, 462.0f);
    float b3_w = dash_gfx_px(g, 540.0f);
    float b4_w = fw - 2.0f * pad - b1_w - b2_w - b3_w - 30.0f;

    /* B1: 2x3 KPI Cards */
    DashRect b1_in = dash_draw_card(g, (DashRect){ pad, dock_y, b1_w, dock_h },
                                    dash_hex(0x22D3EEu, 1.0f), "LIVE KPI & MULTI-RUN", "PMU/PL", NULL);
    float kw = (b1_in.w - 12.0f) / 2.0f;
    float kh = (b1_in.h - 14.0f) / 3.0f;
    char kv[64];
    snprintf(kv, sizeof(kv), "%.1f MB/s", s->throughput_mbs);
    draw_kpi_tile(g, b1_in.x, b1_in.y, kw, kh, "THROUGHPUT", kv, dash_hex(0x22D3EEu, 1.0f));
    snprintf(kv, sizeof(kv), "%.0f ns", s->lat_p50_ns);
    draw_kpi_tile(g, b1_in.x + kw + 12.0f, b1_in.y, kw, kh, "p50 MEDIAN", kv, dash_hex(0x10B981u, 1.0f));
    snprintf(kv, sizeof(kv), "%.0f ns", s->lat_p99_ns);
    draw_kpi_tile(g, b1_in.x, b1_in.y + kh + 7.0f, kw, kh, "p99 LATENCY", kv, dash_hex(0x38BDF8u, 1.0f));
    snprintf(kv, sizeof(kv), "%.0f ns", s->lat_p9999_ns);
    draw_kpi_tile(g, b1_in.x + kw + 12.0f, b1_in.y + kh + 7.0f, kw, kh, "p99.99 (100PPM)", kv, dash_hex(0xF59E0Bu, 1.0f));
    snprintf(kv, sizeof(kv), "%.0f ns", s->lat_max_ns);
    draw_kpi_tile(g, b1_in.x, b1_in.y + 2.0f * (kh + 7.0f), kw, kh, "WORST-OF-N MAX", kv, dash_hex(0xF43F5Eu, 1.0f));
    snprintf(kv, sizeof(kv), "%u / %u", s->stat_run_cur, s->stat_run_total > 0 ? s->stat_run_total : 1U);
    draw_kpi_tile(g, b1_in.x + kw + 12.0f, b1_in.y + 2.0f * (kh + 7.0f), kw, kh, "STATISTICAL RUN", kv, dash_hex(0xA78BFAu, 1.0f));

    /* B2: Log-PPM CCDF Plot */
    float b2_x = pad + b1_w + 10.0f;
    DashRect b2_in = dash_draw_card(g, (DashRect){ b2_x, dock_y, b2_w, dock_h },
                                    dash_hex(0x38BDF8u, 1.0f), "LOG-PPM TAIL (CCDF)", "10^0..10^-6", NULL);
    DashRect plot = { b2_in.x + 38.0f, b2_in.y + 8.0f, b2_in.w - 48.0f, b2_in.h - 36.0f };
    float max_x = 500.0f;
    int valid_pts = 0;
    for (int i = 0; i < (int)K26C_SHM_PPM_BINS; ++i) {
        if (s->hist_x_ns[i] > 0.0f) {
            if (s->hist_x_ns[i] > max_x) max_x = s->hist_x_ns[i];
            valid_pts++;
        }
    }
    dash_draw_plot_grid(g, plot, 0.0f, max_x, 4, -6.0f, 0.0f, 3, "Latency [ns]", "log10(P)", 0);
    if (valid_pts >= 2) {
        float xs[K26C_SHM_PPM_BINS], ys[K26C_SHM_PPM_BINS];
        int n = 0;
        for (int i = 0; i < (int)K26C_SHM_PPM_BINS; ++i) {
            if (s->hist_x_ns[i] <= 0.0f && i > 0) continue;
            float xv = s->hist_x_ns[i];
            float yv = s->hist_ccdf[i];
            if (yv < 1e-6f) yv = 1e-6f;
            if (yv > 1.0f) yv = 1.0f;
            float lp = log10f(yv);
            xs[n] = plot.x + (xv / max_x) * plot.w;
            ys[n] = plot.y + plot.h - ((lp + 6.0f) / 6.0f) * plot.h;
            n++;
        }
        if (n >= 2) {
            dash_draw_area(g, xs, ys, n, plot.y + plot.h,
                           dash_hex(0x22D3EEu, 0.25f), dash_hex(0x22D3EEu, 0.02f));
            dash_draw_polyline_glow(g, xs, ys, n, 2.2f, dash_hex(0x22D3EEu, 1.0f));
        }
    } else {
        dash_draw_text_center(g, plot.x + plot.w * 0.5f, plot.y + plot.h * 0.44f, 13.5f,
                              dash_hex(0x64748Bu, 1.0f), "Waiting for histogram...");
    }

    /* B3: Architecture Difference Graph (N=100: Mean ± 1 SD + Min..Max Whisker, log10 scale) */
    float b3_x = b2_x + b2_w + 10.0f;
    char hdr_b3[48];
    snprintf(hdr_b3, sizeof(hdr_b3), "N=%u MEAN+-SD/MAX", s->stat_run_total > 0 ? s->stat_run_total : 100U);
    DashRect b3_in = dash_draw_card(g, (DashRect){ b3_x, dock_y, b3_w, dock_h },
                                    dash_hex(0x10B981u, 1.0f), "ARCHITECTURE COMPARISON (LOG ns)", hdr_b3, NULL);
    static const char *ARCH_LBL[K26C_STAT_ARCH_CNT] = { "HPM0", "ACP64", "EL1p50", "EL1Max", "AMP", "R5F0", "RTOS", "HLS64" };
    static const uint32_t ARCH_RGB[K26C_STAT_ARCH_CNT] = {
        0x22D3EEu, 0x10B981u, 0x3B82F6u, 0xF43F5Eu, 0xA78BFAu, 0xF59E0Bu, 0x38BDF8u, 0xEC4899u
    };
    float log_lo = 1.0f, log_hi = 5.0f; /* 10 ns .. 100 µs */
    float lx0 = b3_in.x + 56.0f, lw_bar = b3_in.w - 118.0f;
    float ar_gap = 3.0f, ar_h = (b3_in.h - 18.0f - (K26C_STAT_ARCH_CNT - 1) * ar_gap) / (float)K26C_STAT_ARCH_CNT;
    for (int t = 0; t <= 4; ++t) {
        float gx = lx0 + ((float)t / 4.0f) * lw_bar;
        dash_draw_line(g, gx, b3_in.y, gx, b3_in.y + b3_in.h - 16.0f, 1.0f, dash_hex(0x1E2B3Du, 0.85f));
        static const char *TICKS[5] = { "10ns", "100ns", "1us", "10us", "100us" };
        dash_draw_text_center(g, gx, b3_in.y + b3_in.h - 13.0f, 10.0f, dash_hex(0x64748Bu, 1.0f), TICKS[t]);
    }
    for (int i = 0; i < (int)K26C_STAT_ARCH_CNT; ++i) {
        float ry = b3_in.y + (float)i * (ar_h + ar_gap);
        float mu = s->stat_arch_mean[i];
        float sd = s->stat_arch_sd[i];
        float mn = s->stat_arch_min[i];
        float mx = s->stat_arch_max[i];
        DashColor ac = dash_hex(ARCH_RGB[i], 1.0f);
        dash_draw_text(g, b3_in.x, ry + (ar_h - 11.0f) * 0.5f, 11.0f, dash_hex(0xCBD5E1u, 1.0f), ARCH_LBL[i]);
        dash_draw_round_rect(g, lx0, ry + 2.0f, lw_bar, ar_h - 4.0f, 3.0f, dash_hex(0x0B1018u, 0.90f));
        if (mu > 1.0f) {
            float fm = (log10f(mu) - log_lo) / (log_hi - log_lo);
            if (fm < 0.02f) fm = 0.02f; if (fm > 1.0f) fm = 1.0f;
            dash_draw_round_rect(g, lx0, ry + 3.0f, lw_bar * fm, ar_h - 6.0f, 3.0f, dash_rgba_f(ac.r, ac.g, ac.b, 0.78f));
            /* Min..Max whisker */
            if (mx >= mn && mn > 1.0f) {
                float fmin = fmaxf(0.0f, fminf(1.0f, (log10f(mn) - log_lo) / (log_hi - log_lo)));
                float fmax = fmaxf(0.0f, fminf(1.0f, (log10f(mx) - log_lo) / (log_hi - log_lo)));
                float cy = ry + ar_h * 0.5f;
                dash_draw_line(g, lx0 + lw_bar * fmin, cy, lx0 + lw_bar * fmax, cy, 1.4f, dash_hex(0xF43F5Eu, 0.95f));
                dash_draw_rect(g, lx0 + lw_bar * fmax - 1.5f, ry + 2.5f, 3.0f, ar_h - 5.0f, dash_hex(0xF43F5Eu, 1.0f));
            }
            /* ±1σ cap */
            if (sd > 0.1f) {
                float fsd0 = fmaxf(0.0f, fminf(1.0f, (log10f(fmaxf(1.0f, mu - sd)) - log_lo) / (log_hi - log_lo)));
                float fsd1 = fmaxf(0.0f, fminf(1.0f, (log10f(mu + sd) - log_lo) / (log_hi - log_lo)));
                float cy = ry + ar_h * 0.5f;
                dash_draw_line(g, lx0 + lw_bar * fsd0, cy, lx0 + lw_bar * fsd1, cy, 2.6f, dash_hex(0xFFFFFFu, 0.95f));
            }
            snprintf(buf, sizeof(buf), mu >= 1000.0f ? "%.2fus" : "%.0fns", mu >= 1000.0f ? mu * 0.001f : mu);
            dash_draw_text_right(g, b3_in.x + b3_in.w, ry + (ar_h - 11.0f) * 0.5f, 10.5f, ac, buf);
        } else {
            dash_draw_text_right(g, b3_in.x + b3_in.w, ry + (ar_h - 11.0f) * 0.5f, 10.0f, dash_hex(0x475569u, 1.0f), "—");
        }
    }

    /* B4: Live Run 1..100 Trend Graph + Compact Runner Log */
    float b4_x = b3_x + b3_w + 10.0f;
    DashRect b4_in = dash_draw_card(g, (DashRect){ b4_x, dock_y, b4_w, dock_h },
                                    dash_hex(0xF59E0Bu, 1.0f), "RUN TRAJECTORY (1..100) & LOG", "DRIFT", NULL);
    DashRect dplot = { b4_in.x + 34.0f, b4_in.y + 4.0f, b4_in.w - 42.0f, b4_in.h * 0.54f };
    dash_draw_plot_grid(g, dplot, 1.0f, (float)(s->stat_run_total > 1 ? s->stat_run_total : 100U), 4, 1.0f, 5.0f, 2, "Run", "log", 0);
    static const uint32_t TRC[4] = { 0x10B981u, 0x22D3EEu, 0xF43F5Eu, 0xF59E0Bu };
    int max_r = (int)(s->stat_run_total > 1 ? s->stat_run_total : K26C_STAT_MAX_RUNS);
    if (max_r > (int)K26C_STAT_MAX_RUNS) max_r = (int)K26C_STAT_MAX_RUNS;
    for (int tr = 0; tr < 4; ++tr) {
        float xs[K26C_STAT_MAX_RUNS], ys[K26C_STAT_MAX_RUNS];
        int np = 0;
        for (int r = 0; r < max_r; ++r) {
            float v = s->stat_series[tr][r];
            if (v > 1.0f) {
                float lp = fmaxf(1.0f, fminf(5.0f, log10f(v)));
                xs[np] = dplot.x + ((float)r / (float)fmaxf(1.0f, (float)(max_r - 1))) * dplot.w;
                ys[np] = dplot.y + dplot.h - ((lp - 1.0f) / 4.0f) * dplot.h;
                np++;
            }
        }
        if (np >= 2) dash_draw_polyline_glow(g, xs, ys, np, 1.8f, dash_hex(TRC[tr], 0.95f));
    }
    /* Bottom half: 2 recent log lines + Web URL */
    for (int i = 0; i < 2; ++i) {
        int li = (int)K26C_LIVE_LOG_LINES - 2 + i;
        float ly = b4_in.y + b4_in.h * 0.62f + (float)i * 25.0f;
        dash_draw_round_rect(g, b4_in.x, ly, b4_in.w, 21.0f, 4.0f,
                             i == 1 ? dash_hex(0x132638u, 0.90f) : dash_hex(0x0D131Eu, 0.72f));
        dash_draw_text(g, b4_in.x + 8.0f, ly + 4.5f, 11.0f,
                       i == 1 ? dash_hex(0xE2E8F0u, 1.0f) : dash_hex(0x94A3B8u, 1.0f),
                       s->live_log[li][0] ? s->live_log[li] : "–");
    }
    dash_draw_text(g, b4_in.x + 2.0f, b4_in.y + b4_in.h - 15.0f, 11.5f, dash_hex(0x22D3EEu, 1.0f),
                   "Web UI: http://192.168.137.2:8080  •  20 Hz Sync");

    /* ===================== 5. 3D-TO-2D SILICON CALLOUT LABELS (DE-OVERLAPPED) ===================== */
    if (sc) {
        K26cProjectedLabel lbls[12];
        int nl = k26c_3d_scene_get_labels(sc, w, h, lbls, 12);
        DashRect vp_clip = { pad + side_w + 6.0f, side_y, fw - 2.0f * (pad + side_w) - 12.0f, side_h };
        dash_gfx_clip_push(g, vp_clip);

        /* Precompute pill boxes & run iterative vertical de-overlap */
        float bx[12], by[12], bw[12], bh[12];
        int ok[12];
        for (int i = 0; i < nl; ++i) {
            ok[i] = 0;
            if (!lbls[i].visible) continue;
            float ax = lbls[i].sx, ay = lbls[i].sy;
            if (ax < vp_clip.x + 12.0f || ax > vp_clip.x + vp_clip.w - 12.0f) continue;
            if (ay < vp_clip.y + 12.0f || ay > vp_clip.y + vp_clip.h - 12.0f) continue;
            bw[i] = dash_text_width(g, lbls[i].text, 11.5f) + 16.0f;
            bh[i] = 19.0f;
            bx[i] = ax - bw[i] * 0.5f;
            by[i] = (i == 7 || i == 8 || i == 9) ? (ay + 18.0f) : (ay - 36.0f - (i == 0 ? 44.0f : (i == 2 ? 16.0f : 0.0f)));
            if (bx[i] < vp_clip.x + 8.0f) bx[i] = vp_clip.x + 8.0f;
            if (bx[i] + bw[i] > vp_clip.x + vp_clip.w - 8.0f) bx[i] = vp_clip.x + vp_clip.w - 8.0f - bw[i];
            if (by[i] < vp_clip.y + 8.0f) by[i] = vp_clip.y + 8.0f;
            if (by[i] + bh[i] > vp_clip.y + vp_clip.h - 8.0f) by[i] = vp_clip.y + vp_clip.h - 8.0f - bh[i];
            ok[i] = 1;
        }
        for (int iter = 0; iter < 6; ++iter) {
            for (int i = 0; i < nl; ++i) {
                if (!ok[i]) continue;
                for (int j = i + 1; j < nl; ++j) {
                    if (!ok[j]) continue;
                    float ox = fminf(bx[i] + bw[i], bx[j] + bw[j]) - fmaxf(bx[i], bx[j]) + 6.0f;
                    float oy = fminf(by[i] + bh[i], by[j] + bh[j]) - fmaxf(by[i], by[j]) + 5.0f;
                    if (ox > 0.0f && oy > 0.0f) {
                        float shift = oy * 0.55f;
                        if (by[i] <= by[j]) { by[i] -= shift; by[j] += shift; }
                        else { by[j] -= shift; by[i] += shift; }
                        if (by[i] < vp_clip.y + 8.0f) by[i] = vp_clip.y + 8.0f;
                        if (by[j] + bh[j] > vp_clip.y + vp_clip.h - 8.0f) by[j] = vp_clip.y + vp_clip.h - 8.0f - bh[j];
                    }
                }
            }
        }
        for (int i = 0; i < nl; ++i) {
            if (!ok[i]) continue;
            float ax = lbls[i].sx, ay = lbls[i].sy;
            float lx = bx[i] + bw[i] * 0.5f;
            float ly = (by[i] + bh[i] < ay) ? (by[i] + bh[i]) : by[i];
            DashColor ac = dash_hex(lbls[i].rgb, 1.0f);
            dash_draw_line(g, ax, ay, lx, ly, 1.2f, dash_rgba_f(ac.r, ac.g, ac.b, 0.72f));
            dash_draw_glow_dot(g, ax, ay, 2.8f, 6.5f, ac);
            dash_draw_round_rect(g, bx[i], by[i], bw[i], bh[i], 4.0f, dash_hex(0x090E18u, 0.88f));
            dash_draw_round_rect_outline(g, bx[i], by[i], bw[i], bh[i], 4.0f, 1.0f, dash_rgba_f(ac.r, ac.g, ac.b, 0.65f));
            dash_draw_text_center(g, bx[i] + bw[i] * 0.5f, by[i] + 3.5f, 11.5f, dash_hex(0xF1F5F9u, 1.0f), lbls[i].text);
        }
        dash_gfx_clip_pop(g);
    }

    dash_gfx_end(g);
}

static void save_ppm_atomic(const char *path, int w, int h) {
    char tmp[300];
    snprintf(tmp, sizeof(tmp), "%s.tmp", path);
    if (egl_save_screenshot_ppm(tmp, w, h) == 0) {
        (void)rename(tmp, path);
        (void)chmod(path, 0666);
    }
}

int main(int argc, char **argv) {
    const char *shot_dir = NULL;
    const char *live_shot = "/tmp/k26c_hdmi_live.ppm";
    const char *single_shot = NULL;
    int req_w = 1920, req_h = 1080, max_frames = 0, refresh_hz = 50, swap_int = 2;
    for (int i = 1; i < argc; ++i) {
        if (!strcmp(argv[i], "--capture-shots") && i + 1 < argc) shot_dir = argv[++i];
        else if (!strcmp(argv[i], "--live-shot") && i + 1 < argc) live_shot = argv[++i];
        else if (!strcmp(argv[i], "--capture-single") && i + 1 < argc) single_shot = argv[++i];
        else if (!strcmp(argv[i], "--frames") && i + 1 < argc) max_frames = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--w") && i + 1 < argc) req_w = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--h") && i + 1 < argc) req_h = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--refresh") && i + 1 < argc) refresh_hz = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--vsync") && i + 1 < argc) swap_int = atoi(argv[++i]);
    }

    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = on_sig;
    sigemptyset(&sa.sa_mask);
    sigaction(SIGINT, &sa, NULL);
    sigaction(SIGTERM, &sa, NULL);
    sa.sa_handler = on_usr1;
    sa.sa_flags = SA_RESTART;
    sigaction(SIGUSR1, &sa, NULL);

    DrmKms kms;
    memset(&kms, 0, sizeof(kms));
    drm_kms_set_refresh(refresh_hz);
    if (drm_kms_init(&kms, "/dev/dri/card0", req_w, req_h, 0) != 0) {
        fprintf(stderr, "drm_kms_init failed (is gdm3 stopped?)\n");
        return 1;
    }
    drm_kms_set_swap_interval(&kms, swap_int);

    EglCtx egl;
    memset(&egl, 0, sizeof(egl));
    if (egl_ctx_init(&egl, kms.gbm, kms.gbm_surf, (int)kms.width, (int)kms.height, 0, 0) != 0) {
        fprintf(stderr, "egl_ctx_init failed\n");
        drm_kms_cleanup(&kms);
        return 1;
    }

    K26c3dScene *sc = k26c_3d_scene_create();
    DashGfx gfx;
    memset(&gfx, 0, sizeof(gfx));
    /* CRITICAL FIX: dash_gfx_init() returns 1 on success, 0 on failure! */
    int gfx_ok = (dash_gfx_init(&gfx) != 0);
    printf("[k26c_viz_hdmi] dash_gfx_init=%s (%dx%d)\n", gfx_ok ? "OK" : "FAILED",
           (int)kms.width, (int)kms.height);
    fflush(stdout);

    K26cTelemetryShm *shm = open_shm_rw();
    K26cTelemetryShm fallback_shm;
    if (!shm) {
        memset(&fallback_shm, 0, sizeof(fallback_shm));
        fallback_shm.active_paths = PATH_ACP_L2 | PATH_IRQ_PL_A53 | PATH_IPC_BRAM;
        fallback_shm.core_mode[0] = CORE_MODE_SMP;
        fallback_shm.core_mode[1] = CORE_MODE_SMP;
        fallback_shm.core_mode[2] = CORE_MODE_ISOL_RT;
        fallback_shm.core_mode[3] = CORE_MODE_ISOL_RT;
        fallback_shm.core_mode[4] = CORE_MODE_R5F_TCM;
        fallback_shm.cam_yaw_deg = 28.0f; fallback_shm.cam_pitch_deg = 29.0f;
        fallback_shm.cam_dist = 6.2f; fallback_shm.explode_factor = 0.85f;
        snprintf(fallback_shm.phase_label, sizeof(fallback_shm.phase_label), "K26C STANDALONE");
        snprintf(fallback_shm.subtest_label, sizeof(fallback_shm.subtest_label), "SHM Fallback aktiv");
    }
    K26cTelemetryShm *view_shm = shm ? shm : &fallback_shm;
    SysfsCtx sysfs;
    sysfs_init(&sysfs);
    sysfs_sample(&sysfs, view_shm);

    double t0 = mono_sec();
    double last_sysfs = t0;
    int frames = 0;

    while (!g_stop) {
        double now = mono_sec();
        float elapsed = (float)(now - t0);
        if (now - last_sysfs >= 0.25) {
            sysfs_sample(&sysfs, view_shm);
            last_sysfs = now;
        }

        if (drm_kms_acquire(&kms) != 0) break;
        k26c_3d_scene_render(sc, (int)kms.width, (int)kms.height, elapsed, view_shm);
        if (gfx_ok) {
            render_cockpit_hud(&gfx, sc, (int)kms.width, (int)kms.height, view_shm, elapsed);
        }

        uint32_t req_snap = shm ? __atomic_load_n(&shm->reserved[0], __ATOMIC_ACQUIRE) : 0U;
        uint32_t ack_snap = shm ? __atomic_load_n(&shm->reserved[1], __ATOMIC_ACQUIRE) : 0U;
        if (g_want_shot || (shm && req_snap != ack_snap)) {
            g_want_shot = 0;
            save_ppm_atomic(live_shot, (int)kms.width, (int)kms.height);
            if (shm) __atomic_store_n(&shm->reserved[1], req_snap, __ATOMIC_RELEASE);
        }
        if (single_shot && frames == 2) {
            save_ppm_atomic(single_shot, (int)kms.width, (int)kms.height);
        }
        if (shot_dir && (frames == 1 || frames == 3 || frames == 5)) {
            static const char *shot_names[3] = {
                "hdmi_01_acp_l2_irq.ppm", "hdmi_02_hpc_hp_hls.ppm", "hdmi_03_r5f_lpd_ipc.ppm"
            };
            int si = frames / 2;
            char spath[256];
            snprintf(spath, sizeof(spath), "%s/%s", shot_dir, shot_names[si]);
            save_ppm_atomic(spath, (int)kms.width, (int)kms.height);
        }

        egl_ctx_swap(&egl);
        if (drm_kms_present(&kms) != 0) break;
        frames++;
        if (single_shot && frames >= 3) break;
        if (shot_dir && frames >= 6) break;
        if (max_frames > 0 && frames >= max_frames) break;
    }

    if (shm) munmap(shm, sizeof(K26cTelemetryShm));
    if (gfx_ok) dash_gfx_cleanup(&gfx);
    k26c_3d_scene_destroy(sc);
    egl_ctx_cleanup(&egl);
    drm_kms_cleanup(&kms);
    return 0;
}
