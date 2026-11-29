/* Survive Royale - allocation-free string building (see strbuf.h). */
#include "core/strbuf.h"

void sb_init(StrBuf *s, char *mem, int cap)
{
    s->buf = mem;
    s->cap = cap;
    s->len = 0;
    if (cap > 0) mem[0] = '\0';
}

void sb_char(StrBuf *s, char c)
{
    if (s->len + 1 >= s->cap) return;
    s->buf[s->len++] = c;
    s->buf[s->len] = '\0';
}

void sb_str(StrBuf *s, const char *str)
{
    while (*str && s->len + 1 < s->cap) s->buf[s->len++] = *str++;
    if (s->cap > 0) s->buf[s->len] = '\0';
}

void sb_u32(StrBuf *s, uint32_t v)
{
    char tmp[11];
    int n = 0;
    do {
        tmp[n++] = (char)('0' + v % 10u);
        v /= 10u;
    } while (v && n < 10);
    while (n > 0) sb_char(s, tmp[--n]);
}

void sb_i32(StrBuf *s, int32_t v)
{
    if (v < 0) {
        sb_char(s, '-');
        sb_u32(s, (uint32_t)(-(int64_t)v));
    } else {
        sb_u32(s, (uint32_t)v);
    }
}

void sb_fixed(StrBuf *s, float v, int decimals)
{
    static const uint32_t pow10[6] = { 1u, 10u, 100u, 1000u, 10000u, 100000u };
    if (decimals < 0) decimals = 0;
    if (decimals > 5) decimals = 5;
    if (v != v) { sb_str(s, "NAN"); return; }
    if (v < 0.0f) { sb_char(s, '-'); v = -v; }
    if (v > 4.0e9f / (float)pow10[decimals]) { sb_str(s, "BIG"); return; }

    const uint32_t scaled = (uint32_t)(v * (float)pow10[decimals] + 0.5f);
    sb_u32(s, scaled / pow10[decimals]);
    if (decimals == 0) return;
    sb_char(s, '.');
    uint32_t frac = scaled % pow10[decimals];
    for (int d = decimals - 1; d >= 0; --d) {
        sb_char(s, (char)('0' + (frac / pow10[d]) % 10u));
    }
}
