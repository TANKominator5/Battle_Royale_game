/*
 * Survive Royale - 2D quad batcher (UI, HUD, text, debug overlay).
 *
 * Quads are written to a CPU array, then uploaded with glBufferSubData into
 * one of DYN_RING dynamic VBOs (rotated per frame, so the CPU never
 * overwrites a buffer the GPU may still read) and drawn with one
 * glDrawElements over a static quad index buffer. One flush = one draw call.
 *
 * Coordinates are in "canvas" units with the origin top-left, y down. The
 * canvas is chosen per batch: reference units (854x480) for HUD layout, or
 * render pixels for pixel-exact debug text. Positions are stored as int16
 * quarter units, so the canvas may be up to 8191 units wide.
 */
#ifndef SR_BATCH_H
#define SR_BATCH_H

#include <GLES2/gl2.h>
#include <stdint.h>

#include "config.h"
#include "render/gl_util.h"
#include "uifile.h"

typedef struct UiVertex {          /* 12 bytes */
    int16_t  x, y;                 /* canvas units * 4 */
    uint16_t u, v;                 /* normalized texcoords */
    uint8_t  r, g, b, a;
} UiVertex;

typedef struct Batch {
    /* GL objects (valid while gl_ready) */
    GLuint   vbo[DYN_RING];
    GLuint   ibo;
    GLuint   prog;
    GLint    loc_xform;
    GLuint   tex;
    int      gl_ready;

    /* frame state */
    int      ring;                 /* VBO used this frame */
    uint32_t ring_used;            /* bytes already uploaded to it this frame */
    float    canvas_w, canvas_h;
    uint32_t quads;
    uint32_t dropped;              /* quads dropped (buffer full) since init */
    uint16_t white_u, white_v;     /* normalized texcoord of the white texel */
    float    tex_w, tex_h;
    /* HUD font (M18, from ui.bin): per glyph x, y, w, h, xoff, yoff, advance (atlas px). */
    int      hud_ready;
    int16_t  hud[UI_GLYPH_COUNT][7];
    int16_t  icon[UI_ICON_COUNT][4];   /* weapon silhouettes: atlas x, y, w, h */
    int      nnames;                   /* v6: place names for the full map */
    float    name_xz[UI_MAX_NAMES][2];
    char     name[UI_MAX_NAMES][UI_NAME_LEN];

    UiVertex verts[BATCH_MAX_QUADS * 4];
} Batch;

/* GL lifetime: create after a context exists; lost = context lost (handles invalid). */
int  batch_gl_init(Batch *b, GLuint prog, GLuint tex, int tex_w, int tex_h, float white_u, float white_v);
void batch_gl_lost(Batch *b);
void batch_gl_shutdown(Batch *b);

void batch_frame_begin(Batch *b);
void batch_set_canvas(Batch *b, float w, float h);   /* flushes pending quads if it changes */

/* rgba = 0xRRGGBBAA */
void batch_rect(Batch *b, float x, float y, float w, float h, uint32_t rgba);
/* Any convex quad, untextured, one colour per corner (gradients). Corners in
 * the order top-left, top-right, bottom-left, bottom-right (as push_quad). */
void batch_quad4(Batch *b, const float x[4], const float y[4], const uint32_t rgba[4]);
void batch_textured(Batch *b, float x, float y, float w, float h,
                    float tx0, float ty0, float tx1, float ty1, uint32_t rgba);
/* Anti-aliased disc or ring (SHAPE_DISC / SHAPE_RING) centred at (cx, cy). */
void batch_shape(Batch *b, int shape, float cx, float cy, float radius, uint32_t rgba);
/* 1-unit-thick rectangle outline drawn with four quads. */
void batch_outline(Batch *b, float x, float y, float w, float h, float t, uint32_t rgba);
/* Built-in font; `scale` = canvas units per font pixel. Returns the end x. */
float batch_text(Batch *b, float x, float y, float scale, uint32_t rgba, const char *text);
float batch_text_width(float scale, const char *text);
/* HUD font (M18): y = top of a capital, cap = capital height in canvas units.
 * Falls back to the built-in font if ui.bin is missing. Returns the end x. */
float batch_hud_text(Batch *b, float x, float y, float cap, uint32_t rgba, const char *text);
float batch_hud_text_width(const Batch *b, float cap, const char *text);
/* Weapon silhouette i (0..UI_ICON_COUNT-1) fitted into the box, centred. */
void  batch_icon(Batch *b, int i, float x, float y, float w, float h, uint32_t rgba);
/* Flushes, draws one quad with another texture (texel rect u0..u1 x v0..v1 of a
 * tw x th texture; u0 > u1 mirrors), flushes again and restores the UI texture.
 * Costs two draw calls (M22c baked iron sights). */
void  batch_image(Batch *b, RenderCounters *rc, GLuint tex, int tw, int th, float x, float y, float w, float h,
                  float u0, float v0, float u1, float v1, uint32_t rgba);
/* Uses a new texture (e.g. the ui.bin atlas) from now on. */
void  batch_set_texture(Batch *b, GLuint tex, int tex_w, int tex_h, float white_u, float white_v);

void batch_flush(Batch *b, RenderCounters *rc);

#endif /* SR_BATCH_H */
