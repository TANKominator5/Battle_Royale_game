/*
 * Survive Royale - minimal column-major 4x4 matrix math (GL convention).
 * World: +Y up; the camera looks along -Z at yaw 0. Header-only, no heap.
 */
#ifndef SR_MAT4_H
#define SR_MAT4_H

#include <math.h>
#include <string.h>

typedef struct Mat4 { float m[16]; } Mat4;     /* m[col * 4 + row] */
typedef struct Vec3 { float x, y, z; } Vec3;

static inline Mat4 mat4_identity(void)
{
    Mat4 r;
    memset(&r, 0, sizeof r);
    r.m[0] = r.m[5] = r.m[10] = r.m[15] = 1.0f;
    return r;
}

static inline Mat4 mat4_mul(const Mat4 *a, const Mat4 *b)
{
    Mat4 r;
    for (int c = 0; c < 4; ++c)
        for (int row = 0; row < 4; ++row)
            r.m[c * 4 + row] = a->m[0 * 4 + row] * b->m[c * 4 + 0] + a->m[1 * 4 + row] * b->m[c * 4 + 1] +
                               a->m[2 * 4 + row] * b->m[c * 4 + 2] + a->m[3 * 4 + row] * b->m[c * 4 + 3];
    return r;
}

static inline Mat4 mat4_perspective(float fovy_deg, float aspect, float znear, float zfar)
{
    const float f = 1.0f / tanf(fovy_deg * 0.5f * 3.14159265f / 180.0f);
    Mat4 r;
    memset(&r, 0, sizeof r);
    r.m[0] = f / aspect;
    r.m[5] = f;
    r.m[10] = (zfar + znear) / (znear - zfar);
    r.m[11] = -1.0f;
    r.m[14] = 2.0f * zfar * znear / (znear - zfar);
    return r;
}

/* Rotation-only view for a camera at the origin with yaw (around +Y, 0 = -Z)
 * and pitch (up positive), in degrees. */
static inline Mat4 mat4_view_yaw_pitch(float yaw_deg, float pitch_deg, Vec3 *forward_out)
{
    const float y = yaw_deg * 3.14159265f / 180.0f, p = pitch_deg * 3.14159265f / 180.0f;
    const Vec3 f = { sinf(y) * cosf(p), sinf(p), -cosf(y) * cosf(p) };
    /* right = normalize(f x up), up' = right x f */
    Vec3 r = { -f.z, 0.0f, f.x };
    const float rl = sqrtf(r.x * r.x + r.z * r.z);
    r.x /= rl; r.z /= rl;
    const Vec3 u = { r.y * f.z - r.z * f.y, r.z * f.x - r.x * f.z, r.x * f.y - r.y * f.x };
    Mat4 m = mat4_identity();
    m.m[0] = r.x; m.m[4] = r.y; m.m[8]  = r.z;
    m.m[1] = u.x; m.m[5] = u.y; m.m[9]  = u.z;
    m.m[2] = -f.x; m.m[6] = -f.y; m.m[10] = -f.z;
    if (forward_out) *forward_out = f;
    return m;
}

/* Model matrix: translate(t) * uniform scale(s). */
static inline Mat4 mat4_translate_scale(float tx, float ty, float tz, float s)
{
    Mat4 r = mat4_identity();
    r.m[0] = r.m[5] = r.m[10] = s;
    r.m[12] = tx; r.m[13] = ty; r.m[14] = tz;
    return r;
}

static inline Mat4 mat4_rotate_y(float deg)
{
    const float a = deg * 3.14159265f / 180.0f, c = cosf(a), s = sinf(a);
    Mat4 r = mat4_identity();
    r.m[0] = c;  r.m[8]  = s;
    r.m[2] = -s; r.m[10] = c;
    return r;
}

#endif /* SR_MAT4_H */
