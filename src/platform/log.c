/* Survive Royale - logging helpers (see log.h). */
#include "platform/log.h"

#include <string.h>

void log_long(const char *prefix, const char *text)
{
    enum { CHUNK = 700 };
    char line[CHUNK + 1];
    if (!text) {
        LOGI("%s (null)", prefix);
        return;
    }
    const size_t len = strlen(text);
    size_t pos = 0;
    int part = 0;
    while (pos < len) {
        size_t n = len - pos;
        if (n > CHUNK) {
            n = CHUNK;
            while (n > 0 && text[pos + n] != ' ') --n;   /* break on a word */
            if (n == 0) n = CHUNK;
        }
        memcpy(line, text + pos, n);
        line[n] = '\0';
        LOGI("%s [%d] %s", prefix, part++, line);
        pos += n;
        while (pos < len && text[pos] == ' ') ++pos;
    }
}
