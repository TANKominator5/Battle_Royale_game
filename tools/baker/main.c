/*
 * Survive Royale - map baker CLI (host tool, never in the APK).
 *
 *   baker --seed N --preview [--preview-out file.bmp]
 *       fast stages only (M5: heightmap) + preview image + stats line
 *   baker --seed N --full --out assets/map.bin [--preview-out file.bmp] [--props-out assets/props.bin]
 *       everything + map.bin
 * Exit code 0 on success. One stats line on stdout:  STATS <key=value ...>
 */
#include <stdlib.h>
#include <string.h>

#include "baker.h"
#include "propsfile.h"

static Map g_map;      /* ~2 MB of doubles: static, not on the stack */

static void usage(void)
{
    fprintf(stderr, "usage: baker --seed N [--preview] [--full --out map.bin] [--preview-out file.bmp]\n");
}

int main(int argc, char **argv)
{
    uint64_t seed = 0;
    int have_seed = 0, do_preview = 0, do_full = 0;
    const char *out = NULL, *preview_out = NULL, *props_out = NULL;
    for (int i = 1; i < argc; ++i) {
        if (!strcmp(argv[i], "--seed") && i + 1 < argc) { seed = strtoull(argv[++i], NULL, 10); have_seed = 1; }
        else if (!strcmp(argv[i], "--preview")) do_preview = 1;
        else if (!strcmp(argv[i], "--full")) do_full = 1;
        else if (!strcmp(argv[i], "--out") && i + 1 < argc) out = argv[++i];
        else if (!strcmp(argv[i], "--preview-out") && i + 1 < argc) preview_out = argv[++i];
        else if (!strcmp(argv[i], "--props-out") && i + 1 < argc) props_out = argv[++i];
        else { usage(); return 1; }
    }
    if (!have_seed || (!do_preview && !do_full) || (do_full && !out) || (do_preview && !preview_out)) {
        usage();
        return 1;
    }

    memset(&g_map, 0, sizeof g_map);
    g_map.seed = seed;
    heightmap_generate(&g_map);
    heightmap_quantize(&g_map);

    MapStats st;
    memset(&st, 0, sizeof st);
    heightmap_stats(&g_map, &st);
    static TerrainMesh terrain;
    if (do_full) {
        terrain_light(&g_map);
        terrain_mesh_build(&g_map, &terrain, &st);
    }
    char line[256];
    stats_format(&g_map, &st, line, (int)sizeof line);
    printf("STATS %s\n", line);

    if (preview_out) {
        const int r = preview_write_bmp(&g_map, preview_out);
        if (r) { fprintf(stderr, "preview write failed (%d): %s\n", r, preview_out); return 2; }
        printf("PREVIEW %s\n", preview_out);
    }
    if (do_full) {
        static uint8_t hm[HM_N * HM_N * 2];
        for (int i = 0; i < HM_N * HM_N; ++i) le_wr16(&hm[i * 2], g_map.hq[i]);
        const OutSection sec[5] = {
            { MAPSEC_HEIGHTMAP, HM_N * HM_N, 2, HM_N * HM_N * 2, hm },
            { MAPSEC_CHUNKS, CHUNKS, MAP_CHUNK_ENTRY_SIZE, CHUNKS * MAP_CHUNK_ENTRY_SIZE, terrain.chunks },
            { MAPSEC_VB_TERRAIN, terrain.vb.size / MAP_VERTEX_STRIDE, MAP_VERTEX_STRIDE, terrain.vb.size, terrain.vb.p },
            { MAPSEC_IB_TERRAIN, terrain.ib.size / 2u, 2, terrain.ib.size, terrain.ib.p },
            { MAPSEC_STATS, (uint32_t)strlen(line), 1, (uint32_t)strlen(line), (const uint8_t *)line },
        };
        uint32_t crc = 0, size = 0;
        const int r = mapfile_write(MAPFILE_MAGIC, MAPFILE_VERSION, g_map.seed, sec, 5, out, &crc, &size);
        if (r) { fprintf(stderr, "map write failed (%d): %s\n", r, out); return 3; }
        printf("MAP %s size=%u crc32=%08X version=%u\n", out, size, crc, MAPFILE_VERSION);
    }
    if (props_out) {
        static Bytes etc1, rgb565, player;
        uint32_t levels = 0, crc = 0, size = 0, player_v = 0;
        detail_texture_build(&etc1, &rgb565, &levels);
        mesh_player_build(&player, &player_v);
        const OutSection ps[3] = {
            { PROPSEC_DETAIL_ETC1, levels, PROPS_DETAIL_SIZE, etc1.size, etc1.p },
            { PROPSEC_DETAIL_565, levels, PROPS_DETAIL_SIZE, rgb565.size, rgb565.p },
            { PROPSEC_MESH_PLAYER, player_v, MAP_VERTEX_STRIDE, player.size, player.p },
        };
        const int r = mapfile_write(PROPSFILE_MAGIC, PROPSFILE_VERSION, 0, ps, 3, props_out, &crc, &size);
        if (r) { fprintf(stderr, "props write failed (%d): %s\n", r, props_out); return 4; }
        printf("PROPS %s size=%u crc32=%08X levels=%u etc1=%u B rgb565=%u B\n", props_out, size, crc, levels, etc1.size, rgb565.size);
    }
    return 0;
}
