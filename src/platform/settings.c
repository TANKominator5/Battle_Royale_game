/* Survive Royale - player settings file (see settings.h). */
#include "platform/settings.h"

#include <errno.h>
#include <fcntl.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "config.h"
#include "platform/log.h"

#define SETTINGS_MAGIC   0x54535253u   /* "SRST" */
#define SETTINGS_VERSION 2u            /* v2 (M30): + sound volume; v1 files (12 bytes) still load */
#define SETTINGS_BYTES   13

void settings_default(Settings *s)
{
    s->auto_q = 1;
    s->half = PACE_HALF_DEFAULT;
    s->res = RES_DEFAULT_INDEX;
    s->dist = 0;
    s->sens = LOOK_SENS_DEFAULT;
    s->show_fps = 0;
    s->sound = SOUND_VOL_DEFAULT;
}

static int path_of(char *out, int cap, const char *dir)
{
    static const char k_name[] = "/settings.bin";
    const size_t n = strlen(dir);
    if (n + sizeof k_name > (size_t)cap) return 0;
    memcpy(out, dir, n);
    memcpy(out + n, k_name, sizeof k_name);
    return 1;
}

static uint8_t sum8(const uint8_t *b, int n)
{
    uint32_t s = 0x5Au;
    for (int i = 0; i < n; ++i) s = (s * 31u + b[i]) & 0xFFu;
    return (uint8_t)s;
}

int settings_load(Settings *s, const char *dir)
{
    settings_default(s);
    char path[256];
    if (!dir || !path_of(path, (int)sizeof path, dir)) return 0;
    const int fd = open(path, O_RDONLY);
    if (fd < 0) return 0;
    uint8_t b[SETTINGS_BYTES];
    const ssize_t got = read(fd, b, sizeof b);
    close(fd);
    const uint32_t magic = got >= 5 ? (uint32_t)b[0] | (uint32_t)b[1] << 8 | (uint32_t)b[2] << 16 | (uint32_t)b[3] << 24 : 0;
    if (magic != SETTINGS_MAGIC) return 0;
    const int n = b[4] == 1 ? 12 : (b[4] == 2 ? 13 : 0);     /* v1: no sound byte */
    if (!n || got != n || b[n - 1] != sum8(b, n - 1)) return 0;
    if (b[5] > 1 || b[6] > 1 || b[7] < SET_RES_FIRST || b[7] >= RES_LADDER_COUNT || b[8] >= VIEW_DIST_COUNT ||
        b[9] >= LOOK_SENS_COUNT || b[10] > 1 || (n == 13 && b[11] >= SOUND_VOL_COUNT))
        return 0;
    if (n == 13) s->sound = b[11];
    s->auto_q = b[5];
    s->half = b[6];
    s->res = b[7];
    s->dist = b[8];
    s->sens = b[9];
    s->show_fps = b[10];
    return 1;
}

int settings_save(const Settings *s, const char *dir)
{
    char path[256];
    if (!dir || !path_of(path, (int)sizeof path, dir)) return 0;
    uint8_t b[SETTINGS_BYTES] = { (uint8_t)SETTINGS_MAGIC, (uint8_t)(SETTINGS_MAGIC >> 8), (uint8_t)(SETTINGS_MAGIC >> 16),
                                  (uint8_t)(SETTINGS_MAGIC >> 24), (uint8_t)SETTINGS_VERSION, s->auto_q, s->half, s->res,
                                  s->dist, s->sens, s->show_fps, s->sound, 0 };
    b[12] = sum8(b, 12);
    int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0600);
    if (fd < 0 && errno == ENOENT) {             /* the data folder may not exist yet */
        mkdir(dir, 0700);
        fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0600);
    }
    if (fd < 0) { LOGW("settings: cannot write %s (errno %d)", path, errno); return 0; }
    const ssize_t put = write(fd, b, sizeof b);
    close(fd);
    return put == SETTINGS_BYTES;
}
