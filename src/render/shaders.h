/*
 * Survive Royale - GLSL ES 1.00 sources. Program budget: 4 (PLAN.md 4.1).
 *   P3 UI (M2): HUD, menus, text, debug overlay.
 * Precision: Mali-400 fragment shaders have no highp (M1), so fragment
 * code is mediump/lowp only. Vertex shaders are fp32.
 */
#ifndef SR_SHADERS_H
#define SR_SHADERS_H

#include "config.h"

#define GLSL_LITERAL_(x) #x
#define GLSL_LITERAL(x) GLSL_LITERAL_(x)
/* Adjust baked light before surface detail and fog. Retain differences
 * between very dark colours in interiors and on equipment. */
#define SCENE_COLOUR_GLSL \
    "vec3 sceneColour(vec3 c) {\n" \
    "    float y = dot(c, vec3(0.299,0.587,0.114));\n" \
    "    vec3 rgb = mix(vec3(y), c, " GLSL_LITERAL(SCENE_SATURATION) ");\n" \
    "    vec3 lit = mix(vec3(" GLSL_LITERAL(SCENE_PIVOT) "), rgb, " GLSL_LITERAL(SCENE_CONTRAST) ");\n" \
    "    return min(max(c * " GLSL_LITERAL(SCENE_SHADOW_FLOOR) ", lit), vec3(1.0));\n" \
    "}\n"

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

/* P0 WORLD (M4 spike form, becomes the terrain/statics shader in M6+).
 * a_pos: int16 model units (GL_SHORT, not normalized); a_col: rgb baked
 * colour + a = detail-texture weight. Fog is computed per vertex (fragment
 * mediump would lose precision at 250 m). u_fog = (start m, 1/(end-start),
 * metres per model unit, unused). u_cam: camera position in model units. */
static const char k_world_vs[] =
    SCENE_COLOUR_GLSL
    "attribute vec4 a_pos;\n"
    "attribute vec4 a_col;\n"
    "uniform mat4 u_mvp;\n"
    "uniform vec3 u_cam;\n"
    "uniform vec4 u_fog;\n"
    "uniform float u_uv_scale;\n"
    "varying mediump vec2 v_uv;\n"
    "varying lowp vec3 v_material;\n"
    "varying lowp vec4 v_col;\n"
    "varying lowp float v_fog;\n"
    "void main() {\n"
    "    gl_Position = u_mvp * vec4(a_pos.xyz, 1.0);\n"
    "    float d = length(a_pos.xyz - u_cam) * u_fog.z;\n"
    "    float f = clamp((d - u_fog.x) * u_fog.y, 0.0, 1.0);\n"
    "    v_fog = f * f;\n"
    "    v_uv = a_pos.xz * u_uv_scale;\n"
    "    float w = a_pos.w;\n"
    /* Grass/dirt use full ground weight. Paving, rocks and plaster
     * share the ground grain at lower baked weights. */
    "    float strength = a_col.a < 1.0 ? " GLSL_LITERAL(SURFACE_GRAIN) " : 1.0;\n"
    "    vec3 channel = vec3(0.,1.,0.);\n"
    "    if (w > 0.) {\n"
    "        v_uv = vec2(mod(w,2.) > .5 ? a_pos.x : a_pos.z, a_pos.y) * u_uv_scale;\n"
    "        strength = " GLSL_LITERAL(SURFACE_GRAIN) ";\n"
    "        if (w > 2.) { channel = vec3(1.,0.,0.); v_uv *= 3.; strength = " GLSL_LITERAL(SURFACE_PATTERN) "; }\n"
    "    } else if (w < 0.) {\n"
    "        float uv = -w - 1.;\n"
    "        v_uv = vec2(mod(uv,128.),floor(uv/128.)) / 128.;\n"
    "        channel = vec3(0.,0.,1.);\n"
    /* Blue atlas: roads and junctions occupy the lower left quadrant. */
    "        strength = (v_uv.x < 0.5 && v_uv.y >= 0.5) ? 1.0 : " GLSL_LITERAL(SURFACE_PATTERN) ";\n"
    "    }\n"
    "    v_material = channel * (a_col.a * strength);\n"
    "    v_col = vec4(sceneColour(a_col.rgb), a_col.a);\n"
    "}\n";

static const char k_world_fs[] =
    "precision mediump float;\n"
    "uniform sampler2D u_tex;\n"
    "uniform lowp vec3 u_fog_col;\n"
    "varying mediump vec2 v_uv;\n"
    "varying lowp vec3 v_material;\n"
    "varying lowp vec4 v_col;\n"
    "varying lowp float v_fog;\n"
    "void main() {\n"
    "    lowp vec3 t = texture2D(u_tex, v_uv).rgb;\n"
    "    lowp vec3 c = v_col.rgb * (1.0 + dot(t * 2.0 - 1.0, v_material));\n"
    "    gl_FragColor = vec4(mix(c, u_fog_col, v_fog), 1.0);\n"
    "}\n";

/* P1 CHAR (M15): the soldier. a_pos.w = part id (0..15); u_bone holds one
 * row-major 3x4 matrix per part (3 vec4, model units: rest pose -> posed),
 * u_tint a colour per part (gear levels; hidden parts get a zero matrix).
 * Joints are blended: a_col.a = second part (high 4 bits) and its weight / 15
 * (low 4 bits), so elbows, knees, shoulders and hips bend smoothly.
 * Lighting is baked in a_col (no live sun). Fog is one value per soldier. */
static const char k_char_vs[] =
    SCENE_COLOUR_GLSL
    "attribute vec4 a_pos;\n"
    "attribute vec4 a_col;\n"
    "uniform mat4 u_mvp;\n"
    "uniform vec4 u_bone[48];\n"
    "uniform float u_cloth;\n"
    "varying mediump vec2 v_fabric;\n"
    "varying lowp float v_pattern;\n"
    "uniform vec4 u_tint[16];\n"
    "uniform float u_fog_amt;\n"
    "varying lowp vec3 v_col;\n"
    "varying lowp float v_fog;\n"
    "void main() {\n"
    "    int i = int(a_pos.w);\n"
    "    vec4 p = vec4(a_pos.xyz, 1.0);\n"
    "    vec3 q = vec3(dot(u_bone[i * 3], p), dot(u_bone[i * 3 + 1], p), dot(u_bone[i * 3 + 2], p));\n"
    "    float b = floor(a_col.a * 255.0 + 0.5);\n"
    "    float o = floor(b / 16.0);\n"
    "    int j = int(o);\n"
    "    vec3 q2 = vec3(dot(u_bone[j * 3], p), dot(u_bone[j * 3 + 1], p), dot(u_bone[j * 3 + 2], p));\n"
    "    q = mix(q, q2, (b - o * 16.0) / 15.0);\n"
    "    gl_Position = u_mvp * vec4(q, 1.0);\n"
    "    v_fog = u_fog_amt;\n"
    "    v_col = sceneColour(a_col.rgb * u_tint[i].rgb);\n"
    /* Rest pose projection in 1024 units/m. Keep a gutter around the cloth. */
    "    v_fabric = clamp(vec2(192.0,181.0) + vec2((p.x + 0.37*p.z)*0.20, abs(abs(p.y-520.0)-520.0)*0.13), vec2(133.0,181.0), vec2(251.0,251.0))/256.0;\n"
    "    v_pattern = (1.0-u_tint[i].a)*u_cloth;\n"
    "}\n";

static const char k_char_fs[] =
    "precision mediump float;\n"
    "uniform sampler2D u_detail;\n"
    "varying mediump vec2 v_fabric;\n"
    "varying lowp float v_pattern;\n"
    "uniform lowp vec3 u_fog_col;\n"
    "varying lowp vec3 v_col;\n"
    "varying lowp float v_fog;\n"
    "void main() {\n"
    "    lowp float dye = (texture2D(u_detail,v_fabric).b - 0.5)*v_pattern;\n"
    "    gl_FragColor = vec4(mix(v_col * (1.0 + dye*vec3(2.4,1.8,1.5)), u_fog_col, v_fog), 1.0);\n"
    "}\n";

/* M4 calibration scene's character shader (dev builds): rigid parts rotated
 * about X at a per-part pivot. u_part[i] = (cos, sin, pivot y, pivot z). */
static const char k_m4_char_vs[] =
    "attribute vec4 a_pos;\n"
    "attribute vec4 a_col;\n"
    "uniform mat4 u_mvp;\n"
    "uniform vec3 u_cam;\n"
    "uniform vec4 u_fog;\n"
    "uniform vec4 u_part[16];\n"
    "uniform vec4 u_tint[16];\n"
    "varying lowp vec3 v_col;\n"
    "varying lowp float v_fog;\n"
    "void main() {\n"
    "    int p = int(a_pos.w);\n"
    "    vec4 r = u_part[p];\n"
    "    vec3 q = a_pos.xyz;\n"
    "    float y = q.y - r.z;\n"
    "    float z = q.z - r.w;\n"
    "    q.y = r.z + y * r.x - z * r.y;\n"
    "    q.z = r.w + y * r.y + z * r.x;\n"
    "    gl_Position = u_mvp * vec4(q, 1.0);\n"
    "    float d = length(q - u_cam) * u_fog.z;\n"
    "    float f = clamp((d - u_fog.x) * u_fog.y, 0.0, 1.0);\n"
    "    v_fog = f * f;\n"
    "    v_col = a_col.rgb * u_tint[p].rgb;\n"
    "}\n";

static const char k_m4_char_fs[] =
    "precision mediump float;\n"
    "uniform lowp vec3 u_fog_col;\n"
    "varying lowp vec3 v_col;\n"
    "varying lowp float v_fog;\n"
    "void main() {\n"
    "    gl_FragColor = vec4(mix(v_col, u_fog_col, v_fog), 1.0);\n"
    "}\n";

/* P2 UNLIT: sky dome (u_sky = 1 pins depth to the far plane: z = w) and
 * effects. a_pos int16 scaled by u_pos_scale. */
static const char k_unlit_vs[] =
    "attribute vec4 a_pos;\n"
    "attribute vec4 a_col;\n"
    "uniform mat4 u_mvp;\n"
    "uniform float u_pos_scale;\n"
    "uniform float u_sky;\n"
    "varying lowp vec4 v_col;\n"
    "void main() {\n"
    "    vec4 p = u_mvp * vec4(a_pos.xyz * u_pos_scale, 1.0);\n"
    "    gl_Position = mix(p, p.xyww, u_sky);\n"
    "    v_col = a_col;\n"
    "}\n";

static const char k_unlit_fs[] =
    "precision mediump float;\n"
    "varying lowp vec4 v_col;\n"
    "void main() {\n"
    "    gl_FragColor = v_col;\n"
    "}\n";

#endif /* SR_SHADERS_H */
