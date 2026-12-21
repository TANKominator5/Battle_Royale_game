/* Survive Royale - terrain renderer (see terrain.h). */
#include "render/terrain.h"

#include <math.h>
#include <stdint.h>
#include <string.h>

#include "config.h"
#include "render/fog.h"
#include "core/mat4.h"
#include "platform/clock.h"
#include "platform/log.h"
#include "propsfile.h"
#include "render/shaders.h"

#define CHUNKS (MAP_CHUNK_COUNT * MAP_CHUNK_COUNT)

int terrain_gl_init(TerrainGL *t, World *w, AAssetManager *am)
{
    memset(t, 0, sizeof *t);
    if (!w->info.ok) return 0;
    const int64_t t0 = clock_now_ns();
    if (!world_geometry_acquire(w, am, "map.bin")) return 0;

    t->prog = gl_build_program("terrain", k_world_vs, k_world_fs);
    if (!t->prog) { world_geometry_release(w); return 0; }
    t->u_mvp = glGetUniformLocation(t->prog, "u_mvp");
    t->u_cam = glGetUniformLocation(t->prog, "u_cam");
    t->u_fog = glGetUniformLocation(t->prog, "u_fog");
    t->u_uv = glGetUniformLocation(t->prog, "u_uv_scale");
    t->u_fogcol = glGetUniformLocation(t->prog, "u_fog_col");
    glUseProgram(t->prog);
    glUniform1i(glGetUniformLocation(t->prog, "u_tex"), 0);

    glGenBuffers(1, &t->vbo);
    glGenBuffers(1, &t->ibo);
    glBindBuffer(GL_ARRAY_BUFFER, t->vbo);
    glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)w->vb_size, w->vb, GL_STATIC_DRAW);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, t->ibo);
    glBufferData(GL_ELEMENT_ARRAY_BUFFER, (GLsizeiptr)w->ib_size, w->ib, GL_STATIC_DRAW);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
    t->upload_bytes = w->vb_size + w->ib_size;
    if (w->apron_icount && w->apron_vb) {
        glGenBuffers(1, &t->apron_vbo);
        glGenBuffers(1, &t->apron_ibo);
        glBindBuffer(GL_ARRAY_BUFFER, t->apron_vbo);
        glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)(w->apron_vcount * MAP_VERTEX_STRIDE), w->apron_vb, GL_STATIC_DRAW);
        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, t->apron_ibo);
        glBufferData(GL_ELEMENT_ARRAY_BUFFER, (GLsizeiptr)(w->apron_icount * 2u), w->apron_ib, GL_STATIC_DRAW);
        glBindBuffer(GL_ARRAY_BUFFER, 0);
        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
        t->apron_icount = (GLsizei)w->apron_icount;
        t->upload_bytes += w->apron_vcount * MAP_VERTEX_STRIDE + w->apron_icount * 2u;
    }
    world_geometry_release(w);                 /* mapped pages leave the process */

    memset(t->lod_state, 1, sizeof t->lod_state);   /* start coarse; hysteresis refines */
    t->upload_ms = ns_to_ms(clock_now_ns() - t0);
    t->ready = gl_check_errors("terrain_gl_init") == 0;
    LOGI("terrain: uploaded %u bytes (VB+IB) in %.1f ms, asset released", t->upload_bytes, t->upload_ms);
    return t->ready;
}

void terrain_gl_lost(TerrainGL *t) { memset(t, 0, sizeof *t); }

typedef struct Pick { float dist; uint16_t chunk, lod; } Pick;

/* Frustum planes (a,b,c,d), normals pointing inward, from a column-major
 * clip matrix (Gribb/Hartmann). */
static void frustum_planes(const Mat4 *m, float p[6][4])
{
    for (int i = 0; i < 4; ++i) {
        const float r0 = m->m[i * 4 + 0], r1 = m->m[i * 4 + 1], r2 = m->m[i * 4 + 2], r3 = m->m[i * 4 + 3];
        p[0][i] = r3 + r0; p[1][i] = r3 - r0;      /* left, right */
        p[2][i] = r3 + r1; p[3][i] = r3 - r1;      /* bottom, top */
        p[4][i] = r3 + r2; p[5][i] = r3 - r2;      /* near, far */
    }
}

/* AABB (camera-relative) fully outside any plane? Uses the "positive vertex". */
static int aabb_outside(const float p[6][4], const float mn[3], const float mx[3])
{
    for (int k = 0; k < 6; ++k) {
        const float x = p[k][0] >= 0.0f ? mx[0] : mn[0];
        const float y = p[k][1] >= 0.0f ? mx[1] : mn[1];
        const float z = p[k][2] >= 0.0f ? mx[2] : mn[2];
        if (p[k][0] * x + p[k][1] * y + p[k][2] * z + p[k][3] < 0.0f) return 1;
    }
    return 0;
}

void terrain_render(TerrainGL *t, const World *w, const TerrainView *v, int32_t width, int32_t height,
                    GLuint tex, RenderCounters *rc)
{
    const float fog_r = SKY_FOG_R / 255.0f, fog_g = SKY_FOG_G / 255.0f, fog_b = SKY_FOG_B / 255.0f;
    glViewport(0, 0, width, height);
    glClearColor(fog_r, fog_g, fog_b, 1.0f);
    glClearDepthf(1.0f);
    glClearStencil(0);
    glDepthMask(GL_TRUE);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);
    memset(&t->last, 0, sizeof t->last);
    if (!t->ready) return;

    float planes[6][4];
    frustum_planes(&v->vp, planes);

    /* Visible chunks within the view distance, sorted near to far. */
    Pick picks[CHUNKS];
    int n = 0;
    for (int c = 0; c < (int)CHUNKS; ++c) {
        const float ox = (float)(c % MAP_CHUNK_COUNT) * MAP_CHUNK_M, oz = (float)(c / MAP_CHUNK_COUNT) * MAP_CHUNK_M;
        /* Nearest point of the chunk's footprint to the camera (xz). */
        const float nx = v->cam[0] < ox ? ox : (v->cam[0] > ox + MAP_CHUNK_M ? ox + MAP_CHUNK_M : v->cam[0]);
        const float nz = v->cam[2] < oz ? oz : (v->cam[2] > oz + MAP_CHUNK_M ? oz + MAP_CHUNK_M : v->cam[2]);
        const float d = sqrtf((nx - v->cam[0]) * (nx - v->cam[0]) + (nz - v->cam[2]) * (nz - v->cam[2]));
        if (d > v->view_dist) continue;
        t->last.in_range++;
        const ChunkInfo *ci = &w->chunks[c];
        /* Exact baked extent: canopies and roofs can overhang the 62.5 m square. */
        const float mn[3] = { ox + ci->min_x - v->cam[0], ci->min_y - v->cam[1], oz + ci->min_z - v->cam[2] };
        const float mx[3] = { ox + ci->max_x - v->cam[0], ci->max_y - v->cam[1], oz + ci->max_z - v->cam[2] };
        if (aabb_outside(planes, mn, mx)) continue;
        int k = n++;
        while (k > 0 && picks[k - 1].dist > d) { picks[k] = picks[k - 1]; --k; }
        picks[k].dist = d;
        picks[k].chunk = (uint16_t)c;
        picks[k].lod = 1;
    }
    t->last.visible = n;
    if (n > t->max_visible) t->max_visible = n;
    if (n > v->max_draws) {
        t->last.capped = n - v->max_draws;
        t->capped_frames++;
        n = v->max_draws;
    }

    const float scale = 1.0f / MAP_POS_UNITS;
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LESS);
    glDisable(GL_CULL_FACE);                   /* skirts are seen from both sides */
    glUseProgram(t->prog);
    glUniform1f(t->u_uv, 1.0f / (PROPS_DETAIL_REPEAT_M * MAP_POS_UNITS));
    glUniform3f(t->u_fogcol, fog_r, fog_g, fog_b);
    glUniform4f(t->u_fog, g_fog.start, 1.0f / (g_fog.end - g_fog.start), scale, 0.0f);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, tex);
    glBindBuffer(GL_ARRAY_BUFFER, t->vbo);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, t->ibo);
    glEnableVertexAttribArray(ATTR_POS);
    glEnableVertexAttribArray(ATTR_COLOR);

    int cost = t->apron_icount / 3;
    for (int i = 0; i < n; ++i) {
        const int c = picks[i].chunk;
        const float ox = (float)(c % MAP_CHUNK_COUNT) * MAP_CHUNK_M, oz = (float)(c / MAP_CHUNK_COUNT) * MAP_CHUNK_M;
        const float dx = ox + MAP_CHUNK_M * 0.5f - v->cam[0], dz = oz + MAP_CHUNK_M * 0.5f - v->cam[2];
        /* M31: height above the chunk counts too (zero on the ground: the camera is below its trees and
         * roofs), so the parachute descent sees the ground at LOD1 until it is close. */
        const float dy = v->cam[1] > w->chunks[c].max_y ? v->cam[1] - w->chunks[c].max_y : 0.0f;
        const float centre = sqrtf(dx * dx + dz * dz + dy * dy);
        const float r0 = v->lod0_m > 0.0f ? v->lod0_m : TERRAIN_LOD0_M;
        if (centre < r0 - TERRAIN_LOD0_HYST_M) t->lod_state[c] = 0;          /* hysteresis */
        else if (centre > r0 + TERRAIN_LOD0_HYST_M) t->lod_state[c] = 1;
        picks[i].lod = t->lod_state[c];
        cost += (int)(w->chunks[c].lod[picks[i].lod].icount / 3u);
    }
    /* Only coarsen distant chunks; keep the walkable surroundings intact.
     * Leave the distance hysteresis alone so the override is reversible. */
    for (int i = n - 1; v->tri_budget > 0 && cost > v->tri_budget && i >= 0; --i) {
        if (picks[i].lod || picks[i].dist <= 0.0f) continue;
        const ChunkLod *levels = w->chunks[picks[i].chunk].lod;
        const int saving = ((int)levels[0].icount - (int)levels[1].icount) / 3;
        if (saving <= 0) continue;
        cost -= saving;
        t->last.reduced = 1;
        picks[i].lod = 1;
    }
    for (int i = 0; i < n; ++i) {                /* near to far: early-Z friendly */
        const int c = picks[i].chunk;
        const float ox = (float)(c % MAP_CHUNK_COUNT) * MAP_CHUNK_M, oz = (float)(c / MAP_CHUNK_COUNT) * MAP_CHUNK_M;
        const int lod = picks[i].lod;
        const ChunkLod *l = &w->chunks[c].lod[lod];
        const Mat4 m = mat4_translate_scale(ox - v->cam[0], -v->cam[1], oz - v->cam[2], scale);
        const Mat4 mvp = mat4_mul(&v->vp, &m);
        glUniformMatrix4fv(t->u_mvp, 1, GL_FALSE, mvp.m);
        glUniform3f(t->u_cam, (v->cam[0] - ox) * MAP_POS_UNITS, v->cam[1] * MAP_POS_UNITS, (v->cam[2] - oz) * MAP_POS_UNITS);
        const char *base = (const char *)(uintptr_t)l->vb_offset;
        glVertexAttribPointer(ATTR_POS, 4, GL_SHORT, GL_FALSE, MAP_VERTEX_STRIDE, base);
        glVertexAttribPointer(ATTR_COLOR, 4, GL_UNSIGNED_BYTE, GL_TRUE, MAP_VERTEX_STRIDE, base + 8);
        glDrawElements(GL_TRIANGLES, (GLsizei)l->icount, GL_UNSIGNED_SHORT, (const void *)(uintptr_t)l->ib_offset);
        t->last.draws++;
        t->last.tris += (int)(l->icount / 3u);
        if (lod == 0) t->last.lod0++;
    }
    rc->draws += (uint32_t)t->last.draws;
    rc->tris += (uint32_t)t->last.tris;

    /* Sea apron: one draw when the camera is within view distance of it. */
    t->apron_drawn = 0;
    if (t->apron_icount) {
        const float nx = v->cam[0] < w->apron_min[0] ? w->apron_min[0] : (v->cam[0] > w->apron_max[0] ? w->apron_max[0] : v->cam[0]);
        const float nz = v->cam[2] < w->apron_min[1] ? w->apron_min[1] : (v->cam[2] > w->apron_max[1] ? w->apron_max[1] : v->cam[2]);
        const float d = sqrtf((nx - v->cam[0]) * (nx - v->cam[0]) + (nz - v->cam[2]) * (nz - v->cam[2]));
        if (d < v->view_dist) {
            const float as = 1.0f / MAP_APRON_UNITS;
            const Mat4 m = mat4_translate_scale(-v->cam[0], -v->cam[1], -v->cam[2], as);
            const Mat4 mvp = mat4_mul(&v->vp, &m);
            glUniformMatrix4fv(t->u_mvp, 1, GL_FALSE, mvp.m);
            glUniform3f(t->u_cam, v->cam[0] * MAP_APRON_UNITS, v->cam[1] * MAP_APRON_UNITS, v->cam[2] * MAP_APRON_UNITS);
            glUniform4f(t->u_fog, g_fog.start, 1.0f / (g_fog.end - g_fog.start), as, 0.0f);
            glBindBuffer(GL_ARRAY_BUFFER, t->apron_vbo);
            glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, t->apron_ibo);
            glVertexAttribPointer(ATTR_POS, 4, GL_SHORT, GL_FALSE, MAP_VERTEX_STRIDE, (const void *)0);
            glVertexAttribPointer(ATTR_COLOR, 4, GL_UNSIGNED_BYTE, GL_TRUE, MAP_VERTEX_STRIDE, (const void *)8);
            glDrawElements(GL_TRIANGLES, t->apron_icount, GL_UNSIGNED_SHORT, 0);
            rc->draws++;
            rc->tris += (uint32_t)t->apron_icount / 3u;
            t->apron_drawn = 1;
        }
    }

    glDisableVertexAttribArray(ATTR_POS);
    glDisableVertexAttribArray(ATTR_COLOR);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
    glDisable(GL_DEPTH_TEST);
}

void terrain_draw_mesh(const TerrainGL *t, const PropsMesh *m, const Mat4 *vp, const float cam[3],
                       const float pos[3], float yaw_deg, RenderCounters *rc)
{
    if (!t->ready || !m->ready) return;
    const float scale = 1.0f / PROPS_MESH_UNITS;
    /* Facing: the mesh faces -Z; rotate so it faces the camera's yaw. */
    Mat4 model = mat4_translate_scale(pos[0] - cam[0], pos[1] - cam[1], pos[2] - cam[2], scale);
    const Mat4 rot = mat4_rotate_y(-yaw_deg);
    model = mat4_mul(&model, &rot);
    const Mat4 mvp = mat4_mul(vp, &model);

    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LESS);
    glEnable(GL_CULL_FACE);
    glCullFace(GL_BACK);
    glFrontFace(GL_CCW);
    glUseProgram(t->prog);
    glUniformMatrix4fv(t->u_mvp, 1, GL_FALSE, mvp.m);
    /* Fog distance in model units (rotation ignored: the mesh is ~2 m tall). */
    glUniform3f(t->u_cam, (cam[0] - pos[0]) * PROPS_MESH_UNITS, (cam[1] - pos[1]) * PROPS_MESH_UNITS,
                (cam[2] - pos[2]) * PROPS_MESH_UNITS);
    glUniform4f(t->u_fog, g_fog.start, 1.0f / (g_fog.end - g_fog.start), scale, 0.0f);
    glBindBuffer(GL_ARRAY_BUFFER, m->vbo);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, m->ibo);
    glEnableVertexAttribArray(ATTR_POS);
    glEnableVertexAttribArray(ATTR_COLOR);
    glVertexAttribPointer(ATTR_POS, 4, GL_SHORT, GL_FALSE, MAP_VERTEX_STRIDE, (const void *)0);
    glVertexAttribPointer(ATTR_COLOR, 4, GL_UNSIGNED_BYTE, GL_TRUE, MAP_VERTEX_STRIDE, (const void *)8);
    glDrawElements(GL_TRIANGLES, m->icount, GL_UNSIGNED_SHORT, 0);
    glDisableVertexAttribArray(ATTR_POS);
    glDisableVertexAttribArray(ATTR_COLOR);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
    glDisable(GL_CULL_FACE);
    glDisable(GL_DEPTH_TEST);
    rc->draws++;
    rc->tris += (uint32_t)m->icount / 3u;
}
