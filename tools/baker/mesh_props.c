/* Survive Royale baker - small non-map meshes for props.bin.
 * M9: placeholder player (13 flat-shaded boxes, 156 tris) so third-person
 * movement can be judged; M15 replaces it with the real soldier (part ids,
 * limb swing, gear). Faces are lit with the same sun as the terrain. */
#include <math.h>
#include <string.h>

#include "baker.h"
#include "propsfile.h"

static int16_t q(double v)
{
    v *= PROPS_MESH_UNITS;
    v = v < 0.0 ? v - 0.5 : v + 0.5;
    return (int16_t)v;
}

static uint8_t c8(double v) { return (uint8_t)(v < 0.0 ? 0 : (v > 255.0 ? 255 : v + 0.5)); }

typedef struct MeshOut { Bytes vb, ib; uint32_t nv; } MeshOut;

static void face(MeshOut *m, const double p[4][3], const double rgb[3])
{
    const double ux = p[1][0] - p[0][0], uy = p[1][1] - p[0][1], uz = p[1][2] - p[0][2];
    const double vx = p[3][0] - p[0][0], vy = p[3][1] - p[0][1], vz = p[3][2] - p[0][2];
    double nx = uy * vz - uz * vy, ny = uz * vx - ux * vz, nz = ux * vy - uy * vx;
    const double nl = sqrt(nx * nx + ny * ny + nz * nz);
    nx /= nl; ny /= nl; nz /= nl;
    double ndl = nx * MAP_SUN_X + ny * MAP_SUN_Y + nz * MAP_SUN_Z;
    if (ndl < 0.0) ndl = 0.0;
    const double s = 0.62 + 0.55 * ndl;
    for (int k = 0; k < 4; ++k) {
        uint8_t *v = bytes_grow(&m->vb, MAP_VERTEX_STRIDE);
        le_wr16(v + 0, (uint16_t)q(p[k][0]));
        le_wr16(v + 2, (uint16_t)q(p[k][1]));
        le_wr16(v + 4, (uint16_t)q(p[k][2]));
        le_wr16(v + 6, 0);
        v[8] = c8(rgb[0] * s); v[9] = c8(rgb[1] * s); v[10] = c8(rgb[2] * s); v[11] = 0;
    }
    const uint16_t b = (uint16_t)m->nv;
    const uint16_t idx[6] = { b, (uint16_t)(b + 1), (uint16_t)(b + 2), b, (uint16_t)(b + 2), (uint16_t)(b + 3) };
    for (int k = 0; k < 6; ++k) le_wr16(bytes_grow(&m->ib, 2), idx[k]);
    m->nv += 4;
}

static void box(MeshOut *m, double x0, double y0, double z0, double x1, double y1, double z1, uint32_t hex)
{
    const double rgb[3] = { (double)((hex >> 16) & 0xFF), (double)((hex >> 8) & 0xFF), (double)(hex & 0xFF) };
    const double f[6][4][3] = {
        { {x0, y0, z1}, {x1, y0, z1}, {x1, y1, z1}, {x0, y1, z1} },
        { {x1, y0, z0}, {x0, y0, z0}, {x0, y1, z0}, {x1, y1, z0} },
        { {x1, y0, z1}, {x1, y0, z0}, {x1, y1, z0}, {x1, y1, z1} },
        { {x0, y0, z0}, {x0, y0, z1}, {x0, y1, z1}, {x0, y1, z0} },
        { {x0, y1, z1}, {x1, y1, z1}, {x1, y1, z0}, {x0, y1, z0} },
        { {x0, y0, z0}, {x1, y0, z0}, {x1, y0, z1}, {x0, y0, z1} },
    };
    for (int k = 0; k < 6; ++k) face(m, f[k], rgb);
}

/* Appends the section payload (u32 vcount, u32 icount, verts, indices). */
void mesh_player_build(Bytes *out, uint32_t *vcount)
{
    MeshOut m;
    memset(&m, 0, sizeof m);
    /* Facing -Z: the visor and the pack tell front from back. */
    const uint32_t cloth = 0x3F4A5A, skin = 0xC39A7A, boot = 0x2E3034, gear = 0x4F5A3A;
    box(&m, -0.20, 0.95, -0.12, 0.20, 1.48, 0.12, cloth);   /* torso */
    box(&m, -0.11, 1.50, -0.11, 0.11, 1.72, 0.11, skin);    /* head */
    box(&m, -0.13, 1.66, -0.13, 0.13, 1.79, 0.13, gear);    /* helmet */
    box(&m, -0.09, 1.56, -0.135, 0.09, 1.62, -0.11, boot);  /* visor (front) */
    box(&m, -0.17, 1.02, 0.12, 0.17, 1.42, 0.30, gear);     /* backpack (back) */
    box(&m, -0.33, 1.18, -0.07, -0.21, 1.46, 0.07, cloth);  /* arms */
    box(&m, -0.33, 0.92, -0.07, -0.21, 1.18, 0.07, skin);
    box(&m, 0.21, 1.18, -0.07, 0.33, 1.46, 0.07, cloth);
    box(&m, 0.21, 0.92, -0.07, 0.33, 1.18, 0.07, skin);
    box(&m, -0.18, 0.50, -0.09, -0.02, 0.95, 0.09, cloth);  /* legs */
    box(&m, -0.18, 0.00, -0.11, -0.02, 0.50, 0.09, boot);
    box(&m, 0.02, 0.50, -0.09, 0.18, 0.95, 0.09, cloth);
    box(&m, 0.02, 0.00, -0.11, 0.18, 0.50, 0.09, boot);

    const uint32_t icount = m.ib.size / 2u;
    le_wr32(bytes_grow(out, 4), m.nv);
    le_wr32(bytes_grow(out, 4), icount);
    bytes_put(out, m.vb.p, m.vb.size);
    bytes_put(out, m.ib.p, m.ib.size);
    *vcount = m.nv;
}
