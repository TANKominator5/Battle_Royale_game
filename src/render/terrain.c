/* Survive Royale - terrain renderer (see terrain.h). */
#include "render/terrain.h"

#include <math.h>
#include <stdint.h>
#include <string.h>

#include "config.h"
#include "core/mat4.h"
#include "platform/clock.h"
#include "platform/log.h"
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
    world_geometry_release(w);                 /* mapped pages leave the process */

    t->upload_ms = ns_to_ms(clock_now_ns() - t0);
    t->ready = gl_check_errors("terrain_gl_init") == 0;
    LOGI("terrain: uploaded %u bytes (VB+IB) in %.1f ms, asset released", t->upload_bytes, t->upload_ms);
    return t->ready;
}

void terrain_gl_lost(TerrainGL *t) { memset(t, 0, sizeof *t); }

typedef struct Pick { float dist; float center_dist; uint16_t chunk; } Pick;

void terrain_render(TerrainGL *t, const World *w, const TerrainView *v, int32_t width, int32_t height,
                    GLuint tex, RenderCounters *rc)
{
    const float fog_r = 0xB8 / 255.0f, fog_g = 0xC2 / 255.0f, fog_b = 0xC4 / 255.0f;
    glViewport(0, 0, width, height);
    glClearColor(fog_r, fog_g, fog_b, 1.0f);
    glClearDepthf(1.0f);
    glClearStencil(0);
    glDepthMask(GL_TRUE);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);
    memset(&t->last, 0, sizeof t->last);
    if (!t->ready) return;

    /* Nearest chunks within the view distance (insertion sort, <= 256). */
    Pick picks[CHUNKS];
    int n = 0;
    for (int c = 0; c < (int)CHUNKS; ++c) {
        const float cx = ((float)(c % MAP_CHUNK_COUNT) + 0.5f) * MAP_CHUNK_M;
        const float cz = ((float)(c / MAP_CHUNK_COUNT) + 0.5f) * MAP_CHUNK_M;
        const float dx = cx - v->cam[0], dz = cz - v->cam[2];
        const float dc = sqrtf(dx * dx + dz * dz);
        float d = dc - MAP_CHUNK_M * 0.7071f;     /* nearest corner-ish: inclusion + sort */
        if (d < 0.0f) d = 0.0f;
        if (d > v->view_dist) continue;
        int k = n++;
        while (k > 0 && picks[k - 1].dist > d) { picks[k] = picks[k - 1]; --k; }
        picks[k].dist = d;
        picks[k].center_dist = dc;
        picks[k].chunk = (uint16_t)c;
    }
    if (n > v->max_draws) n = v->max_draws;

    const Mat4 proj = mat4_perspective(v->fov_deg, (float)width / (float)height, NEAR_PLANE_M, FAR_PLANE_M);
    const Mat4 view = mat4_view_yaw_pitch(v->yaw_deg, v->pitch_deg, NULL);
    const Mat4 vp = mat4_mul(&proj, &view);
    const float scale = 1.0f / MAP_POS_UNITS;

    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LESS);
    glDisable(GL_CULL_FACE);                   /* skirts are seen from both sides */
    glUseProgram(t->prog);
    glUniform1f(t->u_uv, 1.0f / (8.0f * MAP_POS_UNITS));
    glUniform3f(t->u_fogcol, fog_r, fog_g, fog_b);
    glUniform4f(t->u_fog, FOG_START_M, 1.0f / (FOG_END_M - FOG_START_M), scale, 0.0f);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, tex);
    glBindBuffer(GL_ARRAY_BUFFER, t->vbo);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, t->ibo);
    glEnableVertexAttribArray(ATTR_POS);
    glEnableVertexAttribArray(ATTR_COLOR);

    for (int i = 0; i < n; ++i) {                /* near to far: early-Z friendly */
        const int c = picks[i].chunk;
        const int lod = picks[i].center_dist < v->lod0_dist ? 0 : 1;   /* LOD by chunk centre */
        const ChunkLod *l = &w->chunks[c].lod[lod];
        const float ox = (float)(c % MAP_CHUNK_COUNT) * MAP_CHUNK_M, oz = (float)(c / MAP_CHUNK_COUNT) * MAP_CHUNK_M;
        const Mat4 m = mat4_translate_scale(ox - v->cam[0], -v->cam[1], oz - v->cam[2], scale);
        const Mat4 mvp = mat4_mul(&vp, &m);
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

    glDisableVertexAttribArray(ATTR_POS);
    glDisableVertexAttribArray(ATTR_COLOR);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
    glDisable(GL_DEPTH_TEST);                  /* the UI batch expects depth off */
}
