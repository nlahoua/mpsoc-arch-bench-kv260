/* SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0 */
/*
 * Authentic FreeRTOS Kernel V10.6.1 Benchmark on Cortex-R5F_0 (ATCM/BTCM)
 * Measures 3 real RTOS scheduler distributions via 64-bin histograms:
 *   1) freertos_v10_task_yield       : taskYIELD() ping-pong between two VFPv3-D16 tasks
 *   2) freertos_v10_queue_switch     : xQueueSend() -> preemptive switch to higher-prio xQueueReceive()
 *   3) freertos_v10_isr_queue_wakeup : 20 kHz PL IRQ (GIC 122) -> FreeRTOS_IRQ_Handler ->
 *                                      xQueueSendFromISR() + portYIELD_FROM_ISR() -> task wakeup!
 */
#include "FreeRTOS.h"
#include "task.h"
#include "queue.h"
#include "r5f_deep_shm.h"
#include "k26c_bench_regs.h"

extern uint32_t r5f_rtos_read_ccnt(void);

__attribute__((section(".k26c_r5f_mbox")))
static R5fDeepMbox g_mbox;

static inline void w32(uint32_t a, uint32_t v) { *(volatile uint32_t *)a = v; }
static inline uint32_t r32(uint32_t a) { return *(volatile uint32_t *)a; }

static QueueHandle_t g_q_task = NULL;
static QueueHandle_t g_q_isr  = NULL;

static volatile uint32_t g_phase = 0U; /* 0=idle, 1=yield, 2=queue, 3=isr_wakeup */
static volatile uint32_t g_target = 0U;
static volatile uint32_t g_count = 0U;
static volatile uint32_t g_t_stamp = 0U;
static volatile uint32_t g_mn, g_mx;
static volatile uint64_t g_sum;
static volatile uint32_t g_hist[R5D_HIST_BINS];
static volatile uint32_t g_isr_mode = 0U; /* 0=1kHz tick, 1=20kHz ISR->Queue test */
static volatile uint32_t g_pl_clk = 200000000U;
static volatile uint32_t g_seq_done = 0U;
static volatile uint32_t g_cmd_active = 0U;
static volatile uint32_t g_cmd_seq_seen = 0U;
static volatile uint32_t g_pl_lat_snap = 0U;
static volatile uint32_t g_tick_started = 0U;

static void start_1khz_tick(void) {
    uint32_t clk = r32(K26C_LPD_TB_BASE + TB_REG_CLK_HZ);
    if (clk >= 50000000U && clk <= 400000000U) g_pl_clk = clk;
    w32(K26C_LPD_TB_BASE + TB_IRQ_CTRL(1), 0U);
    w32(K26C_LPD_TB_BASE + TB_IRQ_PERIOD(1), g_pl_clk / 1000U); /* 1 kHz FreeRTOS tick */
    w32(K26C_LPD_TB_BASE + TB_IRQ_ACK(1), 1U);
    w32(K26C_LPD_TB_BASE + TB_IRQ_CTRL(1), 0x03U);
    g_tick_started = 1U;
}

static void stats_reset(uint32_t target) {
    g_target = target;
    g_count = 0U;
    g_mn = 0xFFFFFFFFU;
    g_mx = 0U;
    g_sum = 0ULL;
    for (uint32_t i = 0; i < R5D_HIST_BINS; ++i) g_hist[i] = 0U;
}

static void stats_add(uint32_t dt, uint32_t shift) {
    if (dt < g_mn) g_mn = dt;
    if (dt > g_mx) g_mx = dt;
    g_sum += dt;
    uint32_t b = dt >> shift;
    if (b >= R5D_HIST_BINS) b = R5D_HIST_BINS - 1U;
    g_hist[b]++;
    g_count++;
}

static uint32_t hist_pct(volatile uint32_t *h, uint32_t total, uint32_t pm, uint32_t shift) {
    uint32_t tgt = (uint32_t)(((uint64_t)total * pm) / 1000U);
    uint32_t acc = 0U;
    for (uint32_t i = 0; i < R5D_HIST_BINS; ++i) {
        acc += h[i];
        if (acc >= tgt) return (i + 1U) << shift;
    }
    return R5D_HIST_BINS << shift;
}

static void stats_publish(uint32_t shift, uint32_t ok) {
    uint32_t n = g_count;
    for (uint32_t i = 0; i < R5D_HIST_BINS; ++i) g_mbox.hist_bins[i] = g_hist[i];
    g_mbox.result_count = n;
    g_mbox.min_cyc = (n > 0U) ? g_mn : 0U;
    g_mbox.max_cyc = g_mx;
    g_mbox.avg_x100_cyc = (n > 0U) ? (uint32_t)((g_sum * 100ULL) / n) : 0U;
    g_mbox.p50_cyc  = hist_pct(g_hist, n, 500U, shift);
    g_mbox.p99_cyc  = hist_pct(g_hist, n, 990U, shift);
    g_mbox.p999_cyc = hist_pct(g_hist, n, 999U, shift);
    g_mbox.hist_shift = shift;
    g_mbox.verified = ok;
    g_mbox.state = 2U;
}

void r5_rtos_pl_isr(void) {
    w32(K26C_LPD_TB_BASE + TB_IRQ_ACK(1), 1U);
    if (g_isr_mode == 1U) {
        uint32_t pl_lat = r32(K26C_LPD_TB_BASE + TB_IRQ_LAST_LAT(1));
        uint32_t t_isr = r5f_rtos_read_ccnt();
        g_pl_lat_snap = pl_lat;
        BaseType_t woken = pdFALSE;
        xQueueSendFromISR(g_q_isr, &t_isr, &woken);
        portYIELD_FROM_ISR(woken);
    } else {
        if (xTaskIncrementTick() != pdFALSE) {
            portYIELD_FROM_ISR(pdTRUE);
        }
    }
}

    /* High-priority consumer task (prio 4) for Queue & ISR->Queue wakeup tests */
static void vTaskHigh(void *arg) {
    (void)arg;
    float f = 1.0f; /* force active VFPv3-D16 context */
    uint32_t msg = 0U;
    for (;;) {
        if (!g_tick_started) {
            g_mbox.ccnt = r5f_rtos_read_ccnt();
            if (g_mbox.pl_probe_req) start_1khz_tick();
            continue;
        }
        if (g_phase == 2U) {
            if (xQueueReceive(g_q_task, &msg, pdMS_TO_TICKS(1)) == pdPASS) {
                uint32_t dt = r5f_rtos_read_ccnt() - msg;
                f += 0.001f;
                if (g_count < g_target) stats_add(dt, 4U);
            }
        } else if (g_phase == 3U) {
            if (xQueueReceive(g_q_isr, &msg, pdMS_TO_TICKS(1)) == pdPASS) {
                uint32_t dt_r5 = r5f_rtos_read_ccnt() - msg;
                uint32_t pl_lat = g_pl_lat_snap;
                /* Combine PL IRQ->Ack + R5 ISR->Task wakeup in aux[0] sum */
                if (g_count < g_target) {
                    stats_add(dt_r5, 4U);
                    g_mbox.aux[0] = (g_mbox.aux[0] > pl_lat) ? g_mbox.aux[0] : pl_lat;
                }
                if (g_count >= g_target) {
                    start_1khz_tick();
                    g_isr_mode = 0U;
                    g_phase = 0U;
                }
            }
        } else {
            if (!g_tick_started) {
                g_mbox.ccnt = r5f_rtos_read_ccnt();
                if (g_mbox.pl_probe_req) start_1khz_tick();
            } else {
                vTaskDelay(pdMS_TO_TICKS(1));
            }
        }
    }
    (void)f;
}

/* Equal-priority peer task (prio 2) for taskYIELD() ping-pong */
static void vTaskPeer(void *arg) {
    (void)arg;
    float f = 2.0f;
    for (;;) {
        if (g_phase == 1U && g_count < g_target) {
            uint32_t t0 = g_t_stamp;
            uint32_t dt = r5f_rtos_read_ccnt() - t0;
            f += 0.001f;
            stats_add(dt, 4U);
            taskYIELD();
        } else {
            if (!g_tick_started) {
                g_mbox.ccnt = r5f_rtos_read_ccnt();
                if (g_mbox.pl_probe_req) start_1khz_tick();
            } else {
                vTaskDelay(pdMS_TO_TICKS(1));
            }
        }
    }
    (void)f;
}

/* Coordinator task (prio 2) servicing A53 BTCM mailbox commands */
static void vTaskCtrl(void *arg) {
    (void)arg;
    for (;;) {
        if (!g_tick_started && g_mbox.pl_probe_req) {
            start_1khz_tick();
        }
        g_mbox.ccnt = r5f_rtos_read_ccnt();
        g_mbox.heartbeat++;
        uint32_t seq = g_mbox.cmd_seq;
        if (seq != g_cmd_seq_seen) {
            g_cmd_seq_seen = seq;
            g_mbox.state = 1U;
            uint32_t sm = g_mbox.cmd_submode;
            uint32_t iters = g_mbox.cmd_iters ? g_mbox.cmd_iters : 2000U;
            if (iters > 10000U) iters = 10000U;
            g_mbox.aux[0] = 0U;

            if (sm == 0U) {
                /* Real FreeRTOS taskYIELD() ping-pong */
                stats_reset(iters);
                g_t_stamp = r5f_rtos_read_ccnt();
                g_phase = 1U;
                vTaskDelay(pdMS_TO_TICKS(3)); /* let vTaskPeer wake from idle delay */
                stats_reset(iters); /* discard warmup yield before both peers synced */
                for (uint32_t i = 0; i < iters && g_count < iters; ++i) {
                    g_t_stamp = r5f_rtos_read_ccnt();
                    taskYIELD();
                }
                g_phase = 0U;
                uint32_t wake = r5f_rtos_read_ccnt();
                xQueueSend(g_q_task, &wake, 0); /* immediately unblock vTaskHigh from q_task! */
                stats_publish(4U, (g_count > 0U) ? 1U : 0U);
            } else if (sm == 1U) {
                /* Real FreeRTOS xQueueSend() -> preemptive high-prio xQueueReceive() */
                xQueueReset(g_q_task);
                stats_reset(iters);
                g_phase = 2U;
                vTaskDelay(pdMS_TO_TICKS(3)); /* let vTaskHigh block on xQueueReceive */
                for (uint32_t i = 0; i < iters; ++i) {
                    uint32_t t0 = r5f_rtos_read_ccnt();
                    xQueueSend(g_q_task, &t0, 0);
                }
                g_phase = 0U;
                uint32_t wake = r5f_rtos_read_ccnt();
                xQueueSend(g_q_task, &wake, 0); /* immediately unblock vTaskHigh from q_task! */
                stats_publish(4U, (g_count > 0U) ? 1U : 0U);
            } else if (sm == 2U && g_mbox.pl_probe_req) {
                /* Real 20 kHz PL IRQ -> FreeRTOS_IRQ_Handler -> xQueueSendFromISR -> Task wakeup */
                xQueueReset(g_q_isr);
                stats_reset(iters);
                g_phase = 3U;
                vTaskDelay(pdMS_TO_TICKS(3)); /* wake vTaskHigh WHILE 1 kHz tick is still running! */
                g_isr_mode = 1U;
                w32(K26C_LPD_TB_BASE + TB_IRQ_CTRL(1), 0U);
                w32(K26C_LPD_TB_BASE + TB_IRQ_PERIOD(1), g_pl_clk / 20000U); /* 20 kHz = 50 us */
                w32(K26C_LPD_TB_BASE + TB_IRQ_BURST_LEN(1), 0U);
                w32(K26C_LPD_TB_BASE + TB_IRQ_PAUSE(1), 0U);
                w32(K26C_LPD_TB_BASE + TB_IRQ_ACK(1), 1U);
                w32(K26C_LPD_TB_BASE + TB_IRQ_CTRL(1), 0x03U);
                uint32_t guard = 0U;
                while (g_phase == 3U && guard < 2000000U) {
                    taskYIELD();
                    guard++;
                }
                start_1khz_tick();
                g_isr_mode = 0U;
                g_phase = 0U;
                stats_publish(4U, (g_count >= iters) ? 1U : 0U);
            } else {
                g_mbox.state = 3U;
            }
            g_mbox.ack_seq = seq;
            (void)g_seq_done; (void)g_cmd_active;
        }
        if (g_tick_started) vTaskDelay(pdMS_TO_TICKS(1));
        else taskYIELD();
    }
}

int main(void) {
    g_mbox.magic = R5D_MAGIC;
    g_mbox.version = R5D_VERSION;
    g_mbox.role = 3U; /* FreeRTOS V10.6.1 */
    g_mbox.rpu_glbl_cntl = 0U; /* avoid NS read of 0xFF9A0000 */
    g_mbox.state = 0U;
    g_mbox.ack_seq = 0U;
    g_mbox.heartbeat = 1U;

    /* Wait briefly for A53 to set pl_probe_req=1 (so we safely read TB_REG_CLK_HZ if PL active) */
    for (volatile uint32_t d = 0; d < 200000U; ++d) {
        g_mbox.ccnt = r5f_rtos_read_ccnt();
        if (g_mbox.pl_probe_req) break;
    }
    if (g_mbox.pl_probe_req) {
        start_1khz_tick();
    }

    g_q_task = xQueueCreate(8, sizeof(uint32_t));
    g_q_isr  = xQueueCreate(8, sizeof(uint32_t));
    xTaskCreate(vTaskHigh, "high", 256, NULL, 4, NULL);
    xTaskCreate(vTaskPeer, "peer", 256, NULL, 2, NULL);
    xTaskCreate(vTaskCtrl, "ctrl", 384, NULL, 2, NULL);

    vTaskStartScheduler();
    for (;;) { __asm__ volatile("wfi"); }
}
