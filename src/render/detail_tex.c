/* Survive Royale - terrain detail texture (see detail_tex.h). */
#include "render/detail_tex.h"

#include <GLES2/gl2ext.h>
#include <stdio.h>
#include <string.h>

#include "platform/clock.h"
#include "platform/log.h"
#include "propsfile.h"
#include "render/gl_util.h"
#include "world/map.h"

int detail_tex_load(DetailTex *d, AAssetManager *am, const GlCaps *caps, int force_565)
{
    memset(d, 0, sizeof *d);
    const int64_t t0 = clock_now_ns();
    AAsset *a = AAssetManager_open(am, "props.bin", AASSET_MODE_BUFFER);
    if (!a) { snprintf(d->error, sizeof d->error, "props.bin not found"); LOGE("%s", d->error); return 0; }
    const uint8_t *data = (const uint8_t *)AAsset_getBuffer(a);
    const uint32_t len = (uint32_t)AAsset_getLength(a);
    const char *err = container_validate(data, len, PROPSFILE_MAGIC, PROPSFILE_VERSION);
    if (err) {
        snprintf(d->error, sizeof d->error, "props.bin: %s", err);
        LOGE("%s", d->error);
        AAsset_close(a);
        return 0;
    }

    d->etc1 = caps->ext_etc1 && !force_565;
    uint32_t off, size, levels, base;
    if (!container_find_section(data, d->etc1 ? PROPSEC_DETAIL_ETC1 : PROPSEC_DETAIL_565, &off, &size, &levels, &base) ||
        base != PROPS_DETAIL_SIZE || levels == 0 || levels > 16) {
        snprintf(d->error, sizeof d->error, "props.bin: detail texture section missing/bad");
        LOGE("%s", d->error);
        AAsset_close(a);
        return 0;
    }
    /* All levels must fit the section exactly. */
    uint32_t need = 0;
    for (uint32_t l = 0, s = base; l < levels; ++l, s = s > 1 ? s / 2 : 1)
        need += d->etc1 ? props_etc1_level_bytes(s) : props_565_level_bytes(s);
    if (need != size) {
        snprintf(d->error, sizeof d->error, "props.bin: level sizes %u != section %u", need, size);
        LOGE("%s", d->error);
        AAsset_close(a);
        return 0;
    }

    glGenTextures(1, &d->tex);
    glBindTexture(GL_TEXTURE_2D, d->tex);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    const uint8_t *p = data + off;
    for (uint32_t l = 0, s = base; l < levels; ++l, s = s > 1 ? s / 2 : 1) {
        if (d->etc1) {
            const uint32_t n = props_etc1_level_bytes(s);
            glCompressedTexImage2D(GL_TEXTURE_2D, (GLint)l, GL_ETC1_RGB8_OES, (GLsizei)s, (GLsizei)s, 0, (GLsizei)n, p);
            p += n;
        } else {
            glTexImage2D(GL_TEXTURE_2D, (GLint)l, GL_RGB, (GLsizei)s, (GLsizei)s, 0, GL_RGB, GL_UNSIGNED_SHORT_5_6_5, p);
            p += props_565_level_bytes(s);
        }
    }
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
    glBindTexture(GL_TEXTURE_2D, 0);
    AAsset_close(a);

    d->bytes = size;
    d->load_ms = ns_to_ms(clock_now_ns() - t0);
    const int errors = gl_check_errors("detail_tex_load");
    LOGI("detail texture: %s, %u levels, %u bytes, %.1f ms%s", d->etc1 ? "ETC1" : "RGB565 (fallback)",
         levels, size, d->load_ms, errors ? " (GL ERRORS)" : "");
    if (errors) { detail_tex_free(d); return 0; }
    return 1;
}

void detail_tex_lost(DetailTex *d) { d->tex = 0; }

void detail_tex_free(DetailTex *d)
{
    if (d->tex) glDeleteTextures(1, &d->tex);
    d->tex = 0;
}
