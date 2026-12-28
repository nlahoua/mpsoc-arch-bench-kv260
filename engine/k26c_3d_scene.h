/* SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0 */
#ifndef K26C_3D_SCENE_H
#define K26C_3D_SCENE_H

#include "../hardware/common/k26c_telemetry_shm.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct K26c3dScene K26c3dScene;

typedef struct {
    float sx, sy;       /* Projected 2D screen coords in pixels (top-left origin) */
    int   visible;
    uint32_t rgb;       /* Accent color */
    const char *text;
} K26cProjectedLabel;

K26c3dScene *k26c_3d_scene_create(void);
void k26c_3d_scene_render(K26c3dScene *sc, int vp_w, int vp_h, float time_s,
                          const K26cTelemetryShm *st);
int  k26c_3d_scene_get_labels(const K26c3dScene *sc, int vp_w, int vp_h,
                              K26cProjectedLabel *out, int max_out);
void k26c_3d_scene_destroy(K26c3dScene *sc);

#ifdef __cplusplus
}
#endif

#endif /* K26C_3D_SCENE_H */
