/* SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0 */
/*
 * Studio-CAD & Official Zynq UltraScale+ MPSoC 3D Silicon Digital Twin
 * Target: AMD Kria KV260 (Arm Mali-400 MP2, OpenGL ES 2.0 / GLSL ES 1.00).
 *
 * Architecture:
 *   - 3-Program Shader Pipeline: Radial Studio Spotlight Backdrop + 3-Point Metallic
 *     Blinn-Phong/Fresnel CAD Shader (highp VS, mediump FP16 FS) + Alpha Grid/Guide FX.
 *   - 100% Static Pre-Baked VBO/IBOs (GL_UNSIGNED_SHORT, 0 per-frame malloc).
 *   - 3-Layer Exploded Assembly:
 *       Layer 0: KV260 Vision AI Carrier Board (RJ45, HDMI/DP, USB3, JTAG, B2B, Standoffs)
 *       Layer 1: Kria K26C SOM (4x Micron DDR4, INA260+Shunt, XCK26 BGA + Spinning 9-Blade Fan)
 *       Layer 2: Official ZynqMP Silicon Die Floorplan (PS: APU A53x4/NEON/CCI/1MB-L2,
 *                RPU R5Fx2/TCM, DDR4-Ctrl/OCM, Mali-400 MP2, PMU/CSU/ADMA, HS/Gen IO;
 *                Gold PS-PL AXI Bridge; PL: 32-col CLB/DSP Fabric + 7 Custom IP Macros)
 *   - 11 Swept Smooth 3D Bezier Waveguides + 4 Oriented Streaming Energy Capsules per Active Bus.
 */
#include "k26c_3d_scene.h"

#include <GLES2/gl2.h>
#include <math.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define PI_F     3.14159265358979323846f
#define TWO_PI_F 6.28318530717958647692f
#define NUM_PATHS 11
#define NUM_LABELS 10

/* ============================================================================
 * 3D Math Helpers
 * ============================================================================ */
typedef struct { float x, y, z; } V3;
static V3 v3(float x, float y, float z) { V3 r = { x, y, z }; return r; }
static V3 v3_add(V3 a, V3 b) { return v3(a.x + b.x, a.y + b.y, a.z + b.z); }
static V3 v3_sub(V3 a, V3 b) { return v3(a.x - b.x, a.y - b.y, a.z - b.z); }
static V3 v3_scale(V3 a, float s) { return v3(a.x * s, a.y * s, a.z * s); }
static float v3_dot(V3 a, V3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
static V3 v3_cross(V3 a, V3 b) {
    return v3(a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x);
}
static float v3_len(V3 a) { return sqrtf(v3_dot(a, a)); }
static V3 v3_norm(V3 a) {
    float l = v3_len(a);
    return (l > 1e-7f) ? v3_scale(a, 1.0f / l) : v3(0.0f, 1.0f, 0.0f);
}
static V3 v3_hex(uint32_t rgb) {
    return v3((float)((rgb >> 16) & 0xFFu) / 255.0f,
              (float)((rgb >>  8) & 0xFFu) / 255.0f,
              (float)( rgb        & 0xFFu) / 255.0f);
}
static float clampf(float x, float lo, float hi) { return x < lo ? lo : (x > hi ? hi : x); }

static void m4_id(float m[16]) { memset(m, 0, 64); m[0] = m[5] = m[10] = m[15] = 1.0f; }
static void m4_mul(float o[16], const float a[16], const float b[16]) {
    float t[16];
    for (int c = 0; c < 4; ++c)
        for (int r = 0; r < 4; ++r)
            t[c * 4 + r] = a[r] * b[c * 4] + a[4 + r] * b[c * 4 + 1]
                         + a[8 + r] * b[c * 4 + 2] + a[12 + r] * b[c * 4 + 3];
    memcpy(o, t, 64);
}
static void m4_trans(float m[16], float x, float y, float z) {
    m4_id(m); m[12] = x; m[13] = y; m[14] = z;
}
static void m4_trs(float m[16], float x, float y, float z, float sx, float sy, float sz) {
    m4_id(m); m[0] = sx; m[5] = sy; m[10] = sz; m[12] = x; m[13] = y; m[14] = z;
}
static void m4_trans_roty(float m[16], float x, float y, float z, float ang) {
    float c = cosf(ang), s = sinf(ang);
    m4_id(m);
    m[0] = c; m[2] = -s; m[8] = s; m[10] = c;
    m[12] = x; m[13] = y; m[14] = z;
}
static void m4_persp(float m[16], float fovy, float asp, float zn, float zf) {
    float f = 1.0f / tanf(0.5f * fovy);
    memset(m, 0, 64);
    m[0] = f / (asp > 0.1f ? asp : 0.1f);
    m[5] = f;
    m[10] = (zf + zn) / (zn - zf);
    m[11] = -1.0f;
    m[14] = (2.0f * zf * zn) / (zn - zf);
}
static void m4_look(float m[16], V3 eye, V3 ctr) {
    V3 fwd = v3_norm(v3_sub(ctr, eye));
    V3 s = v3_norm(v3_cross(fwd, v3(0.0f, 1.0f, 0.0f)));
    V3 u = v3_cross(s, fwd);
    m4_id(m);
    m[0] = s.x; m[4] = s.y; m[8]  = s.z; m[12] = -v3_dot(s, eye);
    m[1] = u.x; m[5] = u.y; m[9]  = u.z; m[13] = -v3_dot(u, eye);
    m[2] = -fwd.x; m[6] = -fwd.y; m[10] = -fwd.z; m[14] = v3_dot(fwd, eye);
}
static void m4_orient_z(float m[16], V3 orig, V3 dir, float sxy, float sz) {
    V3 za = v3_norm(dir);
    V3 up = (fabsf(za.y) < 0.92f) ? v3(0.0f, 1.0f, 0.0f) : v3(1.0f, 0.0f, 0.0f);
    V3 xa = v3_norm(v3_cross(up, za));
    V3 ya = v3_cross(za, xa);
    m4_id(m);
    m[0] = xa.x * sxy; m[1] = xa.y * sxy; m[2] = xa.z * sxy;
    m[4] = ya.x * sxy; m[5] = ya.y * sxy; m[6] = ya.z * sxy;
    m[8] = za.x * sz;  m[9] = za.y * sz;  m[10] = za.z * sz;
    m[12] = orig.x;    m[13] = orig.y;    m[14] = orig.z;
}
static void m3_normal(float n[9], const float m[16]) {
    float a00 = m[0], a01 = m[4], a02 = m[8];
    float a10 = m[1], a11 = m[5], a12 = m[9];
    float a20 = m[2], a21 = m[6], a22 = m[10];
    float c00 =  (a11 * a22 - a12 * a21), c01 = -(a10 * a22 - a12 * a20), c02 =  (a10 * a21 - a11 * a20);
    float c10 = -(a01 * a22 - a02 * a21), c11 =  (a00 * a22 - a02 * a20), c12 = -(a00 * a21 - a01 * a20);
    float c20 =  (a01 * a12 - a02 * a11), c21 = -(a00 * a12 - a02 * a10), c22 =  (a00 * a11 - a01 * a10);
    float det = a00 * c00 + a01 * c01 + a02 * c02;
    float inv = (fabsf(det) > 1e-8f) ? (1.0f / det) : 1.0f;
    n[0] = c00 * inv; n[3] = c01 * inv; n[6] = c02 * inv;
    n[1] = c10 * inv; n[4] = c11 * inv; n[7] = c12 * inv;
    n[2] = c20 * inv; n[5] = c21 * inv; n[8] = c22 * inv;
}

/* ============================================================================
 * GLSL ES 1.00 Shaders (Mali-400 MP2 Tuned)
 * ============================================================================ */
static const char *BG_VS =
    "precision highp float;\n"
    "attribute vec2 aPos2;\n"
    "varying vec2 vNDC;\n"
    "void main() {\n"
    "    vNDC = aPos2;\n"
    "    gl_Position = vec4(aPos2, 0.999, 1.0);\n"
    "}\n";

static const char *BG_FS =
    "precision mediump float;\n"
    "varying vec2 vNDC;\n"
    "void main() {\n"
    "    vec2 p = vec2(vNDC.x * 0.85, (vNDC.y - 0.05) * 1.1);\n"
    "    float r2 = dot(p, p);\n"
    "    float spot = 1.0 / (1.0 + r2 * 1.15);\n"
    "    float dy = vNDC.y + 0.34;\n"
    "    float horizon = (0.18 / (1.0 + dy * dy * 7.5)) * spot;\n"
    "    vec3 cOuter  = vec3(0.028, 0.038, 0.056);\n"
    "    vec3 cCenter = vec3(0.075, 0.118, 0.185);\n"
    "    vec3 cRim    = vec3(0.045, 0.115, 0.165);\n"
    "    gl_FragColor = vec4(mix(cOuter, cCenter, spot * spot) + cRim * horizon, 1.0);\n"
    "}\n";

static const char *PBR_VS =
    "precision highp float;\n"
    "attribute vec3 aPos;\n"
    "attribute vec3 aNrm;\n"
    "attribute vec3 aCol;\n"
    "attribute float aSpec;\n"
    "uniform mat4 uMVP;\n"
    "uniform mat4 uModel;\n"
    "uniform mat3 uNormalMat;\n"
    "uniform vec3 uCamPos;\n"
    "uniform vec3 uTint;\n"
    "varying vec3 vLit;\n"
    "void main() {\n"
    "    vec4 wp = uModel * vec4(aPos, 1.0);\n"
    "    vec3 N = normalize(uNormalMat * aNrm);\n"
    "    vec3 V = normalize(uCamPos - wp.xyz);\n"
    "    if (dot(N, V) < -0.15) { N = -N; }\n"
    "    vec3 base = aCol * uTint;\n"
    "    float metal = clamp((aSpec - 0.42) * 1.7, 0.0, 0.85);\n"
    "    vec3 diffAlb = base * (1.0 - 0.52 * metal);\n"
    "    vec3 specTint = mix(vec3(1.0), base * 1.35 + vec3(0.14), metal);\n"
    "    vec3 L1 = vec3(-0.468, 0.752, 0.464);\n"
    "    vec3 L2 = vec3( 0.684, 0.398,-0.611);\n"
    "    vec3 L3 = vec3( 0.380,-0.180, 0.905);\n"
    "    float ndl1 = max(dot(N, L1), 0.0);\n"
    "    float ndl2 = max(dot(N, L2), 0.0);\n"
    "    float ndl3 = max(dot(N, L3), 0.0);\n"
    "    vec3 amb = mix(vec3(0.09, 0.11, 0.145), vec3(0.24, 0.27, 0.33), clamp(N.y * 0.5 + 0.5, 0.0, 1.0));\n"
    "    vec3 diff = diffAlb * (amb + vec3(1.16, 1.18, 1.24) * ndl1\n"
    "                               + vec3(0.84, 0.62, 0.34) * ndl2\n"
    "                               + vec3(0.24, 0.44, 0.62) * ndl3);\n"
    "    vec3 H1 = normalize(L1 + V);\n"
    "    vec3 H2 = normalize(L2 + V);\n"
    "    float nh1 = max(dot(N, H1), 0.0);\n"
    "    float nh2 = max(dot(N, H2), 0.0);\n"
    "    float s1_2 = nh1 * nh1; float s1_4 = s1_2 * s1_2; float s1_16 = s1_4 * s1_4; float s1_64 = s1_16 * s1_16;\n"
    "    float s2_2 = nh2 * nh2; float s2_4 = s2_2 * s2_2; float s2_16 = s2_4 * s2_4;\n"
    "    float sp1 = mix(s1_16 * 0.32, s1_64 * 1.3 + s1_16 * 0.30, aSpec) * aSpec;\n"
    "    float sp2 = s2_16 * 0.44 * aSpec;\n"
    "    vec3 spec = specTint * (vec3(1.22, 1.26, 1.32) * sp1 + vec3(1.0, 0.74, 0.42) * sp2);\n"
    "    float omv = 1.0 - max(dot(N, V), 0.0);\n"
    "    float fres = omv * omv * omv;\n"
    "    vec3 fresCol = mix(vec3(0.20, 0.68, 0.96), vec3(0.98, 0.72, 0.32), clamp(N.x * 0.5 + 0.5, 0.0, 1.0));\n"
    "    vLit = diff + spec + fresCol * (fres * (0.14 + 0.52 * aSpec));\n"
    "    gl_Position = uMVP * vec4(aPos, 1.0);\n"
    "}\n";

static const char *PBR_FS =
    "precision mediump float;\n"
    "uniform vec3 uEmissive;\n"
    "uniform float uAlpha;\n"
    "varying vec3 vLit;\n"
    "void main() {\n"
    "    vec3 col = vLit + uEmissive;\n"
    "    col = col / (vec3(1.0) + col * 0.14);\n"
    "    gl_FragColor = vec4(col, uAlpha);\n"
    "}\n";

static const char *FX_VS =
    "precision highp float;\n"
    "attribute vec3 aPos;\n"
    "attribute vec4 aCol4;\n"
    "uniform mat4 uMVP;\n"
    "varying vec4 vCol4;\n"
    "void main() {\n"
    "    vCol4 = aCol4;\n"
    "    gl_Position = uMVP * vec4(aPos, 1.0);\n"
    "}\n";

static const char *FX_FS =
    "precision mediump float;\n"
    "uniform vec4 uFxScale;\n"
    "varying vec4 vCol4;\n"
    "void main() {\n"
    "    gl_FragColor = vCol4 * uFxScale;\n"
    "}\n";

/* ============================================================================
 * Mesh Builder & GPU Containers
 * ============================================================================ */
typedef struct { float px, py, pz, nx, ny, nz, r, g, b, spec; } CadVert;
typedef struct { float px, py, pz, r, g, b, a; } FxVert;
typedef struct { GLuint vbo, ibo; GLsizei idx_cnt; } GpuMesh;
typedef struct { CadVert *v; uint16_t *idx; int v_cnt, v_cap, i_cnt, i_cap; } MB;
typedef struct { FxVert *v; uint16_t *idx; int v_cnt, v_cap, i_cnt, i_cap; } FB;

static void mb_free(MB *mb) { free(mb->v); free(mb->idx); memset(mb, 0, sizeof(*mb)); }
static int mb_res(MB *mb, int av, int ai) {
    if (mb->v_cnt + av > 65400) return 0;
    if (mb->v_cnt + av > mb->v_cap) {
        int nc = mb->v_cap ? mb->v_cap * 2 : 1024;
        while (nc < mb->v_cnt + av) nc *= 2;
        if (nc > 65500) nc = 65500;
        CadVert *nv = (CadVert *)realloc(mb->v, (size_t)nc * sizeof(CadVert));
        if (!nv) return 0;
        mb->v = nv; mb->v_cap = nc;
    }
    if (mb->i_cnt + ai > mb->i_cap) {
        int nc = mb->i_cap ? mb->i_cap * 2 : 2048;
        while (nc < mb->i_cnt + ai) nc *= 2;
        uint16_t *ni = (uint16_t *)realloc(mb->idx, (size_t)nc * sizeof(uint16_t));
        if (!ni) return 0;
        mb->idx = ni; mb->i_cap = nc;
    }
    return 1;
}
static uint16_t mb_v(MB *mb, V3 p, V3 n, V3 c, float sp) {
    CadVert *tv = &mb->v[mb->v_cnt];
    tv->px = p.x; tv->py = p.y; tv->pz = p.z;
    tv->nx = n.x; tv->ny = n.y; tv->nz = n.z;
    tv->r = c.x; tv->g = c.y; tv->b = c.z; tv->spec = sp;
    return (uint16_t)(mb->v_cnt++);
}
static void mb_quad(MB *mb, V3 p0, V3 p1, V3 p2, V3 p3, V3 c, float sp) {
    if (!mb_res(mb, 4, 6)) return;
    V3 n = v3_norm(v3_cross(v3_sub(p1, p0), v3_sub(p2, p0)));
    uint16_t a = mb_v(mb, p0, n, c, sp), b = mb_v(mb, p1, n, c, sp);
    uint16_t d = mb_v(mb, p2, n, c, sp), e = mb_v(mb, p3, n, c, sp);
    mb->idx[mb->i_cnt++] = a; mb->idx[mb->i_cnt++] = b; mb->idx[mb->i_cnt++] = d;
    mb->idx[mb->i_cnt++] = a; mb->idx[mb->i_cnt++] = d; mb->idx[mb->i_cnt++] = e;
}
static void mb_box_bev(MB *mb, float cx, float cy, float cz,
                       float sx, float sy, float sz, float bev, V3 c, float sp) {
    float hx = sx * 0.5f, hy = sy * 0.5f, hz = sz * 0.5f;
    float b = fminf(bev, fminf(hx, fminf(hy, hz)) * 0.42f);
    float x0 = cx - hx, x1 = cx + hx, y0 = cy - hy, y1 = cy + hy, z0 = cz - hz, z1 = cz + hz;
    float xi0 = x0 + b, xi1 = x1 - b, yi1 = y1 - b, zi0 = z0 + b, zi1 = z1 - b;
    mb_quad(mb, v3(xi0, y1, zi1), v3(xi1, y1, zi1), v3(xi1, y1, zi0), v3(xi0, y1, zi0), c, sp);
    mb_quad(mb, v3(x0, y0, z0), v3(x1, y0, z0), v3(x1, y0, z1), v3(x0, y0, z1), c, sp);
    mb_quad(mb, v3(x0, y0, z1), v3(x1, y0, z1), v3(x1, yi1, z1), v3(x0, yi1, z1), c, sp);
    mb_quad(mb, v3(x1, y0, z0), v3(x0, y0, z0), v3(x0, yi1, z0), v3(x1, yi1, z0), c, sp);
    mb_quad(mb, v3(x1, y0, z1), v3(x1, y0, z0), v3(x1, yi1, z0), v3(x1, yi1, z1), c, sp);
    mb_quad(mb, v3(x0, y0, z0), v3(x0, y0, z1), v3(x0, yi1, z1), v3(x0, yi1, z0), c, sp);
    if (b > 1e-4f) {
        V3 bc = v3(clampf(c.x * 1.18f, 0, 1), clampf(c.y * 1.18f, 0, 1), clampf(c.z * 1.18f, 0, 1));
        float bs = fminf(sp + 0.14f, 0.98f);
        mb_quad(mb, v3(x0, yi1, z1), v3(x1, yi1, z1), v3(xi1, y1, zi1), v3(xi0, y1, zi1), bc, bs);
        mb_quad(mb, v3(x1, yi1, z0), v3(x0, yi1, z0), v3(xi0, y1, zi0), v3(xi1, y1, zi0), bc, bs);
        mb_quad(mb, v3(x1, yi1, z1), v3(x1, yi1, z0), v3(xi1, y1, zi0), v3(xi1, y1, zi1), bc, bs);
        mb_quad(mb, v3(x0, yi1, z0), v3(x0, yi1, z1), v3(xi0, y1, zi1), v3(xi0, y1, zi0), bc, bs);
    }
}
static void mb_cyl(MB *mb, V3 p0, V3 p1, float r0, float r1, int segs, int caps, V3 c, float sp) {
    V3 ax = v3_sub(p1, p0);
    float len = v3_len(ax);
    if (len < 1e-6f || segs < 5) return;
    V3 fwd = v3_scale(ax, 1.0f / len);
    V3 u = v3_norm(v3_cross(fwd, fabsf(fwd.y) < 0.9f ? v3(0, 1, 0) : v3(1, 0, 0)));
    V3 w = v3_cross(fwd, u);
    float slope = (r0 - r1) / len;
    if (mb_res(mb, (segs + 1) * 2, segs * 6)) {
        uint16_t base = (uint16_t)mb->v_cnt;
        for (int i = 0; i <= segs; ++i) {
            float a = (float)i / (float)segs * TWO_PI_F;
            V3 rad = v3_add(v3_scale(u, cosf(a)), v3_scale(w, sinf(a)));
            V3 nrm = v3_norm(v3_add(rad, v3_scale(fwd, slope)));
            mb_v(mb, v3_add(p0, v3_scale(rad, r0)), nrm, c, sp);
            mb_v(mb, v3_add(p1, v3_scale(rad, r1)), nrm, c, sp);
        }
        for (int i = 0; i < segs; ++i) {
            uint16_t a = (uint16_t)(base + i * 2);
            mb->idx[mb->i_cnt++] = a; mb->idx[mb->i_cnt++] = (uint16_t)(a + 2); mb->idx[mb->i_cnt++] = (uint16_t)(a + 3);
            mb->idx[mb->i_cnt++] = a; mb->idx[mb->i_cnt++] = (uint16_t)(a + 3); mb->idx[mb->i_cnt++] = (uint16_t)(a + 1);
        }
    }
    if (caps && r0 > 1e-4f && mb_res(mb, segs + 2, segs * 3)) {
        V3 n0 = v3_scale(fwd, -1.0f);
        uint16_t cc = mb_v(mb, p0, n0, c, sp), rim = (uint16_t)mb->v_cnt;
        for (int i = 0; i <= segs; ++i) {
            float a = (float)i / (float)segs * TWO_PI_F;
            mb_v(mb, v3_add(p0, v3_scale(v3_add(v3_scale(u, cosf(a)), v3_scale(w, sinf(a))), r0)), n0, c, sp);
        }
        for (int i = 0; i < segs; ++i) {
            mb->idx[mb->i_cnt++] = cc; mb->idx[mb->i_cnt++] = (uint16_t)(rim + i + 1); mb->idx[mb->i_cnt++] = (uint16_t)(rim + i);
        }
    }
    if (caps && r1 > 1e-4f && mb_res(mb, segs + 2, segs * 3)) {
        uint16_t cc = mb_v(mb, p1, fwd, c, sp), rim = (uint16_t)mb->v_cnt;
        for (int i = 0; i <= segs; ++i) {
            float a = (float)i / (float)segs * TWO_PI_F;
            mb_v(mb, v3_add(p1, v3_scale(v3_add(v3_scale(u, cosf(a)), v3_scale(w, sinf(a))), r1)), fwd, c, sp);
        }
        for (int i = 0; i < segs; ++i) {
            mb->idx[mb->i_cnt++] = cc; mb->idx[mb->i_cnt++] = (uint16_t)(rim + i); mb->idx[mb->i_cnt++] = (uint16_t)(rim + i + 1);
        }
    }
}
static void mb_tube(MB *mb, const V3 *pts, int n, float r, int sides, V3 c, float sp) {
    if (n < 2 || sides < 5 || !mb_res(mb, n * (sides + 1), (n - 1) * sides * 6)) return;
    V3 t0 = v3_norm(v3_sub(pts[1], pts[0]));
    V3 nf = v3_norm(v3_cross(t0, fabsf(t0.y) < 0.88f ? v3(0, 1, 0) : v3(1, 0, 0)));
    uint16_t base = (uint16_t)mb->v_cnt;
    for (int i = 0; i < n; ++i) {
        V3 tc = (i == 0) ? v3_norm(v3_sub(pts[1], pts[0]))
              : (i == n - 1 ? v3_norm(v3_sub(pts[n - 1], pts[n - 2]))
                            : v3_norm(v3_sub(pts[i + 1], pts[i - 1])));
        nf = v3_sub(nf, v3_scale(tc, v3_dot(nf, tc)));
        nf = v3_len(nf) < 1e-5f ? v3_norm(v3_cross(tc, v3(0, 1, 0))) : v3_norm(nf);
        V3 bf = v3_norm(v3_cross(tc, nf));
        for (int s = 0; s <= sides; ++s) {
            float a = (float)s / (float)sides * TWO_PI_F;
            V3 rn = v3_add(v3_scale(nf, cosf(a)), v3_scale(bf, sinf(a)));
            mb_v(mb, v3_add(pts[i], v3_scale(rn, r)), rn, c, sp);
        }
    }
    for (int i = 0; i < n - 1; ++i) {
        for (int s = 0; s < sides; ++s) {
            uint16_t r0 = (uint16_t)(base + i * (sides + 1) + s);
            uint16_t r1 = (uint16_t)(base + (i + 1) * (sides + 1) + s);
            mb->idx[mb->i_cnt++] = r0; mb->idx[mb->i_cnt++] = (uint16_t)(r0 + 1); mb->idx[mb->i_cnt++] = (uint16_t)(r1 + 1);
            mb->idx[mb->i_cnt++] = r0; mb->idx[mb->i_cnt++] = (uint16_t)(r1 + 1); mb->idx[mb->i_cnt++] = r1;
        }
    }
}
static void mb_upload(MB *mb, GpuMesh *out) {
    memset(out, 0, sizeof(*out));
    if (mb->v_cnt > 0 && mb->i_cnt > 0) {
        glGenBuffers(1, &out->vbo);
        glGenBuffers(1, &out->ibo);
        glBindBuffer(GL_ARRAY_BUFFER, out->vbo);
        glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)((size_t)mb->v_cnt * sizeof(CadVert)), mb->v, GL_STATIC_DRAW);
        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, out->ibo);
        glBufferData(GL_ELEMENT_ARRAY_BUFFER, (GLsizeiptr)((size_t)mb->i_cnt * sizeof(uint16_t)), mb->idx, GL_STATIC_DRAW);
        out->idx_cnt = (GLsizei)mb->i_cnt;
        glBindBuffer(GL_ARRAY_BUFFER, 0);
        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
    }
    mb_free(mb);
}
static void mesh_free(GpuMesh *m) {
    if (m->vbo) glDeleteBuffers(1, &m->vbo);
    if (m->ibo) glDeleteBuffers(1, &m->ibo);
    memset(m, 0, sizeof(*m));
}

static int fb_res(FB *fb, int av, int ai) {
    if (fb->v_cnt + av > 65400) return 0;
    if (fb->v_cnt + av > fb->v_cap) {
        int nc = fb->v_cap ? fb->v_cap * 2 : 1024;
        while (nc < fb->v_cnt + av) nc *= 2;
        FxVert *nv = (FxVert *)realloc(fb->v, (size_t)nc * sizeof(FxVert));
        if (!nv) return 0;
        fb->v = nv; fb->v_cap = nc;
    }
    if (fb->i_cnt + ai > fb->i_cap) {
        int nc = fb->i_cap ? fb->i_cap * 2 : 2048;
        while (nc < fb->i_cnt + ai) nc *= 2;
        uint16_t *ni = (uint16_t *)realloc(fb->idx, (size_t)nc * sizeof(uint16_t));
        if (!ni) return 0;
        fb->idx = ni; fb->i_cap = nc;
    }
    return 1;
}
static void fb_line_ribbon(FB *fb, V3 p0, V3 p1, float hw, V3 c, float a) {
    V3 d = v3_sub(p1, p0);
    float len = v3_len(d);
    if (len < 1e-5f || !fb_res(fb, 4, 6)) return;
    V3 side = v3_norm(v3_cross(d, fabsf(d.y / len) < 0.9f ? v3(0, 1, 0) : v3(1, 0, 0)));
    side = v3_scale(side, hw);
    uint16_t b = (uint16_t)fb->v_cnt;
    V3 pts[4] = { v3_sub(p0, side), v3_add(p0, side), v3_add(p1, side), v3_sub(p1, side) };
    for (int i = 0; i < 4; ++i) {
        FxVert *tv = &fb->v[fb->v_cnt++];
        tv->px = pts[i].x; tv->py = pts[i].y; tv->pz = pts[i].z;
        tv->r = c.x; tv->g = c.y; tv->b = c.z; tv->a = a;
    }
    fb->idx[fb->i_cnt++] = b; fb->idx[fb->i_cnt++] = (uint16_t)(b + 1); fb->idx[fb->i_cnt++] = (uint16_t)(b + 2);
    fb->idx[fb->i_cnt++] = b; fb->idx[fb->i_cnt++] = (uint16_t)(b + 2); fb->idx[fb->i_cnt++] = (uint16_t)(b + 3);
}
static void fb_upload(FB *fb, GpuMesh *out) {
    memset(out, 0, sizeof(*out));
    if (fb->v_cnt > 0 && fb->i_cnt > 0) {
        glGenBuffers(1, &out->vbo);
        glGenBuffers(1, &out->ibo);
        glBindBuffer(GL_ARRAY_BUFFER, out->vbo);
        glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)((size_t)fb->v_cnt * sizeof(FxVert)), fb->v, GL_STATIC_DRAW);
        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, out->ibo);
        glBufferData(GL_ELEMENT_ARRAY_BUFFER, (GLsizeiptr)((size_t)fb->i_cnt * sizeof(uint16_t)), fb->idx, GL_STATIC_DRAW);
        out->idx_cnt = (GLsizei)fb->i_cnt;
        glBindBuffer(GL_ARRAY_BUFFER, 0);
        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
    }
    free(fb->v); free(fb->idx); memset(fb, 0, sizeof(*fb));
}

/* ============================================================================
 * Datapath Bezier Definitions (11 PS <-> PL Waveguides on Layer 2)
 * ============================================================================ */
typedef struct {
    uint32_t bit;
    uint32_t rgb;
    V3 p0, p1;
    float arc_h;
    float speed;
} PathSpec;

static const PathSpec PATHS[NUM_PATHS] = {
    { PATH_HPM0_FPD,   0x22D3EEu, { -0.96f, 0.14f, -0.56f }, { -0.68f, 0.14f,  0.49f }, 0.34f, 0.72f },
    { PATH_HPM1_FPD,   0x38BDF8u, { -1.24f, 0.14f, -0.56f }, { -1.24f, 0.14f,  0.49f }, 0.38f, 0.90f },
    { PATH_HPM0_LPD,   0xF59E0Bu, { -1.16f, 0.14f, -0.05f }, { -0.68f, 0.14f,  0.49f }, 0.28f, 0.65f },
    { PATH_ACP_L2,     0x10B981u, { -0.12f, 0.14f,  0.49f }, { -0.68f, 0.14f, -0.37f }, 0.42f, 1.05f },
    { PATH_HPC0_CCI,   0xA78BFAu, {  0.44f, 0.14f,  0.49f }, { -1.00f, 0.14f, -0.37f }, 0.48f, 0.95f },
    { PATH_HP0_DDR,    0xF43F5Eu, {  1.04f, 0.14f,  0.49f }, { -0.10f, 0.14f, -0.70f }, 0.50f, 1.15f },
    { PATH_HP1_HLS,    0xEC4899u, {  0.86f, 0.14f,  0.86f }, { -0.10f, 0.14f, -0.55f }, 0.54f, 1.00f },
    { PATH_IRQ_PL_A53, 0xFACC15u, { -0.68f, 0.14f,  0.49f }, { -1.26f, 0.14f, -0.37f }, 0.30f, 1.25f },
    { PATH_IRQ_PL_R5F, 0xFB923Cu, { -0.68f, 0.14f,  0.49f }, { -0.96f, 0.14f, -0.05f }, 0.22f, 1.35f },
    { PATH_IPC_BRAM,   0x14B8A6u, { -1.24f, 0.14f,  0.49f }, { -0.96f, 0.14f, -0.05f }, 0.26f, 0.80f },
    { PATH_ILA_VIO,    0x84CC16u, { -0.20f, 0.14f,  0.86f }, { -0.68f, 0.14f,  0.49f }, 0.24f, 0.65f },
};

static V3 eval_bezier(const PathSpec *ps, float t, V3 *out_tan) {
    V3 ctrl = v3((ps->p0.x + ps->p1.x) * 0.5f, fmaxf(ps->p0.y, ps->p1.y) + ps->arc_h, (ps->p0.z + ps->p1.z) * 0.5f);
    float u = 1.0f - t;
    V3 p = v3_add(v3_add(v3_scale(ps->p0, u * u), v3_scale(ctrl, 2.0f * u * t)), v3_scale(ps->p1, t * t));
    if (out_tan) {
        V3 d = v3_add(v3_scale(v3_sub(ctrl, ps->p0), 2.0f * u), v3_scale(v3_sub(ps->p1, ctrl), 2.0f * t));
        *out_tan = v3_norm(d);
    }
    return p;
}

/* ============================================================================
 * Scene Struct & Shader Compile Helpers
 * ============================================================================ */
struct K26c3dScene {
    GLuint prog_bg, prog_pbr, prog_fx;
    GLint  u_mvp, u_model, u_nrm, u_cam, u_tint, u_em, u_alpha;
    GLint  u_fx_mvp, u_fx_scale;
    GLuint bg_vbo;

    GpuMesh floor_grid;
    GpuMesh carrier;
    GpuMesh som_static;
    GpuMesh som_ddr4;
    GpuMesh som_ina;
    GpuMesh som_fan;

    GpuMesh die_base;        /* Silicon substrate + PS frames + GPU + Memory + PMU/CSU/IO + AXI Bridge */
    GpuMesh die_pl_fabric;   /* CLB/DSP grid tinted live by AMS temp_pl_c */
    GpuMesh die_a53[4];      /* Individual Cortex-A53 macro-tiles */
    GpuMesh die_l2;          /* 1 MB L2 SRAM banks */
    GpuMesh die_cci;         /* CCI-400 / SMMU */
    GpuMesh die_r5f[2];      /* Dual RPU: R5F_0 + R5F_1 + 128 KB TCM each */
    GpuMesh die_mali;        /* ARM Mali-400 MP2 */
    GpuMesh die_ddrc;        /* DDR4 Ctrl + OCM */
    GpuMesh die_pl_ip[7];    /* 7 custom PL IP macro-blocks */
    GpuMesh die_guides;      /* Vertical exploded alignment rails */
    GpuMesh wg_tube[NUM_PATHS];
    GpuMesh pulse_cap;       /* Streamlined energy capsule */

    float last_vp[16];
    float last_ex;
    float fan_angle;
    float smooth_yaw, smooth_pit, smooth_dist, smooth_ex;
    int   cam_init;
};

static GLuint compile_sh(GLenum type, const char *src, const char *tag) {
    GLuint s = glCreateShader(type);
    GLint ok = GL_FALSE;
    glShaderSource(s, 1, &src, NULL);
    glCompileShader(s);
    glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (ok != GL_TRUE) {
        char log[512];
        glGetShaderInfoLog(s, (GLsizei)sizeof(log), NULL, log);
        fprintf(stderr, "[k26c_3d] shader err (%s): %s\n", tag, log);
        glDeleteShader(s);
        return 0;
    }
    return s;
}
static GLuint link_prog(const char *vs, const char *fs, int na, const char *const *an, const char *tag) {
    GLuint v = compile_sh(GL_VERTEX_SHADER, vs, tag);
    GLuint f = compile_sh(GL_FRAGMENT_SHADER, fs, tag);
    if (!v || !f) return 0;
    GLuint p = glCreateProgram();
    glAttachShader(p, v); glAttachShader(p, f);
    for (int i = 0; i < na; ++i) glBindAttribLocation(p, (GLuint)i, an[i]);
    glLinkProgram(p);
    GLint ok = GL_FALSE;
    glGetProgramiv(p, GL_LINK_STATUS, &ok);
    glDeleteShader(v); glDeleteShader(f);
    if (ok != GL_TRUE) {
        char log[512];
        glGetProgramInfoLog(p, (GLsizei)sizeof(log), NULL, log);
        fprintf(stderr, "[k26c_3d] link err (%s): %s\n", tag, log);
        glDeleteProgram(p);
        return 0;
    }
    return p;
}

/* ============================================================================
 * Geometry Builders (Layer 0, Layer 1, Layer 2 Official ZynqMP Floorplan)
 * ============================================================================ */
static void build_floor_and_guides(K26c3dScene *sc) {
    FB fb = { 0 };
    V3 cg = v3_hex(0x284366u);
    for (int i = -6; i <= 6; ++i) {
        float t = (float)i * 0.55f;
        float a = (i == 0) ? 0.34f : 0.14f - fabsf((float)i) * 0.014f;
        if (a < 0.03f) a = 0.03f;
        fb_line_ribbon(&fb, v3(t, -1.22f, -3.3f), v3(t, -1.22f, 3.3f), 0.006f, cg, a);
        fb_line_ribbon(&fb, v3(-3.3f, -1.22f, t), v3(3.3f, -1.22f, t), 0.006f, cg, a);
    }
    /* Circular metrology azimuth compass ring */
    V3 cc = v3_hex(0x22D3EEu);
    int segs = 48;
    for (int i = 0; i < segs; ++i) {
        float a0 = (float)i / (float)segs * TWO_PI_F;
        float a1 = (float)(i + 1) / (float)segs * TWO_PI_F;
        float r = 2.95f;
        fb_line_ribbon(&fb, v3(cosf(a0) * r, -1.215f, sinf(a0) * r),
                            v3(cosf(a1) * r, -1.215f, sinf(a1) * r), 0.009f, cc, 0.24f);
        if (i % 4 == 0) {
            fb_line_ribbon(&fb, v3(cosf(a0) * (r - 0.14f), -1.215f, sinf(a0) * (r - 0.14f)),
                                v3(cosf(a0) * r, -1.215f, sinf(a0) * r), 0.008f, cc, 0.35f);
        }
    }
    fb_upload(&fb, &sc->floor_grid);

    /* Vertical exploded-layer corner laser guides (scaled dynamically in Y) */
    FB gb = { 0 };
    float cx[4] = { -1.58f, 1.58f, 1.58f, -1.58f };
    float cz[4] = { -1.04f, -1.04f, 1.04f, 1.04f };
    for (int i = 0; i < 4; ++i) {
        for (int k = 0; k < 10; ++k) {
            float y0 = -0.82f + (float)k * 0.195f;
            fb_line_ribbon(&gb, v3(cx[i], y0, cz[i]), v3(cx[i], y0 + 0.10f, cz[i]), 0.006f, cc, 0.42f);
        }
    }
    fb_upload(&gb, &sc->die_guides);
}

static void build_carrier(K26c3dScene *sc) {
    MB mb = { 0 };
    V3 pcb = v3_hex(0x0B3A2Bu), trim = v3_hex(0xD4AF37u), steel = v3_hex(0x94A3B8u);
    V3 dark = v3_hex(0x1E293Bu), blue = v3_hex(0x2563EBu), blk = v3_hex(0x0F172Au);
    /* Main KV260 PCB */
    mb_box_bev(&mb, 0.0f, 0.0f, 0.0f, 4.4f, 0.10f, 3.0f, 0.02f, pcb, 0.28f);
    mb_box_bev(&mb, 0.0f, 0.052f, 1.46f, 4.32f, 0.01f, 0.04f, 0.002f, trim, 0.85f);
    mb_box_bev(&mb, 0.0f, 0.052f, -1.46f, 4.32f, 0.01f, 0.04f, 0.002f, trim, 0.85f);
    /* 4 brass corner standoffs */
    float sx[4] = { -2.02f, 2.02f, 2.02f, -2.02f }, sz[4] = { -1.32f, -1.32f, 1.32f, 1.32f };
    for (int i = 0; i < 4; ++i)
        mb_cyl(&mb, v3(sx[i], -0.14f, sz[i]), v3(sx[i], 0.12f, sz[i]), 0.08f, 0.08f, 10, 1, trim, 0.88f);
    /* RJ45 MagJack + LEDs */
    mb_box_bev(&mb, -1.85f, 0.20f, -0.88f, 0.56f, 0.30f, 0.48f, 0.02f, steel, 0.82f);
    mb_box_bev(&mb, -2.12f, 0.19f, -0.88f, 0.04f, 0.18f, 0.30f, 0.005f, blk, 0.18f);
    mb_box_bev(&mb, -2.11f, 0.31f, -1.04f, 0.05f, 0.04f, 0.06f, 0.005f, v3_hex(0x10B981u), 0.70f);
    mb_box_bev(&mb, -2.11f, 0.31f, -0.72f, 0.05f, 0.04f, 0.06f, 0.005f, v3_hex(0xF59E0Bu), 0.70f);
    /* HDMI + DisplayPort cages */
    mb_box_bev(&mb, -1.88f, 0.15f, -0.18f, 0.46f, 0.20f, 0.44f, 0.015f, steel, 0.80f);
    mb_box_bev(&mb, -1.88f, 0.14f,  0.34f, 0.46f, 0.18f, 0.36f, 0.015f, dark, 0.55f);
    /* Dual USB 3.0 stack w/ blue tongues */
    mb_box_bev(&mb, -1.86f, 0.22f,  0.90f, 0.50f, 0.34f, 0.40f, 0.015f, steel, 0.82f);
    mb_box_bev(&mb, -2.11f, 0.28f,  0.90f, 0.03f, 0.05f, 0.26f, 0.004f, blue, 0.40f);
    mb_box_bev(&mb, -2.11f, 0.16f,  0.90f, 0.03f, 0.05f, 0.26f, 0.004f, blue, 0.40f);
    /* FT4232H JTAG + 12V Barrel Jack + 3x MIPI */
    mb_box_bev(&mb, -1.05f, 0.12f, 1.28f, 0.34f, 0.14f, 0.26f, 0.01f, steel, 0.76f);
    mb_box_bev(&mb,  1.62f, 0.17f, 1.12f, 0.42f, 0.24f, 0.34f, 0.02f, blk, 0.30f);
    for (int i = 0; i < 3; ++i)
        mb_box_bev(&mb, 1.85f, 0.09f, -0.75f + i * 0.55f, 0.22f, 0.08f, 0.36f, 0.01f, dark, 0.42f);
    /* 2x 240-pin Samtec B2B Connectors w/ gold pin rows */
    mb_box_bev(&mb, 0.0f, 0.09f, -0.58f, 1.95f, 0.08f, 0.16f, 0.01f, blk, 0.35f);
    mb_box_bev(&mb, 0.0f, 0.09f,  0.58f, 1.95f, 0.08f, 0.16f, 0.01f, blk, 0.35f);
    mb_box_bev(&mb, 0.0f, 0.132f, -0.58f, 1.82f, 0.01f, 0.08f, 0.002f, trim, 0.90f);
    mb_box_bev(&mb, 0.0f, 0.132f,  0.58f, 1.82f, 0.01f, 0.08f, 0.002f, trim, 0.90f);
    mb_upload(&mb, &sc->carrier);
}

static void build_som(K26c3dScene *sc) {
    MB mb = { 0 };
    V3 pcb = v3_hex(0x162032u), gold = v3_hex(0xD4AF37u), bga = v3_hex(0x0E1522u);
    V3 metal = v3_hex(0x64748Bu), fin = v3_hex(0x1E293Bu), cu = v3_hex(0xB87333u);
    mb_box_bev(&mb, 0.0f, 0.0f, 0.0f, 3.30f, 0.085f, 2.24f, 0.018f, pcb, 0.34f);
    mb_box_bev(&mb, 0.0f, 0.044f, 1.09f, 3.22f, 0.008f, 0.03f, 0.002f, gold, 0.85f);
    /* XCK26 BGA package + gold balls + brushed nickel heatspreader ring */
    mb_box_bev(&mb, -0.22f, 0.08f, 0.0f, 1.48f, 0.075f, 1.48f, 0.018f, bga, 0.45f);
    for (int i = -4; i <= 4; ++i) {
        float off = (float)i * 0.15f;
        mb_box_bev(&mb, -0.22f + off, 0.046f, 0.72f, 0.04f, 0.014f, 0.04f, 0.004f, gold, 0.92f);
        mb_box_bev(&mb, -0.22f + off, 0.046f, -0.72f, 0.04f, 0.014f, 0.04f, 0.004f, gold, 0.92f);
    }
    mb_box_bev(&mb, -0.22f, 0.145f, 0.0f, 1.24f, 0.055f, 1.24f, 0.016f, metal, 0.78f);
    /* Low-profile anodized black heatsink fins flanking the spinning fan */
    for (int i = -5; i <= 5; ++i) {
        if (abs(i) < 3) continue;
        mb_box_bev(&mb, -0.22f + (float)i * 0.105f, 0.21f, 0.0f, 0.042f, 0.08f, 1.16f, 0.006f, fin, 0.62f);
    }
    /* VRM inductors & SMD MLCC array */
    for (int i = 0; i < 4; ++i)
        mb_box_bev(&mb, -1.28f, 0.085f, -0.68f + i * 0.34f, 0.24f, 0.09f, 0.22f, 0.014f, v3_hex(0x334155u), 0.58f);
    for (int i = 0; i < 5; ++i)
        mb_box_bev(&mb, -1.46f, 0.06f, -0.72f + i * 0.28f, 0.09f, 0.035f, 0.16f, 0.005f, cu, 0.76f);
    mb_upload(&mb, &sc->som_static);

    /* 4x Micron DDR4-2400 BGA chips */
    MB dm = { 0 };
    for (int i = 0; i < 4; ++i)
        mb_box_bev(&dm, 1.06f, 0.075f, -0.69f + i * 0.46f, 0.64f, 0.068f, 0.37f, 0.012f, v3_hex(0x111827u), 0.60f);
    mb_upload(&dm, &sc->som_ddr4);

    /* INA260 Power Sensor + Copper Shunt */
    MB im = { 0 };
    mb_box_bev(&im, -1.28f, 0.075f, 0.72f, 0.28f, 0.06f, 0.24f, 0.01f, v3_hex(0x10B981u), 0.72f);
    mb_box_bev(&im, -1.04f, 0.062f, 0.72f, 0.12f, 0.032f, 0.20f, 0.006f, cu, 0.88f);
    mb_upload(&im, &sc->som_ina);

    /* 9-Blade Cooling Fan Rotor (spins around Y axis at (-0.22, 0.21, 0)) */
    MB fm = { 0 };
    mb_cyl(&fm, v3(0, -0.025f, 0), v3(0, 0.032f, 0), 0.13f, 0.12f, 14, 1, v3_hex(0x475569u), 0.80f);
    for (int i = 0; i < 9; ++i) {
        float a = (float)i / 9.0f * TWO_PI_F;
        float ca = cosf(a), sa = sinf(a);
        V3 p0 = v3(ca * 0.11f, 0.005f, sa * 0.11f);
        V3 p1 = v3(ca * 0.38f - sa * 0.07f, 0.018f, sa * 0.38f + ca * 0.07f);
        V3 p2 = v3(ca * 0.40f + sa * 0.04f, -0.008f, sa * 0.40f - ca * 0.04f);
        V3 p3 = v3(ca * 0.11f + sa * 0.03f, -0.015f, sa * 0.11f - ca * 0.03f);
        mb_quad(&fm, p0, p1, p2, p3, v3_hex(0x38BDF8u), 0.76f);
        mb_quad(&fm, p3, p2, p1, p0, v3_hex(0x1E293Bu), 0.62f);
    }
    mb_upload(&fm, &sc->som_fan);
}

static void build_zynqmp_die(K26c3dScene *sc) {
    /* Layer 2 static silicon floorplan matching the official AMD/Xilinx ZynqMP diagram */
    MB mb = { 0 };
    V3 die = v3_hex(0x0D1524u), gold = v3_hex(0xF59E0Bu), ps_frame = v3_hex(0x283A54u);
    V3 apu_bg = v3_hex(0x2D3A61u), rpu_bg = v3_hex(0x214C60u), mem_bg = v3_hex(0x365C26u);
    V3 gpu_bg = v3_hex(0x164C50u), pmu_c = v3_hex(0xB8933Au), csu_c = v3_hex(0xA66E38u);
    V3 sys_c = v3_hex(0x64748Bu), io_c = v3_hex(0x475569u), io_hi = v3_hex(0x94A3B8u);

    /* Main mirror-polished crystalline silicon substrate + seal ring */
    mb_box_bev(&mb, 0.0f, 0.0f, 0.0f, 3.36f, 0.07f, 2.28f, 0.018f, die, 0.88f);
    /* PS steel-slate outer frame (back/upper half: z in [-1.06, +0.13]) */
    mb_box_bev(&mb, 0.0f, 0.038f, -0.46f, 3.22f, 0.02f, 1.18f, 0.008f, ps_frame, 0.62f);
    /* Region pads inside PS */
    mb_box_bev(&mb, -0.98f, 0.052f, -0.65f, 1.12f, 0.018f, 0.70f, 0.006f, apu_bg, 0.56f); /* APU */
    mb_box_bev(&mb, -0.98f, 0.052f, -0.05f, 1.12f, 0.018f, 0.34f, 0.006f, rpu_bg, 0.56f); /* RPU */
    mb_box_bev(&mb, -0.10f, 0.052f, -0.65f, 0.52f, 0.018f, 0.70f, 0.006f, mem_bg, 0.55f); /* Memory */
    mb_box_bev(&mb,  0.60f, 0.052f, -0.65f, 0.76f, 0.018f, 0.70f, 0.006f, gpu_bg, 0.60f); /* Mali-400 */

    /* PMU, CSU, System Functions (ADMA/Timers) */
    mb_box_bev(&mb, -0.15f, 0.075f, -0.05f, 0.42f, 0.052f, 0.30f, 0.01f, pmu_c, 0.76f);
    mb_box_bev(&mb,  0.32f, 0.075f, -0.05f, 0.40f, 0.052f, 0.30f, 0.01f, csu_c, 0.76f);
    mb_box_bev(&mb,  0.78f, 0.075f, -0.05f, 0.40f, 0.052f, 0.30f, 0.01f, sys_c, 0.78f);

    /* Right Column: High-Speed & General Connectivity (DP/USB3/SATA/PCIe/GTR + GigE/CAN/SPI/SD) */
    mb_box_bev(&mb, 1.31f, 0.052f, -0.46f, 0.50f, 0.018f, 1.06f, 0.006f, io_c, 0.60f);
    for (int i = 0; i < 6; ++i)
        mb_box_bev(&mb, 1.31f, 0.074f, -0.88f + (float)i * 0.165f, 0.42f, 0.036f, 0.12f, 0.008f,
                   (i < 3) ? io_hi : v3_hex(0x64748Bu), 0.78f);

    /* Gold PS-PL AXI Domain-Crossing Bridge (micro-pin crossbar array along z = +0.165) */
    mb_box_bev(&mb, 0.0f, 0.048f, 0.165f, 3.22f, 0.022f, 0.05f, 0.004f, gold, 0.90f);
    for (int i = -14; i <= 14; ++i)
        mb_box_bev(&mb, (float)i * 0.105f, 0.068f, 0.165f, 0.038f, 0.026f, 0.085f, 0.004f, v3_hex(0xFDE047u), 0.94f);

    /* Gold/Amber PL Outer Perimeter Rail (matching official yellow Programmable Logic zone!) */
    mb_box_bev(&mb,  0.0f,   0.045f,  1.05f, 3.24f, 0.03f, 0.045f, 0.006f, gold, 0.85f);
    mb_box_bev(&mb, -1.60f,  0.045f,  0.63f, 0.045f, 0.03f, 0.86f, 0.006f, gold, 0.85f);
    mb_box_bev(&mb,  1.60f,  0.045f,  0.63f, 0.045f, 0.03f, 0.86f, 0.006f, gold, 0.85f);

    /* APU GIC-400 + SCU fixed mini-tiles inside shared bar */
    mb_box_bev(&mb, -1.39f, 0.082f, -0.37f, 0.24f, 0.048f, 0.12f, 0.008f, v3_hex(0x6366F1u), 0.72f);
    mb_box_bev(&mb, -1.16f, 0.082f, -0.37f, 0.18f, 0.048f, 0.12f, 0.008f, v3_hex(0x818CF8u), 0.72f);
    mb_upload(&mb, &sc->die_base);

    /* PL Fabric CLB / BRAM / DSP48E2 Micro-Grid (tinted live by temp_pl_c) */
    MB pf = { 0 };
    mb_box_bev(&pf, 0.0f, 0.044f, 0.63f, 3.16f, 0.022f, 0.82f, 0.006f, v3_hex(0x1E3A5Fu), 0.62f);
    for (int col = 0; col < 24; ++col) {
        float x = -1.46f + (float)col * 0.127f;
        mb_box_bev(&pf, x, 0.058f, 0.63f, 0.07f, 0.008f, 0.74f, 0.002f, v3_hex(0x284B7Au), 0.70f);
    }
    mb_upload(&pf, &sc->die_pl_fabric);

    /* 4x Detailed Cortex-A53 Macro-Tiles (Core + NEON + I$/D$) */
    for (int i = 0; i < 4; ++i) {
        MB cm = { 0 };
        float ax = -1.38f + (float)i * 0.265f;
        float az = -0.73f;
        mb_box_bev(&cm, ax, 0.088f, az, 0.235f, 0.068f, 0.44f, 0.012f, v3_hex(0xE2E8F0u), 0.78f);
        /* Top NEON + I$/D$ sub-tile reliefs */
        mb_box_bev(&cm, ax, 0.128f, az - 0.12f, 0.19f, 0.016f, 0.14f, 0.004f, v3_hex(0xF8FAFCu), 0.86f);
        mb_box_bev(&cm, ax - 0.05f, 0.128f, az + 0.09f, 0.08f, 0.016f, 0.14f, 0.004f, v3_hex(0xCBD5E1u), 0.80f);
        mb_box_bev(&cm, ax + 0.05f, 0.128f, az + 0.09f, 0.08f, 0.016f, 0.14f, 0.004f, v3_hex(0x94A3B8u), 0.80f);
        mb_upload(&cm, &sc->die_a53[i]);
    }

    /* 1 MB Shared L2 Cache (8 parallel SRAM banks) */
    MB l2m = { 0 };
    mb_box_bev(&l2m, -0.64f, 0.084f, -0.37f, 0.36f, 0.052f, 0.125f, 0.008f, v3_hex(0x06B6D4u), 0.80f);
    for (int k = 0; k < 8; ++k)
        mb_box_bev(&l2m, -0.79f + (float)k * 0.043f, 0.114f, -0.37f, 0.028f, 0.012f, 0.095f, 0.002f, v3_hex(0x67E8F9u), 0.90f);
    mb_upload(&l2m, &sc->die_l2);

    /* CCI-400 / SMMU */
    MB ccm = { 0 };
    mb_box_bev(&ccm, -0.95f, 0.084f, -0.37f, 0.21f, 0.052f, 0.125f, 0.008f, v3_hex(0xA78BFAu), 0.82f);
    mb_upload(&ccm, &sc->die_cci);

    /* RPU: Dual Cortex-R5F_0 (left) + Cortex-R5F_1 (right) + 128 KB TCM w/ECC each */
    {
        MB r0 = { 0 };
        mb_box_bev(&r0, -1.24f, 0.088f, -0.05f, 0.46f, 0.064f, 0.28f, 0.012f, v3_hex(0xE2E8F0u), 0.78f);
        mb_box_bev(&r0, -1.24f, 0.124f,  0.02f, 0.30f, 0.014f, 0.10f, 0.003f, v3_hex(0xFDE047u), 0.88f);
        mb_upload(&r0, &sc->die_r5f[0]);

        MB r1 = { 0 };
        mb_box_bev(&r1, -0.68f, 0.088f, -0.05f, 0.44f, 0.064f, 0.28f, 0.012f, v3_hex(0xE2E8F0u), 0.78f);
        mb_box_bev(&r1, -0.68f, 0.124f,  0.02f, 0.28f, 0.014f, 0.10f, 0.003f, v3_hex(0xFDE047u), 0.88f);
        mb_upload(&r1, &sc->die_r5f[1]);
    }

    /* DDR4 Memory Controller + 256 KB OCM */
    MB mm = { 0 };
    mb_box_bev(&mm, -0.10f, 0.084f, -0.76f, 0.42f, 0.058f, 0.34f, 0.012f, v3_hex(0x84CC16u), 0.74f);
    mb_box_bev(&mm, -0.10f, 0.082f, -0.44f, 0.42f, 0.048f, 0.22f, 0.010f, v3_hex(0x4ADE80u), 0.74f);
    mb_upload(&mm, &sc->die_ddrc);

    /* ARM Mali-400 MP2 (GP + PP1 + PP2 + MMU + 64K L2) */
    MB gm = { 0 };
    mb_box_bev(&gm, 0.43f, 0.084f, -0.76f, 0.28f, 0.054f, 0.28f, 0.01f, v3_hex(0x2DD4BFu), 0.82f);
    mb_box_bev(&gm, 0.77f, 0.084f, -0.76f, 0.28f, 0.054f, 0.28f, 0.01f, v3_hex(0x14B8A6u), 0.82f);
    mb_box_bev(&gm, 0.60f, 0.080f, -0.46f, 0.62f, 0.046f, 0.20f, 0.008f, v3_hex(0x0D9488u), 0.78f);
    mb_upload(&gm, &sc->die_mali);

    /* 7 Detailed PL IP Macro-Blocks */
    struct { float x, z, w, d; uint32_t rgb; } ips[7] = {
        { -1.24f, 0.49f, 0.50f, 0.36f, 0x38BDF8u }, /* 0: IPC BRAM + HPM1 */
        { -0.68f, 0.49f, 0.46f, 0.36f, 0xFACC15u }, /* 1: IRQ Timebase */
        { -0.12f, 0.49f, 0.46f, 0.36f, 0x10B981u }, /* 2: ACP 64B Push */
        {  0.44f, 0.49f, 0.46f, 0.36f, 0xA78BFAu }, /* 3: HPC0 128b CCI */
        {  1.04f, 0.49f, 0.54f, 0.36f, 0xF43F5Eu }, /* 4: HP0 128b DDR */
        {  0.86f, 0.86f, 0.90f, 0.26f, 0xEC4899u }, /* 5: Vitis HLS (40 DSP) */
        { -0.20f, 0.86f, 0.96f, 0.26f, 0x84CC16u }, /* 6: AMS + ILA/VIO */
    };
    for (int i = 0; i < 7; ++i) {
        MB im = { 0 };
        mb_box_bev(&im, ips[i].x, 0.095f, ips[i].z, ips[i].w, 0.088f, ips[i].d, 0.014f, v3_hex(ips[i].rgb), 0.78f);
        /* Metallic status strip on front edge */
        mb_box_bev(&im, ips[i].x, 0.142f, ips[i].z, ips[i].w * 0.76f, 0.012f, 0.05f, 0.002f, v3(0.95f, 0.97f, 1.0f), 0.92f);
        mb_upload(&im, &sc->die_pl_ip[i]);
    }
}

static void build_waveguides_and_capsule(K26c3dScene *sc) {
    for (int p = 0; p < NUM_PATHS; ++p) {
        MB mb = { 0 };
        V3 pts[20];
        for (int i = 0; i < 20; ++i) pts[i] = eval_bezier(&PATHS[p], (float)i / 19.0f, NULL);
        mb_tube(&mb, pts, 20, 0.018f, 8, v3_hex(PATHS[p].rgb), 0.85f);
        mb_upload(&mb, &sc->wg_tube[p]);
    }
    /* Streamlined directional energy capsule oriented along +Z */
    MB pm = { 0 };
    mb_cyl(&pm, v3(0, 0, -0.075f), v3(0, 0, 0.0f), 0.008f, 0.036f, 10, 1, v3(1, 1, 1), 0.92f);
    mb_cyl(&pm, v3(0, 0, 0.0f), v3(0, 0, 0.085f), 0.036f, 0.006f, 10, 1, v3(1, 1, 1), 0.95f);
    mb_upload(&pm, &sc->pulse_cap);
}

/* ============================================================================
 * Public Lifecycle & Render Loop
 * ============================================================================ */
K26c3dScene *k26c_3d_scene_create(void) {
    K26c3dScene *sc = (K26c3dScene *)calloc(1, sizeof(*sc));
    if (!sc) return NULL;

    static const char *bg_a[] = { "aPos2" };
    static const char *pbr_a[] = { "aPos", "aNrm", "aCol", "aSpec" };
    static const char *fx_a[] = { "aPos", "aCol4" };

    sc->prog_bg  = link_prog(BG_VS, BG_FS, 1, bg_a, "BG");
    sc->prog_pbr = link_prog(PBR_VS, PBR_FS, 4, pbr_a, "PBR");
    sc->prog_fx  = link_prog(FX_VS, FX_FS, 2, fx_a, "FX");

    sc->u_mvp   = glGetUniformLocation(sc->prog_pbr, "uMVP");
    sc->u_model = glGetUniformLocation(sc->prog_pbr, "uModel");
    sc->u_nrm   = glGetUniformLocation(sc->prog_pbr, "uNormalMat");
    sc->u_cam   = glGetUniformLocation(sc->prog_pbr, "uCamPos");
    sc->u_tint  = glGetUniformLocation(sc->prog_pbr, "uTint");
    sc->u_em    = glGetUniformLocation(sc->prog_pbr, "uEmissive");
    sc->u_alpha = glGetUniformLocation(sc->prog_pbr, "uAlpha");
    sc->u_fx_mvp   = glGetUniformLocation(sc->prog_fx, "uMVP");
    sc->u_fx_scale = glGetUniformLocation(sc->prog_fx, "uFxScale");

    static const float quad[8] = { -1, -1, 1, -1, -1, 1, 1, 1 };
    glGenBuffers(1, &sc->bg_vbo);
    glBindBuffer(GL_ARRAY_BUFFER, sc->bg_vbo);
    glBufferData(GL_ARRAY_BUFFER, sizeof(quad), quad, GL_STATIC_DRAW);
    glBindBuffer(GL_ARRAY_BUFFER, 0);

    build_floor_and_guides(sc);
    build_carrier(sc);
    build_som(sc);
    build_zynqmp_die(sc);
    build_waveguides_and_capsule(sc);
    return sc;
}

static void draw_pbr(const K26c3dScene *sc, const GpuMesh *m, const float vp[16],
                     const float mod[16], V3 tint, V3 em, float alpha) {
    if (!m || m->idx_cnt <= 0) return;
    float mvp[16], nm[9];
    m4_mul(mvp, vp, mod);
    m3_normal(nm, mod);
    glUniformMatrix4fv(sc->u_mvp, 1, GL_FALSE, mvp);
    glUniformMatrix4fv(sc->u_model, 1, GL_FALSE, mod);
    glUniformMatrix3fv(sc->u_nrm, 1, GL_FALSE, nm);
    glUniform3f(sc->u_tint, tint.x, tint.y, tint.z);
    glUniform3f(sc->u_em, em.x, em.y, em.z);
    glUniform1f(sc->u_alpha, alpha);
    glBindBuffer(GL_ARRAY_BUFFER, m->vbo);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, m->ibo);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(CadVert), (const void *)offsetof(CadVert, px));
    glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, sizeof(CadVert), (const void *)offsetof(CadVert, nx));
    glVertexAttribPointer(2, 3, GL_FLOAT, GL_FALSE, sizeof(CadVert), (const void *)offsetof(CadVert, r));
    glVertexAttribPointer(3, 1, GL_FLOAT, GL_FALSE, sizeof(CadVert), (const void *)offsetof(CadVert, spec));
    glDrawElements(GL_TRIANGLES, m->idx_cnt, GL_UNSIGNED_SHORT, (const void *)0);
}

static void draw_fx(const K26c3dScene *sc, const GpuMesh *m, const float vp[16],
                    const float mod[16], float a_scale) {
    if (!m || m->idx_cnt <= 0) return;
    float mvp[16];
    m4_mul(mvp, vp, mod);
    glUniformMatrix4fv(sc->u_fx_mvp, 1, GL_FALSE, mvp);
    glUniform4f(sc->u_fx_scale, 1.0f, 1.0f, 1.0f, a_scale);
    glBindBuffer(GL_ARRAY_BUFFER, m->vbo);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, m->ibo);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(FxVert), (const void *)offsetof(FxVert, px));
    glVertexAttribPointer(1, 4, GL_FLOAT, GL_FALSE, sizeof(FxVert), (const void *)offsetof(FxVert, r));
    glDrawElements(GL_TRIANGLES, m->idx_cnt, GL_UNSIGNED_SHORT, (const void *)0);
}

static V3 core_mode_col(uint32_t m) {
    switch (m) {
    case CORE_MODE_OFFLINE: return v3_hex(0x475569u);
    case CORE_MODE_ISOL_RT: return v3_hex(0x10B981u);
    case CORE_MODE_AMP_EL1: return v3_hex(0xA78BFAu);
    case CORE_MODE_R5F_TCM:  return v3_hex(0xF59E0Bu);
    case CORE_MODE_FREERTOS: return v3_hex(0x22D3EEu);
    case CORE_MODE_LOCKSTEP: return v3_hex(0xFB923Cu);
    default:                 return v3_hex(0x3B82F6u);
    }
}

void k26c_3d_scene_render(K26c3dScene *sc, int vp_w, int vp_h, float time_s,
                          const K26cTelemetryShm *st) {
    if (!sc || vp_w <= 0 || vp_h <= 0) return;

    float g_ex = st ? clampf(st->explode_factor, 0.0f, 1.0f) : 0.85f;
    float g_yaw = (st && st->cam_seq > 0) ? st->cam_yaw_deg : (28.0f + sinf(time_s * 0.22f) * 20.0f);
    float g_pit = (st && st->cam_dist > 1.0f) ? clampf(st->cam_pitch_deg, 10.0f, 80.0f) : 29.0f;
    float g_dst = (st && st->cam_dist > 1.5f) ? clampf(st->cam_dist, 3.0f, 11.0f) : 7.05f;

    if (!sc->cam_init) {
        sc->smooth_yaw = g_yaw; sc->smooth_pit = g_pit; sc->smooth_dist = g_dst; sc->smooth_ex = g_ex;
        sc->cam_init = 1;
    } else {
        sc->smooth_yaw  += (g_yaw - sc->smooth_yaw) * 0.14f;
        sc->smooth_pit  += (g_pit - sc->smooth_pit) * 0.14f;
        sc->smooth_dist += (g_dst - sc->smooth_dist) * 0.14f;
        sc->smooth_ex   += (g_ex  - sc->smooth_ex)  * 0.14f;
    }
    float ex = sc->smooth_ex;
    float yaw = sc->smooth_yaw * PI_F / 180.0f;
    float pit = sc->smooth_pit * PI_F / 180.0f;
    float dst = sc->smooth_dist;
    V3 ctr = v3(0.0f, 0.10f * ex, 0.0f);
    V3 eye = v3(ctr.x + dst * cosf(pit) * sinf(yaw),
                ctr.y + dst * sinf(pit),
                ctr.z + dst * cosf(pit) * cosf(yaw));

    float proj[16], view[16], vp[16];
    m4_persp(proj, 38.0f * PI_F / 180.0f, (float)vp_w / (float)vp_h, 0.1f, 40.0f);
    m4_look(view, eye, ctr);
    m4_mul(vp, proj, view);
    memcpy(sc->last_vp, vp, 64);
    sc->last_ex = ex;

    glViewport(0, 0, vp_w, vp_h);
    glDisable(GL_SCISSOR_TEST);
    glDisable(GL_CULL_FACE);
    glDisable(GL_BLEND);
    glDepthMask(GL_TRUE);
    glClear(GL_DEPTH_BUFFER_BIT);

    /* 1. Radial Studio Spotlight Backdrop */
    glDisable(GL_DEPTH_TEST);
    glDepthMask(GL_FALSE);
    glUseProgram(sc->prog_bg);
    glBindBuffer(GL_ARRAY_BUFFER, sc->bg_vbo);
    glEnableVertexAttribArray(0);
    glDisableVertexAttribArray(1);
    glDisableVertexAttribArray(2);
    glDisableVertexAttribArray(3);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 8, (const void *)0);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);

    /* 2. Opaque PBR Metallic & Silicon Die Pass */
    glDepthMask(GL_TRUE);
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LEQUAL);
    glUseProgram(sc->prog_pbr);
    glUniform3f(sc->u_cam, eye.x, eye.y, eye.z);
    glEnableVertexAttribArray(0);
    glEnableVertexAttribArray(1);
    glEnableVertexAttribArray(2);
    glEnableVertexAttribArray(3);

    float m_id[16], m_l0[16], m_l1[16], m_l2[16], m_fan[16];
    m4_id(m_id);
    float y0 = -0.88f * ex;
    float y2 =  0.96f * ex + 0.16f;
    m4_trans(m_l0, 0.0f, y0, 0.0f);
    m4_trans(m_l1, 0.0f, 0.0f, 0.0f);
    m4_trans(m_l2, 0.0f, y2, 0.0f);

    uint32_t paths = st ? st->active_paths : (PATH_ACP_L2 | PATH_IRQ_PL_A53 | PATH_IPC_BRAM);
    float t_pl = st ? st->temp_pl_c : 27.0f;
    float pwr  = st ? st->power_w   : 3.4f;
    sc->fan_angle = time_s * (3.5f + clampf((t_pl - 24.0f) * 0.25f, 0.0f, 8.0f));
    m4_trans_roty(m_fan, -0.22f, 0.21f, 0.0f, sc->fan_angle);

    /* Layer 0: KV260 Carrier */
    draw_pbr(sc, &sc->carrier, vp, m_l0, v3(1, 1, 1), v3(0, 0, 0), 1.0f);

    /* Layer 1: K26C SOM + DDR4 + INA260 + Spinning Fan */
    draw_pbr(sc, &sc->som_static, vp, m_l1, v3(1, 1, 1), v3(0, 0, 0), 1.0f);
    int ddr_on = (paths & (PATH_HP0_DDR | PATH_HP1_HLS | PATH_DDR_STRESS)) != 0U;
    draw_pbr(sc, &sc->som_ddr4, vp, m_l1, v3(1, 1, 1),
             ddr_on ? v3_scale(v3_hex(0xF43F5Eu), 0.28f + 0.14f * sinf(time_s * 6.0f)) : v3(0, 0, 0), 1.0f);
    draw_pbr(sc, &sc->som_ina, vp, m_l1, v3(1, 1, 1),
             v3_scale(v3_hex(0x10B981u), 0.22f + clampf(pwr / 10.0f, 0.0f, 0.5f)), 1.0f);
    draw_pbr(sc, &sc->som_fan, vp, m_fan, v3(1, 1, 1), v3(0.05f, 0.14f, 0.20f), 1.0f);

    /* Layer 2: Zynq UltraScale+ MPSoC Silicon Die */
    draw_pbr(sc, &sc->die_base, vp, m_l2, v3(1, 1, 1), v3(0, 0, 0), 1.0f);
    float tn = clampf((t_pl - 24.0f) / 50.0f, 0.0f, 1.0f);
    draw_pbr(sc, &sc->die_pl_fabric, vp, m_l2,
             v3(0.85f + 0.45f * tn, 1.0f - 0.35f * tn, 1.05f - 0.55f * tn),
             v3(0.18f * tn, 0.03f, 0.04f), 1.0f);

    for (int i = 0; i < 4; ++i) {
        V3 mc = core_mode_col(st ? st->core_mode[i] : (i < 2 ? CORE_MODE_SMP : CORE_MODE_ISOL_RT));
        float ld = st ? clampf(st->core_load_pct[i] / 100.0f, 0.08f, 1.0f) : 0.25f;
        draw_pbr(sc, &sc->die_a53[i], vp, m_l2, mc, v3_scale(mc, 0.28f * ld), 1.0f);
    }
    int l2_on  = (paths & (PATH_ACP_L2 | PATH_L2_CACHE)) != 0U;
    int cci_on = (paths & PATH_HPC0_CCI) != 0U;
    int r5_on  = (paths & (PATH_HPM0_LPD | PATH_IRQ_PL_R5F | PATH_TCM_R5F | PATH_IPC_BRAM)) != 0U;
    draw_pbr(sc, &sc->die_l2,   vp, m_l2, v3(1, 1, 1), v3_scale(v3_hex(0x06B6D4u), l2_on  ? 0.52f : 0.08f), 1.0f);
    draw_pbr(sc, &sc->die_cci,  vp, m_l2, v3(1, 1, 1), v3_scale(v3_hex(0xA78BFAu), cci_on ? 0.58f : 0.06f), 1.0f);
    for (int r = 0; r < 2; ++r) {
        uint32_t rm_mode = st ? st->core_mode[4 + r] : CORE_MODE_R5F_TCM;
        V3 rc = core_mode_col(rm_mode);
        float rload = st ? clampf(st->core_load_pct[4 + r] / 100.0f, 0.08f, 1.0f) : (r5_on ? 0.65f : 0.22f);
        float em_k = (rm_mode == CORE_MODE_OFFLINE) ? 0.02f : (r5_on ? (0.48f * rload + 0.18f) : (0.18f + 0.14f * rload));
        draw_pbr(sc, &sc->die_r5f[r], vp, m_l2, rc, v3_scale(rc, em_k), 1.0f);
    }
    draw_pbr(sc, &sc->die_ddrc, vp, m_l2, v3(1, 1, 1), v3_scale(v3_hex(0x84CC16u), ddr_on ? 0.42f : 0.06f), 1.0f);
    draw_pbr(sc, &sc->die_mali, vp, m_l2, v3(1, 1, 1), v3_scale(v3_hex(0x2DD4BFu), 0.24f + 0.08f * sinf(time_s * 3.0f)), 1.0f);

    static const uint32_t IP_MASK[7] = {
        PATH_HPM1_FPD | PATH_IPC_BRAM,
        PATH_IRQ_PL_A53 | PATH_IRQ_PL_R5F | PATH_HPM0_FPD | PATH_HPM0_LPD,
        PATH_ACP_L2, PATH_HPC0_CCI, PATH_HP0_DDR, PATH_HP1_HLS, PATH_ILA_VIO
    };
    for (int i = 0; i < 7; ++i) {
        int on = (paths & IP_MASK[i]) != 0U;
        V3 ec = v3(0.18f, 0.22f, 0.28f);
        if (on) {
            static const uint32_t IP_COL[7] = { 0x38BDF8u, 0xFACC15u, 0x10B981u, 0xA78BFAu, 0xF43F5Eu, 0xEC4899u, 0x84CC16u };
            ec = v3_scale(v3_hex(IP_COL[i]), 0.48f + 0.16f * sinf(time_s * 5.0f + (float)i));
        }
        draw_pbr(sc, &sc->die_pl_ip[i], vp, m_l2, v3(1, 1, 1), on ? ec : v3(0, 0, 0), 1.0f);
    }

    /* Active Directional 3D Streaming Energy Capsules along Bezier Waveguides */
    for (int p = 0; p < NUM_PATHS; ++p) {
        if ((paths & PATHS[p].bit) == 0U) continue;
        V3 pc = v3_hex(PATHS[p].rgb);
        for (int k = 0; k < 4; ++k) {
            float u = fmodf(time_s * PATHS[p].speed * 0.72f + (float)k * 0.25f, 1.0f);
            V3 tang, pos = eval_bezier(&PATHS[p], u, &tang);
            pos.y += y2;
            float fade = sinf(u * PI_F);
            float m_cap[16];
            m4_orient_z(m_cap, pos, tang, 0.72f + 0.42f * fade, 0.90f + 0.55f * fade);
            draw_pbr(sc, &sc->pulse_cap, vp, m_cap, pc, v3_scale(pc, 0.88f + 0.55f * fade), 1.0f);
        }
    }

    /* 3. Translucent Waveguide Tubes + CAD Grid + Vertical Layer Guides */
    glEnable(GL_BLEND);
    glDepthMask(GL_FALSE);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    for (int p = 0; p < NUM_PATHS; ++p) {
        int on = (paths & PATHS[p].bit) != 0U;
        V3 pc = v3_hex(PATHS[p].rgb);
        draw_pbr(sc, &sc->wg_tube[p], vp, m_l2, v3(1, 1, 1),
                 on ? v3_scale(pc, 0.42f) : v3(0, 0, 0), on ? 0.80f : 0.14f);
    }

    glUseProgram(sc->prog_fx);
    glEnableVertexAttribArray(0);
    glEnableVertexAttribArray(1);
    glDisableVertexAttribArray(2);
    glDisableVertexAttribArray(3);
    draw_fx(sc, &sc->floor_grid, vp, m_id, 1.0f);
    if (ex > 0.15f) {
        float m_g[16];
        m4_trs(m_g, 0.0f, 0.08f * ex, 0.0f, 1.0f, ex, 1.0f);
        draw_fx(sc, &sc->die_guides, vp, m_g, 0.75f);
    }

    /* 4. Restore clean GLES 2.0 state for 2D DashGfx HUD */
    glDepthMask(GL_TRUE);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    glDisable(GL_SCISSOR_TEST);
    glDisable(GL_BLEND);
    glDisableVertexAttribArray(0);
    glDisableVertexAttribArray(1);
    glDisableVertexAttribArray(2);
    glDisableVertexAttribArray(3);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
    glUseProgram(0);
}

int k26c_3d_scene_get_labels(const K26c3dScene *sc, int vp_w, int vp_h,
                             K26cProjectedLabel *out, int max_out) {
    if (!sc || !out || max_out <= 0) return 0;
    float y2 = 0.96f * sc->last_ex + 0.16f;
    struct { V3 p; uint32_t rgb; const char *txt; } defs[NUM_LABELS] = {
        { { -1.00f, y2 + 0.24f, -0.73f }, 0x3B82F6u, "PS: 4x A53 + NEON" },
        { { -0.68f, y2 + 0.22f, -0.37f }, 0x06B6D4u, "1MB L2 + CCI-400" },
        { { -0.96f, y2 + 0.22f, -0.05f }, 0xF59E0Bu, "Dual R5F_0/1 · 256K TCM" },
        { {  0.60f, y2 + 0.22f, -0.62f }, 0x2DD4BFu, "Mali-400 MP2" },
        { { -0.10f, y2 + 0.22f, -0.68f }, 0x84CC16u, "DDR4 Ctrl + OCM" },
        { { -0.12f, y2 + 0.26f,  0.49f }, 0x10B981u, "ACP 64B Push" },
        { {  0.74f, y2 + 0.26f,  0.49f }, 0xF43F5Eu, "HPC0 / HP0 DMA" },
        { {  0.86f, y2 + 0.26f,  0.86f }, 0xEC4899u, "Vitis HLS (40 DSP)" },
        { { -0.20f, y2 + 0.26f,  0.86f }, 0x84CC16u, "AMS + ILA / VIO" },
        { {  1.06f, 0.20f,       0.20f }, 0x94A3B8u, "K26C · 4GB DDR4" },
    };
    const float *m = sc->last_vp;
    int cnt = 0;
    for (int i = 0; i < NUM_LABELS && cnt < max_out; ++i) {
        V3 p = defs[i].p;
        float cx = m[0] * p.x + m[4] * p.y + m[8]  * p.z + m[12];
        float cy = m[1] * p.x + m[5] * p.y + m[9]  * p.z + m[13];
        float cw = m[3] * p.x + m[7] * p.y + m[11] * p.z + m[15];
        if (cw <= 0.1f) { out[cnt].visible = 0; continue; }
        float nx = cx / cw, ny = cy / cw;
        out[cnt].sx = (nx * 0.5f + 0.5f) * (float)vp_w;
        out[cnt].sy = (0.5f - ny * 0.5f) * (float)vp_h;
        out[cnt].visible = (nx > -0.95f && nx < 0.95f && ny > -0.95f && ny < 0.95f);
        out[cnt].rgb = defs[i].rgb;
        out[cnt].text = defs[i].txt;
        cnt++;
    }
    return cnt;
}

void k26c_3d_scene_destroy(K26c3dScene *sc) {
    if (!sc) return;
    mesh_free(&sc->floor_grid); mesh_free(&sc->carrier);
    mesh_free(&sc->som_static); mesh_free(&sc->som_ddr4); mesh_free(&sc->som_ina); mesh_free(&sc->som_fan);
    mesh_free(&sc->die_base); mesh_free(&sc->die_pl_fabric);
    for (int i = 0; i < 4; ++i) mesh_free(&sc->die_a53[i]);
    mesh_free(&sc->die_l2); mesh_free(&sc->die_cci);
    mesh_free(&sc->die_r5f[0]); mesh_free(&sc->die_r5f[1]);
    mesh_free(&sc->die_mali); mesh_free(&sc->die_ddrc);
    for (int i = 0; i < 7; ++i) mesh_free(&sc->die_pl_ip[i]);
    mesh_free(&sc->die_guides); mesh_free(&sc->pulse_cap);
    for (int i = 0; i < NUM_PATHS; ++i) mesh_free(&sc->wg_tube[i]);
    if (sc->bg_vbo) glDeleteBuffers(1, &sc->bg_vbo);
    if (sc->prog_bg) glDeleteProgram(sc->prog_bg);
    if (sc->prog_pbr) glDeleteProgram(sc->prog_pbr);
    if (sc->prog_fx) glDeleteProgram(sc->prog_fx);
    free(sc);
}
