/* Survive Royale - baked props meshes (see props_mesh.h). */
#include "render/props_mesh.h"

#include <string.h>

#include "platform/log.h"
#include "propsfile.h"
#include "render/gl_util.h"
#include "world/map.h"

int props_mesh_load(PropsMesh *m, AAssetManager *am, uint32_t section_id)
{
    memset(m, 0, sizeof *m);
    AAsset *a = AAssetManager_open(am, "props.bin", AASSET_MODE_BUFFER);
    if (!a) { LOGE("props mesh: props.bin not found"); return 0; }
    const uint8_t *d = (const uint8_t *)AAsset_getBuffer(a);
    const uint32_t len = (uint32_t)AAsset_getLength(a);
    const char *err = container_validate(d, len, PROPSFILE_MAGIC, PROPSFILE_VERSION);
    uint32_t off = 0, size = 0, count = 0, stride = 0;
    if (!err && !container_find_section(d, section_id, &off, &size, &count, &stride)) err = "mesh section missing";
    if (!err && (size < 8 || stride != MAP_VERTEX_STRIDE)) err = "mesh section malformed";
    uint32_t nv = 0, ni = 0;
    if (!err) {
        nv = le_rd32(d + off);
        ni = le_rd32(d + off + 4);
        if (nv == 0 || nv > 65535u || ni == 0 || ni % 3u || nv != count ||
            8u + nv * MAP_VERTEX_STRIDE + ni * 2u > size) err = "mesh counts out of range";
    }
    if (!err) {   /* every index must address a vertex */
        const uint8_t *ib = d + off + 8u + nv * MAP_VERTEX_STRIDE;
        for (uint32_t i = 0; i < ni && !err; ++i) if (le_rd16(ib + i * 2u) >= nv) err = "mesh index out of range";
    }
    if (err) {
        LOGE("props mesh %u: %s", section_id, err);
        AAsset_close(a);
        return 0;
    }
    glGenBuffers(1, &m->vbo);
    glGenBuffers(1, &m->ibo);
    glBindBuffer(GL_ARRAY_BUFFER, m->vbo);
    glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)(nv * MAP_VERTEX_STRIDE), d + off + 8u, GL_STATIC_DRAW);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, m->ibo);
    glBufferData(GL_ELEMENT_ARRAY_BUFFER, (GLsizeiptr)(ni * 2u), d + off + 8u + nv * MAP_VERTEX_STRIDE, GL_STATIC_DRAW);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
    AAsset_close(a);
    m->icount = (GLsizei)ni;
    m->vcount = nv;
    m->ready = gl_check_errors("props_mesh_load") == 0;
    LOGI("props mesh %u: %u vertices, %u triangles", section_id, nv, ni / 3u);
    return m->ready;
}

void props_mesh_lost(PropsMesh *m) { memset(m, 0, sizeof *m); }
