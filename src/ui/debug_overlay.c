/* Survive Royale - perf overlay (see debug_overlay.h). */
#include "ui/debug_overlay.h"

#include "core/strbuf.h"
#include "ui/font.h"

#define COL_TEXT  0xF2F2F2FFu
#define COL_GOOD  0x7CDB7CFFu
#define COL_WARN  0xF2C14EFFu
#define COL_BAD   0xF26B5BFFu
#define COL_PANEL 0x101214B8u

#define LINES 8

static void sb_mb(StrBuf *s, uint32_t kb)
{
    sb_fixed(s, (float)kb / 1024.0f, 1);
    sb_char(s, 'M');
}

void debug_overlay_draw(Batch *b, const OverlayInfo *in, int32_t w, int32_t h)
{
    char mem[LINES][48];
    StrBuf s[LINES];
    for (int i = 0; i < LINES; ++i) sb_init(&s[i], mem[i], (int)sizeof mem[i]);

    const FrameSummary *f = &in->frame;
    sb_fixed(&s[0], f->fps, 1);        sb_str(&s[0], " FPS  ");
    sb_fixed(&s[0], f->mean_ms, 2);    sb_str(&s[0], " MS  P99 ");
    sb_fixed(&s[0], f->p99_ms, 1);

    sb_str(&s[1], "CPU ");             sb_fixed(&s[1], f->cpu_avg_ms, 2);
    sb_str(&s[1], " IN ");             sb_fixed(&s[1], in->input_ms, 2);
    sb_str(&s[1], " SIM ");            sb_fixed(&s[1], in->sim_ms, 2);
    sb_str(&s[1], " OVL ");            sb_fixed(&s[1], in->overlay_ms, 2);
    sb_char(&s[1], '/');               sb_fixed(&s[1], in->overlay_max_ms, 1);

    sb_str(&s[2], "DRAWS ");           sb_u32(&s[2], in->draws);
    sb_str(&s[2], " TRIS ");           sb_u32(&s[2], in->tris);
    sb_str(&s[2], " SUB ");            sb_fixed(&s[2], in->submit_ms, 2);
    sb_str(&s[2], " MISS ");           sb_u32(&s[2], f->missed);

    /* Optional lines 5.. : scene, then map. */
    int lines = 5;
    int scene_line = -1;
    if (in->scene && in->scene[0]) { scene_line = lines; sb_str(&s[lines++], in->scene); }
    if (in->map_line && in->map_line[0]) sb_str(&s[lines++], in->map_line);
    if (in->extra && in->extra[0]) sb_str(&s[lines++], in->extra);

    sb_i32(&s[3], in->res_w);          sb_char(&s[3], 'X');   sb_i32(&s[3], in->res_h);
    sb_str(&s[3], in->pace_half ? (in->present_time ? "  HALF+PT" : "  HALF") : "  FULL");
    sb_str(&s[3], "  LOAD ");          sb_i32(&s[3], in->load_ms);

    if (in->pss_kb) {
        sb_str(&s[4], "PSS ");  sb_mb(&s[4], in->pss_kb);
        sb_str(&s[4], "  ZRAM "); sb_mb(&s[4], in->swap_kb);
        sb_str(&s[4], "  RSS ");  sb_mb(&s[4], in->rss_kb);
    } else {
        sb_str(&s[4], "PSS ...");
    }

    /* Integer font scale for crisp pixels; ~same physical size at any res. */
    int scale = (h + 90) / 180;
    if (scale < 2) scale = 2;
    const float sc = (float)scale;
    const float pad = 2.0f * sc, line_h = FONT_LINE_H * sc;

    float width = 0.0f;
    for (int i = 0; i < lines; ++i) {
        const float tw = batch_text_width(sc, s[i].buf);
        if (tw > width) width = tw;
    }
    if (width > (float)w - 2.0f * pad) width = (float)w - 2.0f * pad;

    batch_set_canvas(b, (float)w, (float)h);
    const float top = (float)h * 50.0f / 480.0f;          /* M18: below the HUD compass */
    batch_rect(b, 0.0f, top, width + 2.0f * pad, (float)lines * line_h + 2.0f * pad, COL_PANEL);

    /* FPS line colour: on target / slightly off / bad, relative to the pacing target. */
    const float target = in->pace_half ? 500.0f / in->period_ms : 1000.0f / in->period_ms;
    const uint32_t fps_col = f->fps >= target * 0.97f ? COL_GOOD
                           : (f->fps >= target * 0.85f ? COL_WARN : COL_BAD);
    for (int i = 0; i < lines; ++i)
        batch_text(b, pad, top + pad + (float)i * line_h, sc, i == 0 ? fps_col : (i == scene_line ? COL_WARN : (i >= 5 ? COL_GOOD : COL_TEXT)), s[i].buf);

    if (in->font_test) {
        /* Every printable ASCII character, 32 per row, bottom-left. */
        char row[33];
        const float y0 = (float)h - 4.0f * line_h - pad;
        batch_rect(b, 0.0f, y0 - pad, 32.0f * FONT_ADVANCE * sc + 2.0f * pad, 3.0f * line_h + 2.0f * pad, COL_PANEL);
        for (int r = 0; r < 3; ++r) {
            int n = 0;
            for (int c = 32 + r * 32; c < 32 + (r + 1) * 32 && c < 127; ++c) row[n++] = (char)c;
            row[n] = '\0';
            batch_text(b, pad, y0 + (float)r * line_h, sc, COL_TEXT, row);
        }
    }
}
