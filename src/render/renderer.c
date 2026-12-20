/* Survive Royale - renderer GL object lifetime (see renderer.h). */
#include "render/renderer.h"

#include "sightsfile.h"

#include <string.h>

#include "platform/clock.h"
#include "platform/log.h"
#include "propsfile.h"
#include "render/fog.h"
#include "render/shaders.h"

FogParams g_fog = { FOG_START_M, FOG_END_M };   /* set per frame by the app (flight vs ground) */
#include "uifile.h"
#include "ui/font.h"
#include "world/map.h"

static GLuint create_font_texture(void)
{
    static uint8_t pixels[FONT_TEX_W * FONT_TEX_H * 2];   /* static: no heap */
    font_build_atlas(pixels);

    GLuint tex = 0;
    glGenTextures(1, &tex);
    glBindTexture(GL_TEXTURE_2D, tex);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_LUMINANCE_ALPHA, FONT_TEX_W, FONT_TEX_H, 0,
                 GL_LUMINANCE_ALPHA, GL_UNSIGNED_BYTE, pixels);
    /* Nearest: the debug overlay draws at integer pixel scales. HUD text in
     * reference units gets a baked, mipmapped font in M18. */
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glBindTexture(GL_TEXTURE_2D, 0);
    return tex;
}

/* M18: the UI atlas + HUD font baked in ui.bin (no texture generated at runtime).
 * Returns the texture, or 0 if the asset is missing or bad. */
static GLuint load_ui_texture(Batch *b, AAssetManager *am)
{
    AAsset *a = am ? AAssetManager_open(am, "ui.bin", AASSET_MODE_BUFFER) : NULL;
    if (!a) { LOGE("ui: ui.bin not found (built-in font only)"); return 0; }
    const uint8_t *d = (const uint8_t *)AAsset_getBuffer(a);
    const uint32_t len = (uint32_t)AAsset_getLength(a);
    const char *err = container_validate(d, len, UIFILE_MAGIC, UIFILE_VERSION);
    uint32_t ao = 0, as = 0, ac = 0, ast = 0, go = 0, gs = 0, gc = 0, gst = 0;
    if (!err && (!container_find_section(d, UISEC_ATLAS, &ao, &as, &ac, &ast) ||
                 as != UI_TEX_W * UI_TEX_H * 4u)) err = "atlas section bad";
    if (!err && (!container_find_section(d, UISEC_GLYPHS, &go, &gs, &gc, &gst) || gc != UI_GLYPH_COUNT ||
                 gst != UI_GLYPH_SIZE || gs < UI_GLYPH_COUNT * UI_GLYPH_SIZE)) err = "glyph section bad";
    uint32_t io = 0, is = 0, ic = 0, ist = 0;
    if (!err && (!container_find_section(d, UISEC_ICONS, &io, &is, &ic, &ist) || ic != UI_ICON_COUNT ||
                 ist != UI_ICON_SIZE || is < UI_ICON_COUNT * UI_ICON_SIZE)) err = "icon section bad";
    if (err) { LOGE("ui: %s", err); AAsset_close(a); return 0; }
    b->nnames = 0;
    uint32_t no = 0, ns = 0, nc = 0, nst = 0;
    if (container_find_section(d, UISEC_NAMES, &no, &ns, &nc, &nst) && nst == UI_NAME_SIZE && nc <= UI_MAX_NAMES &&
        ns >= nc * UI_NAME_SIZE) {
        for (uint32_t i = 0; i < nc; ++i) {
            const uint8_t *e = d + no + i * UI_NAME_SIZE;
            b->name_xz[i][0] = le_rd16(e) / 16.0f;
            b->name_xz[i][1] = le_rd16(e + 2) / 16.0f;
            int k = 0;
            for (; k < UI_NAME_LEN - 1 && e[4 + k]; ++k) {
                const char c = (char)e[4 + k];
                b->name[i][k] = (c >= ' ' && c <= 'Z') ? c : ' ';
            }
            b->name[i][k] = 0;
        }
        b->nnames = (int)nc;
    }
    for (int i = 0; i < UI_ICON_COUNT; ++i)
        for (int k = 0; k < 4; ++k) b->icon[i][k] = (int16_t)le_rd16(d + io + (uint32_t)i * UI_ICON_SIZE + (uint32_t)k * 2u);
    for (int i = 0; i < UI_GLYPH_COUNT; ++i) {
        const uint8_t *g = d + go + (uint32_t)i * UI_GLYPH_SIZE;
        b->hud[i][0] = g[UGL_X]; b->hud[i][1] = g[UGL_Y]; b->hud[i][2] = g[UGL_W]; b->hud[i][3] = g[UGL_H];
        b->hud[i][4] = (int8_t)g[UGL_XOFF]; b->hud[i][5] = (int8_t)g[UGL_YOFF]; b->hud[i][6] = g[UGL_ADV];
    }
    GLuint tex = 0;
    glGenTextures(1, &tex);
    glBindTexture(GL_TEXTURE_2D, tex);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, UI_TEX_W, UI_TEX_H, 0, GL_RGBA, GL_UNSIGNED_BYTE, d + ao);   /* v4: + map */
    /* Linear: the HUD font is scaled; the dev font stays crisp at integer scales on texel edges. */
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glBindTexture(GL_TEXTURE_2D, 0);
    AAsset_close(a);
    b->hud_ready = 1;
    LOGI("ui: ui.bin %ux%u RGBA: HUD font (%d glyphs), %d weapon silhouettes, island map", UI_TEX_W, UI_TEX_H, UI_GLYPH_COUNT,
         UI_ICON_COUNT);
    return tex;
}

/* Walks one run-length picture; with out != NULL rebuilds it there (SIGHT_BYTES, zeroed first).
 * Returns 0 if the data does not fit its size (checked for every picture when the file loads). */
static int sight_decode(const uint8_t *p, uint32_t size, uint8_t *out)
{
    uint32_t o = 0;
    if (out) memset(out, 0, SIGHT_BYTES);
    for (int y = 0; y < SIGHT_H; ++y) {
        if (o + 2u > size) return 0;
        const uint32_t nruns = le_rd16(p + o);
        o += 2u;
        for (uint32_t k = 0; k < nruns; ++k) {
            if (o + 4u > size) return 0;
            const uint32_t x = le_rd16(p + o), n = le_rd16(p + o + 2u);
            o += 4u;
            if (x + n > (uint32_t)SIGHT_W || o + n * 4u > size) return 0;
            if (out) memcpy(out + ((size_t)y * SIGHT_W + x) * 4u, p + o, n * 4u);
            o += n * 4u;
        }
    }
    return o == size;
}

/* M22c: sights.bin stays open for the process (mapped); a picture is rebuilt and uploaded on weapon change. */
static void load_sights(Renderer *r, AAssetManager *am)
{
    if (r->sights_index || !am) return;
    AAsset *a = AAssetManager_open(am, "sights.bin", AASSET_MODE_BUFFER);
    if (!a) { LOGE("sights: sights.bin not found (vector iron sights)"); return; }
    const uint8_t *d = (const uint8_t *)AAsset_getBuffer(a);
    const uint32_t len = (uint32_t)AAsset_getLength(a);
    const char *err = container_validate(d, len, SIGHTSFILE_MAGIC, SIGHTSFILE_VERSION);
    uint32_t io = 0, is = 0, ic = 0, ist = 0, ro = 0, rs = 0, rc = 0, rst = 0;
    if (!err && (!container_find_section(d, SIGSEC_INDEX, &io, &is, &ic, &ist) || ic != SIGHT_COUNT ||
                 ist != SIGHT_INDEX_SIZE || is < (uint32_t)SIGHT_COUNT * SIGHT_INDEX_SIZE)) err = "index section bad";
    if (!err && !container_find_section(d, SIGSEC_RUNS, &ro, &rs, &rc, &rst)) err = "runs section missing";
    for (int w = 0; !err && w < SIGHT_COUNT; ++w) {
        const uint32_t po = le_rd32(d + io + (uint32_t)w * SIGHT_INDEX_SIZE), ps = le_rd32(d + io + (uint32_t)w * SIGHT_INDEX_SIZE + 4u);
        if (po > rs || ps > rs - po || !sight_decode(d + ro + po, ps, NULL)) err = "picture data bad";
    }
    if (err) { LOGE("sights: %s", err); AAsset_close(a); return; }
    r->sights_asset = a;
    r->sights_index = d + io;
    r->sights_runs = d + ro;
    LOGI("sights: %d hand-made sight pictures (%dx%d, %u KB run-length)", SIGHT_COUNT, SIGHT_W, SIGHT_H, rs / 1024u);
}

int renderer_sight_use(Renderer *r, int w)
{
    static uint8_t s_px[SIGHT_BYTES];                   /* one rebuilt picture (fixed, no allocation) */
    if (!r->ready || !r->sights_index || w < 0 || w >= SIGHT_COUNT) return 0;
    if (!r->tex_sight) {
        glGenTextures(1, &r->tex_sight);
        glBindTexture(GL_TEXTURE_2D, r->tex_sight);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, SIGHT_W, SIGHT_H, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        r->sight_loaded = -1;
    }
    if (r->sight_loaded != w) {
        const uint8_t *e = r->sights_index + (size_t)w * SIGHT_INDEX_SIZE;
        sight_decode(r->sights_runs + le_rd32(e), le_rd32(e + 4u), s_px);   /* checked at load */
        glBindTexture(GL_TEXTURE_2D, r->tex_sight);
        glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
        glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, SIGHT_W, SIGHT_H, GL_RGBA, GL_UNSIGNED_BYTE, s_px);
        glBindTexture(GL_TEXTURE_2D, 0);
        r->sight_loaded = w;
    }
    return 1;
}

int renderer_gl_init(Renderer *r, const GlCaps *caps, AAssetManager *am)
{
    (void)caps;
    const int64_t t0 = clock_now_ns();
    if (r->ready) return 1;

    r->prog_ui = gl_build_program("ui", k_ui_vs, k_ui_fs);
    if (!r->prog_ui) return 0;
    float wu, wv;
    font_white_texel(&wu, &wv);                       /* same texel in ui.bin's top-left 128 x 128 */
    r->batch.hud_ready = 0;
    r->tex_ui = load_ui_texture(&r->batch, am);
    const int tw = r->tex_ui ? (int)UI_TEX_W : FONT_TEX_W, th = r->tex_ui ? (int)UI_TEX_H : FONT_TEX_H;
    if (!r->tex_ui) r->tex_ui = create_font_texture();   /* fallback: built-in 5x7 font only */
    if (!batch_gl_init(&r->batch, r->prog_ui, r->tex_ui, tw, th, wu, wv)) return 0;
#if SR_DEV_TOOLS
    const int64_t t_m4 = clock_now_ns();
    if (!m4_scene_gl_init(&r->m4, caps)) LOGE("m4 scene init failed");
    LOGI("m4 scene GL init: %.1f ms", ns_to_ms(clock_now_ns() - t_m4));
#endif

    if (!sky_gl_init(&r->sky)) LOGE("sky init failed");
    if (!doors_gl_init(&r->doors)) LOGE("doors init failed");
    if (!loot_gl_init(&r->loot)) LOGE("loot markers init failed");
    if (!fx_gl_init(&r->fx)) LOGE("fx init failed");
    load_sights(r, am);
    r->tex_sight = 0;
    r->sight_loaded = -1;

    r->ready = 1;
    const int errors = gl_check_errors("renderer_gl_init");
    LOGI("renderer GL init: %.2f ms, %d GL errors", ns_to_ms(clock_now_ns() - t0), errors);
    return errors == 0;
}

int renderer_terrain_init(Renderer *r, World *w, AAssetManager *am, const GlCaps *caps, int force_565)
{
    if (!r->detail.tex) detail_tex_load(&r->detail, am, caps, force_565);   /* failure: flat colours */
    if (!r->actors.ready) actors_gl_init(&r->actors, am);              /* failure: no soldiers drawn */
    if (r->terrain.ready) return 1;
    return terrain_gl_init(&r->terrain, w, am);
}

void renderer_gl_lost(Renderer *r)
{
    terrain_gl_lost(&r->terrain);
    sky_gl_lost(&r->sky);
    doors_gl_lost(&r->doors);
    loot_gl_lost(&r->loot);
    fx_gl_lost(&r->fx);
    r->tex_sight = 0;
    r->sight_loaded = -1;
    detail_tex_lost(&r->detail);
    actors_gl_lost(&r->actors);
    r->prog_ui = 0;
    r->tex_ui = 0;
    batch_gl_lost(&r->batch);
#if SR_DEV_TOOLS
    m4_scene_gl_lost(&r->m4);
#endif
    r->ready = 0;
}

void renderer_gl_shutdown(Renderer *r)
{
    if (r->ready) {
        batch_gl_shutdown(&r->batch);
        doors_gl_shutdown(&r->doors);
        loot_gl_shutdown(&r->loot);
        fx_gl_shutdown(&r->fx);
        if (r->tex_sight) glDeleteTextures(1, &r->tex_sight);
        if (r->sights_asset) AAsset_close(r->sights_asset);
        r->sights_asset = NULL;
        r->sights_index = NULL;
        r->sights_runs = NULL;
        actors_gl_shutdown(&r->actors);
        glDeleteTextures(1, &r->tex_ui);
        glDeleteProgram(r->prog_ui);
    }
    renderer_gl_lost(r);
}

void renderer_frame_begin(Renderer *r)
{
    memset(&r->counters, 0, sizeof r->counters);
    batch_frame_begin(&r->batch);
}

void renderer_frame_end(Renderer *r)
{
    r->last = r->counters;
}
