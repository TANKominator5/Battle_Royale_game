/* Survive Royale - incremental memory sampling (see memstat.h). */
#include "platform/memstat.h"

#include <fcntl.h>
#include <string.h>
#include <unistd.h>

void memstat_init(MemStat *m)
{
    memset(m, 0, sizeof *m);
    m->fd = -1;
}

void memstat_close(MemStat *m)
{
    if (m->fd >= 0) close(m->fd);
    m->fd = -1;
}

static uint32_t parse_kb(const char *p, const char *end)
{
    uint32_t v = 0;
    while (p < end && (*p == ' ' || *p == '\t')) ++p;
    while (p < end && *p >= '0' && *p <= '9') v = v * 10u + (uint32_t)(*p++ - '0');
    return v;
}

static void handle_line(MemStat *m, const char *line, int len)
{
    /* "Pss:                  12 kB" / "Swap:                  0 kB" */
    if (len > 4 && memcmp(line, "Pss:", 4) == 0)
        m->pss_acc_kb += parse_kb(line + 4, line + len);
    else if (len > 5 && memcmp(line, "Swap:", 5) == 0)
        m->swap_acc_kb += parse_kb(line + 5, line + len);
}

static void read_rss(MemStat *m)
{
    /* /proc/self/statm: size resident shared ... (pages) */
    char buf[96];
    const int fd = open("/proc/self/statm", O_RDONLY | O_CLOEXEC);
    if (fd < 0) return;
    const ssize_t n = read(fd, buf, sizeof buf - 1);
    close(fd);
    if (n <= 0) return;
    buf[n] = '\0';
    const char *p = buf;
    while (*p && *p != ' ') ++p;                       /* skip size */
    const uint32_t pages = parse_kb(p, buf + n);
    m->rss_kb = pages * (uint32_t)(sysconf(_SC_PAGESIZE) / 1024);
}

void memstat_step(MemStat *m, int64_t now_ns)
{
    if (m->fd < 0) {
        if (now_ns < m->next_pass_ns) return;
        m->fd = open("/proc/self/smaps", O_RDONLY | O_CLOEXEC);
        if (m->fd < 0) { m->next_pass_ns = now_ns + MEMSTAT_PERIOD_NS; return; }
        m->pss_acc_kb = m->swap_acc_kb = 0;
        m->carry_len = 0;
        m->skip_line = 0;
        return;   /* opening is this frame's work */
    }

    const ssize_t n = read(m->fd, m->chunk, sizeof m->chunk);
    if (n <= 0) {                                       /* pass complete */
        memstat_close(m);
        m->pss_kb = m->pss_acc_kb;
        m->swap_kb = m->swap_acc_kb;
        m->passes++;
        read_rss(m);
        m->next_pass_ns = now_ns + MEMSTAT_PERIOD_NS;
        return;
    }

    const char *p = m->chunk, *end = m->chunk + n;
    while (p < end) {
        const char *nl = memchr(p, '\n', (size_t)(end - p));
        const char *seg_end = nl ? nl : end;
        const int seg_len = (int)(seg_end - p);
        if (!m->skip_line) {
            if (m->carry_len + seg_len < (int)sizeof m->carry) {
                memcpy(m->carry + m->carry_len, p, (size_t)seg_len);
                m->carry_len += seg_len;
            } else {
                m->skip_line = 1;                       /* long path line: not needed */
            }
        }
        if (!nl) break;                                  /* line continues next chunk */
        if (!m->skip_line) handle_line(m, m->carry, m->carry_len);
        m->carry_len = 0;
        m->skip_line = 0;
        p = nl + 1;
    }
}
