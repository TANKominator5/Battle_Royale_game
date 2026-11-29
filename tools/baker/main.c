/*
 * Survive Royale - map baker CLI (host tool, never in the APK).
 *
 *   baker --seed N --preview [--preview-out file.bmp]
 *       fast stages only (M5: heightmap) + preview image + stats line
 *   baker --seed N --full --out assets/map.bin [--preview-out file.bmp]
 *       everything + map.bin
 * Exit code 0 on success. One stats line on stdout:  STATS <key=value ...>
 */
#include <stdlib.h>
#include <string.h>

#include "baker.h"

static Map g_map;      /* ~2 MB of doubles: static, not on the stack */

static void usage(void)
{
    fprintf(stderr, "usage: baker --seed N [--preview] [--full --out map.bin] [--preview-out file.bmp]\n");
}

int main(int argc, char **argv)
{
    uint64_t seed = 0;
    int have_seed = 0, do_preview = 0, do_full = 0;
    const char *out = NULL, *preview_out = NULL;
    for (int i = 1; i < argc; ++i) {
        if (!strcmp(argv[i], "--seed") && i + 1 < argc) { seed = strtoull(argv[++i], NULL, 10); have_seed = 1; }
        else if (!strcmp(argv[i], "--preview")) do_preview = 1;
        else if (!strcmp(argv[i], "--full")) do_full = 1;
        else if (!strcmp(argv[i], "--out") && i + 1 < argc) out = argv[++i];
        else if (!strcmp(argv[i], "--preview-out") && i + 1 < argc) preview_out = argv[++i];
        else { usage(); return 1; }
    }
    if (!have_seed || (!do_preview && !do_full) || (do_full && !out) || (do_preview && !preview_out)) {
        usage();
        return 1;
    }

    memset(&g_map, 0, sizeof g_map);
    g_map.seed = seed;
    heightmap_generate(&g_map);

    MapStats st;
    heightmap_stats(&g_map, &st);
    char line[256];
    stats_format(&g_map, &st, line, (int)sizeof line);
    printf("STATS %s\n", line);

    if (preview_out) {
        const int r = preview_write_bmp(&g_map, preview_out);
        if (r) { fprintf(stderr, "preview write failed (%d): %s\n", r, preview_out); return 2; }
        printf("PREVIEW %s\n", preview_out);
    }
    if (do_full) {
        uint32_t crc = 0, size = 0;
        const int r = mapfile_write(&g_map, &st, out, &crc, &size);
        if (r) { fprintf(stderr, "map write failed (%d): %s\n", r, out); return 3; }
        printf("MAP %s size=%u crc32=%08X version=%u\n", out, size, crc, MAPFILE_VERSION);
    }
    return 0;
}
