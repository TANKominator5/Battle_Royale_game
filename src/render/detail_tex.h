/*
 * Survive Royale - terrain detail texture from the baked props.bin
 * (PLAN.md 4.6, T0): ETC1 when GL_OES_compressed_ETC1_RGB8_texture is
 * present, else the RGB565 fallback (also forced by debug.sr.tex 565).
 * Every mip level is baked; nothing is generated or compressed at runtime.
 * Filtering: LINEAR_MIPMAP_NEAREST (bilinear + mips), REPEAT.
 */
#ifndef SR_DETAIL_TEX_H
#define SR_DETAIL_TEX_H

#include <GLES2/gl2.h>
#include <android/asset_manager.h>

#include "platform/gl_info.h"

typedef struct DetailTex {
    GLuint   tex;
    int      etc1;               /* 1 = ETC1 path, 0 = RGB565 */
    uint32_t bytes;              /* uploaded texture bytes (all levels) */
    float    load_ms;
    char     error[80];
} DetailTex;

/* Returns 1 on success. On failure tex = 0 and error says why. */
int  detail_tex_load(DetailTex *d, AAssetManager *am, const GlCaps *caps, int force_565);
void detail_tex_lost(DetailTex *d);
void detail_tex_free(DetailTex *d);   /* needs a current context */

#endif /* SR_DETAIL_TEX_H */
