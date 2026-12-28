/* SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0 */
#ifndef SHM_REPORTER_H
#define SHM_REPORTER_H

#include "../../hardware/common/k26c_telemetry_shm.h"
#include "stats_ppm.h"

K26cTelemetryShm *shm_reporter_open(void);
void shm_reporter_update(K26cTelemetryShm *s,
                         uint32_t module_id,
                         uint32_t active_paths,
                         uint32_t progress_pct,
                         const char *phase,
                         const char *subtest,
                         float throughput_mbs,
                         const PpmStats *lat,
                         float l1_miss_pct,
                         float l2_miss_pct);
void shm_reporter_set_mod_summary(K26cTelemetryShm *s,
                                  uint32_t module_id,
                                  uint32_t status,
                                  float pct,
                                  const char *summary);
void shm_reporter_push_log(K26cTelemetryShm *s, const char *msg);
void shm_reporter_set_core_modes(K26cTelemetryShm *s,
                                 uint32_t c0, uint32_t c1,
                                 uint32_t c2, uint32_t c3, uint32_t r5);
void shm_reporter_set_core_modes6(K26cTelemetryShm *s,
                                  uint32_t c0, uint32_t c1,
                                  uint32_t c2, uint32_t c3,
                                  uint32_t r50, uint32_t r51);
void shm_reporter_close(K26cTelemetryShm *s);

#endif /* SHM_REPORTER_H */
