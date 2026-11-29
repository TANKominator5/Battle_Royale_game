/*
 * Survive Royale - GL capabilities, queried once per context. Code paths are
 * chosen from these flags (ETC1 vs RGB565, discard, precision), never assumed.
 */
#ifndef SR_GL_INFO_H
#define SR_GL_INFO_H

#include <GLES2/gl2.h>
#include <GLES2/gl2ext.h>

typedef struct GlCaps {
    int ext_etc1;               /* GL_OES_compressed_ETC1_RGB8_texture */
    int ext_depth24;            /* GL_OES_depth24 */
    int ext_discard;            /* GL_EXT_discard_framebuffer */
    int ext_vao;                /* GL_OES_vertex_array_object (not relied on) */
    int ext_npot;               /* GL_OES_texture_npot (still use POT) */
    int ext_uint_index;         /* GL_OES_element_index_uint (expected absent) */
    int ext_program_binary;     /* GL_OES_get_program_binary */
    int frag_highp;             /* fragment highp float available */
    int frag_mediump_bits;      /* mantissa bits of fragment mediump float */
    GLint max_texture_size;
    GLint max_vertex_attribs;
    GLint max_vertex_uniforms;  /* vec4s */
    GLint max_fragment_uniforms;/* vec4s */
    GLint max_varyings;         /* vec4s */
    GLint max_texture_units;    /* fragment */
    GLint max_vertex_texture_units;
    GLint max_combined_texture_units;
    GLint max_renderbuffer_size;
    GLint max_viewport[2];
    GLint depth_bits, stencil_bits;
    PFNGLDISCARDFRAMEBUFFEREXTPROC discard_framebuffer; /* NULL if absent */
} GlCaps;

/* Requires a current context. */
void gl_caps_query(GlCaps *c);
void gl_caps_log(const GlCaps *c);

#endif /* SR_GL_INFO_H */
