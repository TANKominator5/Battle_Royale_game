/*
 * Survive Royale - GLSL ES 1.00 sources. Program budget: 4 (PLAN.md 4.1).
 *   P3 UI (M2): HUD, menus, text, debug overlay.
 * Precision: Mali-400 fragment shaders have no highp (M1), so fragment
 * code is mediump/lowp only. Vertex shaders are fp32.
 */
#ifndef SR_SHADERS_H
#define SR_SHADERS_H

/* P3 UI. a_pos: int16 canvas coordinates in quarter units (GL_SHORT, not
 * normalized); u_xform maps them to NDC: ndc = a_pos * u_xform.xy + u_xform.zw.
 * Canvas origin is top-left, y down. */
static const char k_ui_vs[] =
    "attribute vec2 a_pos;\n"
    "attribute vec2 a_uv;\n"
    "attribute vec4 a_col;\n"
    "uniform vec4 u_xform;\n"
    "varying mediump vec2 v_uv;\n"
    "varying lowp vec4 v_col;\n"
    "void main() {\n"
    "    gl_Position = vec4(a_pos * u_xform.xy + u_xform.zw, 0.0, 1.0);\n"
    "    v_uv = a_uv;\n"
    "    v_col = a_col;\n"
    "}\n";

static const char k_ui_fs[] =
    "precision mediump float;\n"
    "uniform sampler2D u_tex;\n"
    "varying mediump vec2 v_uv;\n"
    "varying lowp vec4 v_col;\n"
    "void main() {\n"
    "    gl_FragColor = texture2D(u_tex, v_uv) * v_col;\n"
    "}\n";

#endif /* SR_SHADERS_H */
