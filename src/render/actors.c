/* Survive Royale - soldier renderer (see actors.h). */
#include "render/actors.h"

#include <math.h>
#include <string.h>

#include "actorsfile.h"
#include "config.h"
#include "render/fog.h"
#include "platform/log.h"
#include "render/shaders.h"
#include "world/map.h"

static const uint32_t k_lod_sec[3] = { ACTSEC_SOLDIER_L0, ACTSEC_SOLDIER_L1, ACTSEC_SOLDIER_L2 };

static const char *load_mesh(ActorLod *l, const uint8_t *d, uint32_t sec, int *tris)
{
    uint32_t off = 0, size = 0, count = 0, stride = 0;
    if (!container_find_section(d, sec, &off, &size, &count, &stride)) return "mesh section missing";
    if (size < 8 || stride != MAP_VERTEX_STRIDE) return "mesh section malformed";
    const uint32_t nv = le_rd32(d + off), ni = le_rd32(d + off + 4);
    if (nv == 0 || nv > 65535u || ni == 0 || ni % 3u || nv != count || 8u + nv * MAP_VERTEX_STRIDE + ni * 2u > size)
        return "mesh counts out of range";
    const uint8_t *vb = d + off + 8u, *ib = vb + nv * MAP_VERTEX_STRIDE;
    for (uint32_t i = 0; i < nv; ++i)
        if (le_rd16(vb + i * MAP_VERTEX_STRIDE + 6u) >= ACT_PART_COUNT) return "vertex part id out of range";
    for (uint32_t i = 0; i < ni; ++i)
        if (le_rd16(ib + i * 2u) >= nv) return "mesh index out of range";
    glGenBuffers(1, &l->vbo);
    glGenBuffers(1, &l->ibo);
    glBindBuffer(GL_ARRAY_BUFFER, l->vbo);
    glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)(nv * MAP_VERTEX_STRIDE), vb, GL_STATIC_DRAW);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, l->ibo);
    glBufferData(GL_ELEMENT_ARRAY_BUFFER, (GLsizeiptr)(ni * 2u), ib, GL_STATIC_DRAW);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
    l->icount = (GLsizei)ni;
    *tris = (int)(ni / 3u);
    return NULL;
}

int actors_gl_init(ActorsGL *a, AAssetManager *am)
{
    const AnimSkeleton keep = a->skel;
    memset(a, 0, sizeof *a);
    a->skel = keep;
    AAsset *as = AAssetManager_open(am, "actors.bin", AASSET_MODE_BUFFER);
    if (!as) { LOGE("actors: actors.bin not found"); return 0; }
    const uint8_t *d = (const uint8_t *)AAsset_getBuffer(as);
    const uint32_t len = (uint32_t)AAsset_getLength(as);
    const char *err = container_validate(d, len, ACTORSFILE_MAGIC, ACTORSFILE_VERSION);
    uint32_t off = 0, size = 0, count = 0, stride = 0;
    if (!err && !container_find_section(d, ACTSEC_SKELETON, &off, &size, &count, &stride)) err = "skeleton missing";
    if (!err && (count != ACT_PART_COUNT || stride != ACT_BONE_SIZE || size < ACT_PART_COUNT * ACT_BONE_SIZE))
        err = "skeleton malformed";
    if (!err)
        for (int p = 0; p < ACT_PART_COUNT; ++p) {
            const uint8_t *e = d + off + p * ACT_BONE_SIZE;
            const uint8_t parent = e[ABN_PARENT];
            if (parent != 0xFF && parent >= p) { err = "skeleton parent order"; break; }
            a->skel.pivot[p][0] = (float)(int16_t)le_rd16(e + ABN_PIVOT_X);
            a->skel.pivot[p][1] = (float)(int16_t)le_rd16(e + ABN_PIVOT_Y);
            a->skel.pivot[p][2] = (float)(int16_t)le_rd16(e + ABN_PIVOT_Z);
            a->skel.parent[p] = parent;
        }
    for (int l = 0; l < 3 && !err; ++l) err = load_mesh(&a->lod[l], d, k_lod_sec[l], &a->lod_tris[l]);
    if (!err) err = load_mesh(&a->heli, d, ACTSEC_HELI, &a->heli_tris);
    if (!err) err = load_mesh(&a->chute, d, ACTSEC_CHUTE, &a->chute_tris);
    AAsset_close(as);
    if (err) {
        LOGE("actors: %s", err);
        actors_gl_shutdown(a);
        return 0;
    }
    a->skel.ready = 1;
    a->prog = gl_build_program("char", k_char_vs, k_char_fs);
    if (!a->prog) { actors_gl_shutdown(a); return 0; }
    a->u_mvp = glGetUniformLocation(a->prog, "u_mvp");
    a->u_bone = glGetUniformLocation(a->prog, "u_bone");
    a->u_tint = glGetUniformLocation(a->prog, "u_tint");
    a->u_fog_amt = glGetUniformLocation(a->prog, "u_fog_amt");
    a->u_cloth = glGetUniformLocation(a->prog, "u_cloth");
    a->u_fog_col = glGetUniformLocation(a->prog, "u_fog_col");
    a->ready = gl_check_errors("actors_gl_init") == 0;
    LOGI("actors: soldier %d / %d / %d tris, %d parts", a->lod_tris[0], a->lod_tris[1], a->lod_tris[2], ACT_PART_COUNT);
    return a->ready;
}

void actors_gl_lost(ActorsGL *a)
{
    const AnimSkeleton keep = a->skel;
    memset(a, 0, sizeof *a);
    a->skel = keep;
}

void actors_gl_shutdown(ActorsGL *a)
{
    for (int l = 0; l < 3; ++l) {
        if (a->lod[l].vbo) glDeleteBuffers(1, &a->lod[l].vbo);
        if (a->lod[l].ibo) glDeleteBuffers(1, &a->lod[l].ibo);
    }
    if (a->heli.vbo) glDeleteBuffers(1, &a->heli.vbo);
    if (a->chute.vbo) glDeleteBuffers(1, &a->chute.vbo);
    if (a->chute.ibo) glDeleteBuffers(1, &a->chute.ibo);
    if (a->heli.ibo) glDeleteBuffers(1, &a->heli.ibo);
    if (a->prog) glDeleteProgram(a->prog);
    actors_gl_lost(a);
}

int actors_render(ActorsGL *a, const ActorDraw *list, int n, const Mat4 *vp, const float cam[3], int tri_budget, GLuint detail, RenderCounters *rc)
{
    if (!a->ready || n <= 0) return 0;
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LESS);
    glEnable(GL_CULL_FACE);
    glCullFace(GL_BACK);
    glFrontFace(GL_CCW);
    glUseProgram(a->prog);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, detail);
    glUniform1f(a->u_cloth, detail ? CLOTH_PATTERN : 0.0f);
    glUniform3f(a->u_fog_col, SKY_FOG_R / 255.0f, SKY_FOG_G / 255.0f, SKY_FOG_B / 255.0f);
    glEnableVertexAttribArray(ATTR_POS);
    glEnableVertexAttribArray(ATTR_COLOR);
    int bound = -1, tris = 0;
    const float scale = 1.0f / ACTORS_MESH_UNITS;
    /* Pass 1: visibility and the level by distance; the governor then lowers far soldiers first. */
    static int8_t lvl[ACTORS_MAX_DRAW];
    static float dst[ACTORS_MAX_DRAW];
    if (n > ACTORS_MAX_DRAW) n = ACTORS_MAX_DRAW;
    int want = 0;
    for (int i = 0; i < n; ++i) {
        const ActorDraw *s = &list[i];
        const float rx = s->pos[0] - cam[0], ry = s->pos[1] + 0.9f - cam[1], rz = s->pos[2] - cam[2];
        const float dist = sqrtf(rx * rx + ry * ry + rz * rz);
        lvl[i] = -1;
        dst[i] = dist;
        if (dist > ACTOR_DRAW_DIST_M) continue;
        /* Frustum: bounding sphere (r 1.2 m) against the clip-space side planes. */
        const float *m = vp->m;
        const float cx = m[0] * rx + m[4] * ry + m[8] * rz + m[12];
        const float cy = m[1] * rx + m[5] * ry + m[9] * rz + m[13];
        const float cw = m[3] * rx + m[7] * ry + m[11] * rz + m[15];
        const float rad = s->mesh == ACTOR_HELI ? 7.0f : (s->mesh == ACTOR_CHUTE ? 6.0f : 1.2f);
        const float mr = rad * (fabsf(m[0]) + fabsf(m[5]) + 1.0f);
        if (cw < -1.2f || cx > cw + mr || cx < -cw - mr || cy > cw + mr || cy < -cw - mr) continue;
        lvl[i] = (int8_t)(s->mesh == ACTOR_HELI ? 3 : (s->mesh == ACTOR_CHUTE ? 4 : (dist < ACTOR_LOD0_M ? 0 : (dist < ACTOR_LOD1_M ? 1 : 2))));
        want += lvl[i] == 3 ? a->heli_tris : (lvl[i] == 4 ? a->chute_tris : a->lod_tris[lvl[i]]);
    }
    while (tri_budget > 0 && want > tri_budget) {        /* heavy view: the farthest soldier that can still drop, drops a level */
        int pick = -1;
        for (int i = 0; i < n; ++i)
            if (lvl[i] >= 0 && lvl[i] < 2 && !list[i].keep_detail && list[i].mesh == ACTOR_SOLDIER && (pick < 0 || dst[i] > dst[pick])) pick = i;
        if (pick < 0) break;
        want -= a->lod_tris[lvl[pick]] - a->lod_tris[lvl[pick] + 1];
        ++lvl[pick];
    }
    for (int i = 0; i < n; ++i) {
        const ActorDraw *s = &list[i];
        if (lvl[i] < 0) continue;
        const float rx = s->pos[0] - cam[0], rz = s->pos[2] - cam[2], dist = dst[i];
        const int l = lvl[i];
        const ActorLod *lm = l == 3 ? &a->heli : (l == 4 ? &a->chute : &a->lod[l]);
        const int ltris = l == 3 ? a->heli_tris : (l == 4 ? a->chute_tris : a->lod_tris[l]);
        if (s->two_sided) glDisable(GL_CULL_FACE);
        else glEnable(GL_CULL_FACE);
        if (l != bound) {
            glBindBuffer(GL_ARRAY_BUFFER, lm->vbo);
            glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, lm->ibo);
            glVertexAttribPointer(ATTR_POS, 4, GL_SHORT, GL_FALSE, MAP_VERTEX_STRIDE, (const void *)0);
            glVertexAttribPointer(ATTR_COLOR, 4, GL_UNSIGNED_BYTE, GL_TRUE, MAP_VERTEX_STRIDE, (const void *)8);
            bound = l;
        }
        Mat4 model = mat4_translate_scale(rx, s->pos[1] - cam[1], rz, scale);
        const Mat4 rot = mat4_rotate_y(-s->yaw_deg);
        model = mat4_mul(&model, &rot);
        if (s->pitch_deg != 0.0f) {                         /* M21: body tilt (freefall), about 1 m up */
            const float pa = s->pitch_deg * 0.017453293f, cp = cosf(pa), sn = sinf(pa), py = ACTORS_MESH_UNITS;
            Mat4 tilt = mat4_identity();                      /* T(0,py,0) * Rx(-pitch) * T(0,-py,0): head goes forward */
            tilt.m[5] = cp;  tilt.m[9] = sn;
            tilt.m[6] = -sn; tilt.m[10] = cp;
            tilt.m[13] = py - (cp * py);
            tilt.m[14] = sn * py;
            model = mat4_mul(&model, &tilt);
        }
        const Mat4 mvp = mat4_mul(vp, &model);
        float f = (dist - g_fog.start) / (g_fog.end - g_fog.start);
        f = f < 0.0f ? 0.0f : (f > 1.0f ? 1.0f : f);
        glUniformMatrix4fv(a->u_mvp, 1, GL_FALSE, mvp.m);
        glUniform4fv(a->u_bone, ACT_PART_COUNT * 3, s->bones);
        glUniform4fv(a->u_tint, ACT_PART_COUNT, s->tint);
        glUniform1f(a->u_fog_amt, f * f);
        glDrawElements(GL_TRIANGLES, lm->icount, GL_UNSIGNED_SHORT, 0);
        rc->draws++;
        rc->tris += (uint32_t)ltris;
        tris += ltris;
    }
    glDisableVertexAttribArray(ATTR_POS);
    glDisableVertexAttribArray(ATTR_COLOR);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
    glDisable(GL_CULL_FACE);
    glDisable(GL_DEPTH_TEST);
    return tris;
}

void actors_gear_tint(float tint[ACT_PART_COUNT * 4], int helmet, int vest, int pack)
{
    /* Level 1..3 colours (multiplied into the light-grey baked gear). */
    static const float k_helmet[3][3] = { { 0.53f, 0.59f, 0.37f }, { 0.76f, 0.61f, 0.40f }, { 0.40f, 0.49f, 0.55f } };
    static const float k_vest[3][3]   = { { 0.70f, 0.57f, 0.38f }, { 0.48f, 0.55f, 0.34f }, { 0.38f, 0.45f, 0.50f } };
    static const float k_pack[3][3]   = { { 0.64f, 0.48f, 0.32f }, { 0.52f, 0.58f, 0.37f }, { 0.49f, 0.55f, 0.57f } };
    for (int p = 0; p < ACT_PART_COUNT; ++p) {
        tint[p * 4 + 0] = tint[p * 4 + 1] = tint[p * 4 + 2] = tint[p * 4 + 3] = 1.0f;
    }
    /* Tint alpha retains the solid colour. Aircraft and chute use all ones. */
    tint[4*ACT_CHEST+3] = 0.13f;
    tint[4*ACT_HELMET+3] = 0.55f;
    tint[4*ACT_VEST+3] = tint[4*ACT_PACK+3] = 0.62f;
    for (int p = ACT_UARM_L; p <= ACT_SHIN_R; ++p)
        tint[4*p+3] = p <= ACT_FARM_R ? 0.16f : 0.54f;
    const struct { int part, level; const float (*tab)[3]; } g[3] = {
        { ACT_HELMET, helmet, k_helmet }, { ACT_VEST, vest, k_vest }, { ACT_PACK, pack, k_pack } };
    for (int i = 0; i < 3; ++i) {
        const int lv = g[i].level < 1 ? 1 : (g[i].level > 3 ? 3 : g[i].level);
        for (int c = 0; c < 3; ++c) tint[g[i].part * 4 + c] = g[i].tab[lv - 1][c];
    }
}
