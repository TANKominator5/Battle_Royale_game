/* Survive Royale - GL capability query/log (see gl_info.h). */
#include "platform/gl_info.h"

#include <EGL/egl.h>
#include <string.h>

#include "platform/log.h"

/* Whole-word match inside a space-separated extension list. */
static int has_ext(const char *list, const char *name)
{
    if (!list || !name) return 0;
    const size_t n = strlen(name);
    const char *p = list;
    while ((p = strstr(p, name)) != NULL) {
        const int start_ok = (p == list) || (p[-1] == ' ');
        const int end_ok = (p[n] == '\0') || (p[n] == ' ');
        if (start_ok && end_ok) return 1;
        p += n;
    }
    return 0;
}

void gl_caps_query(GlCaps *c)
{
    memset(c, 0, sizeof *c);
    const char *ext = (const char *)glGetString(GL_EXTENSIONS);
    c->ext_etc1           = has_ext(ext, "GL_OES_compressed_ETC1_RGB8_texture");
    c->ext_depth24        = has_ext(ext, "GL_OES_depth24");
    c->ext_discard        = has_ext(ext, "GL_EXT_discard_framebuffer");
    c->ext_vao            = has_ext(ext, "GL_OES_vertex_array_object");
    c->ext_npot           = has_ext(ext, "GL_OES_texture_npot");
    c->ext_uint_index     = has_ext(ext, "GL_OES_element_index_uint");
    c->ext_program_binary = has_ext(ext, "GL_OES_get_program_binary");

    GLint range[2] = { 0, 0 }, precision = 0;
    glGetShaderPrecisionFormat(GL_FRAGMENT_SHADER, GL_HIGH_FLOAT, range, &precision);
    c->frag_highp = precision > 0;
    glGetShaderPrecisionFormat(GL_FRAGMENT_SHADER, GL_MEDIUM_FLOAT, range, &precision);
    c->frag_mediump_bits = precision;

    glGetIntegerv(GL_MAX_TEXTURE_SIZE, &c->max_texture_size);
    glGetIntegerv(GL_MAX_VERTEX_ATTRIBS, &c->max_vertex_attribs);
    glGetIntegerv(GL_MAX_VERTEX_UNIFORM_VECTORS, &c->max_vertex_uniforms);
    glGetIntegerv(GL_MAX_FRAGMENT_UNIFORM_VECTORS, &c->max_fragment_uniforms);
    glGetIntegerv(GL_MAX_VARYING_VECTORS, &c->max_varyings);
    glGetIntegerv(GL_MAX_TEXTURE_IMAGE_UNITS, &c->max_texture_units);
    glGetIntegerv(GL_MAX_VERTEX_TEXTURE_IMAGE_UNITS, &c->max_vertex_texture_units);
    glGetIntegerv(GL_MAX_COMBINED_TEXTURE_IMAGE_UNITS, &c->max_combined_texture_units);
    glGetIntegerv(GL_MAX_RENDERBUFFER_SIZE, &c->max_renderbuffer_size);
    glGetIntegerv(GL_MAX_VIEWPORT_DIMS, c->max_viewport);
    glGetIntegerv(GL_DEPTH_BITS, &c->depth_bits);
    glGetIntegerv(GL_STENCIL_BITS, &c->stencil_bits);

    if (c->ext_discard)
        c->discard_framebuffer =
            (PFNGLDISCARDFRAMEBUFFEREXTPROC)eglGetProcAddress("glDiscardFramebufferEXT");
}

static void log_precision(const char *stage, GLenum shader)
{
    static const GLenum types[6] = { GL_LOW_FLOAT, GL_MEDIUM_FLOAT, GL_HIGH_FLOAT,
                                     GL_LOW_INT, GL_MEDIUM_INT, GL_HIGH_INT };
    static const char *const names[6] = { "lowp float", "mediump float", "highp float",
                                          "lowp int", "mediump int", "highp int" };
    for (int i = 0; i < 6; ++i) {
        GLint range[2] = { 0, 0 }, precision = 0;
        glGetShaderPrecisionFormat(shader, types[i], range, &precision);
        LOGI("precision %s %-13s range [-2^%d, 2^%d] precision 2^-%d",
             stage, names[i], range[0], range[1], precision);
    }
}

void gl_caps_log(const GlCaps *c)
{
    LOGI("GL_VENDOR   = %s", (const char *)glGetString(GL_VENDOR));
    LOGI("GL_RENDERER = %s", (const char *)glGetString(GL_RENDERER));
    LOGI("GL_VERSION  = %s", (const char *)glGetString(GL_VERSION));
    LOGI("GLSL        = %s", (const char *)glGetString(GL_SHADING_LANGUAGE_VERSION));
    log_long("GL_EXTENSIONS:", (const char *)glGetString(GL_EXTENSIONS));
    log_precision("vertex", GL_VERTEX_SHADER);
    log_precision("fragment", GL_FRAGMENT_SHADER);
    LOGI("limits: tex %d, vattribs %d, vuniforms %d, funiforms %d, varyings %d, "
         "tex units %d (vertex %d, combined %d), renderbuffer %d, viewport %dx%d",
         c->max_texture_size, c->max_vertex_attribs, c->max_vertex_uniforms,
         c->max_fragment_uniforms, c->max_varyings, c->max_texture_units,
         c->max_vertex_texture_units, c->max_combined_texture_units,
         c->max_renderbuffer_size, c->max_viewport[0], c->max_viewport[1]);
    LOGI("framebuffer: depth %d bits, stencil %d bits", c->depth_bits, c->stencil_bits);
    LOGI("caps: etc1=%d depth24=%d discard=%d(fn %s) vao=%d npot=%d uint_index=%d "
         "program_binary=%d frag_highp=%d frag_mediump_bits=%d",
         c->ext_etc1, c->ext_depth24, c->ext_discard, c->discard_framebuffer ? "ok" : "none",
         c->ext_vao, c->ext_npot, c->ext_uint_index, c->ext_program_binary,
         c->frag_highp, c->frag_mediump_bits);
}
