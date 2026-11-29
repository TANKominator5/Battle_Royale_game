/* Survive Royale - GL helpers (see gl_util.h). */
#include "render/gl_util.h"

#include "platform/log.h"

static GLuint compile(const char *name, GLenum type, const char *src)
{
    const GLuint sh = glCreateShader(type);
    glShaderSource(sh, 1, &src, NULL);
    glCompileShader(sh);
    GLint ok = 0;
    glGetShaderiv(sh, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[512];
        GLsizei n = 0;
        glGetShaderInfoLog(sh, (GLsizei)sizeof log, &n, log);
        LOGE("%s: %s shader compile failed: %.*s", name,
             type == GL_VERTEX_SHADER ? "vertex" : "fragment", (int)n, log);
        glDeleteShader(sh);
        return 0;
    }
    return sh;
}

GLuint gl_build_program(const char *name, const char *vs_src, const char *fs_src)
{
    const GLuint vs = compile(name, GL_VERTEX_SHADER, vs_src);
    const GLuint fs = compile(name, GL_FRAGMENT_SHADER, fs_src);
    if (!vs || !fs) {
        if (vs) glDeleteShader(vs);
        if (fs) glDeleteShader(fs);
        return 0;
    }
    const GLuint prog = glCreateProgram();
    glAttachShader(prog, vs);
    glAttachShader(prog, fs);
    glBindAttribLocation(prog, ATTR_POS, "a_pos");
    glBindAttribLocation(prog, ATTR_UV, "a_uv");
    glBindAttribLocation(prog, ATTR_COLOR, "a_col");
    glLinkProgram(prog);
    glDeleteShader(vs);   /* flagged; freed with the program */
    glDeleteShader(fs);

    GLint ok = 0;
    glGetProgramiv(prog, GL_LINK_STATUS, &ok);
    if (!ok) {
        char log[512];
        GLsizei n = 0;
        glGetProgramInfoLog(prog, (GLsizei)sizeof log, &n, log);
        LOGE("%s: program link failed: %.*s", name, (int)n, log);
        glDeleteProgram(prog);
        return 0;
    }
    LOGI("program '%s' built (id %u)", name, prog);
    return prog;
}

int gl_check_errors(const char *where)
{
    int count = 0;
    GLenum err;
    while ((err = glGetError()) != GL_NO_ERROR && count < 16) {
        if (count < 4) LOGE("GL error 0x%04x at %s", err, where);
        ++count;
    }
    return count;
}
