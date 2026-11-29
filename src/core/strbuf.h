/*
 * Survive Royale - allocation-free string building for per-frame text
 * (HUD, debug overlay). No printf in the frame loop: bionic's float
 * formatting can allocate.
 */
#ifndef SR_STRBUF_H
#define SR_STRBUF_H

#include <stdint.h>

typedef struct StrBuf {
    char *buf;
    int   cap;     /* including the terminating NUL */
    int   len;
} StrBuf;

void sb_init(StrBuf *s, char *mem, int cap);
void sb_str(StrBuf *s, const char *str);
void sb_char(StrBuf *s, char c);
void sb_u32(StrBuf *s, uint32_t v);
void sb_i32(StrBuf *s, int32_t v);
/* Fixed-point decimal with rounding, e.g. sb_fixed(s, 17.416f, 2) -> "17.42". */
void sb_fixed(StrBuf *s, float v, int decimals);

#endif /* SR_STRBUF_H */
