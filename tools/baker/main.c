/*
 * Survive Royale - map baker CLI (host tool, never in the APK).
 *
 *   baker --seed N --preview [--preview-out file.bmp]
 *       stages 1-5 (terrain, water, sites, roads, pads) + preview + stats
 *   baker --seed N --full --out assets/map.bin [--preview-out file.bmp] [--props-out assets/props.bin] [--force]
 *       everything + map.bin; a FAIL verdict exits 5 unless --force
 * Exit code 0 on success. One stats line on stdout:  STATS <key=value ...>
 */
#include <stdlib.h>
#include <math.h>
#include <string.h>

#include "baker.h"
#include "propsfile.h"

static Map g_map;      /* ~10 MB: static, not on the stack */

static void usage(void)
{
    fprintf(stderr, "usage: baker --seed N | --design layout.txt [--preview] [--full --out map.bin] [--preview-out file.bmp] "
                    "[--props-out props.bin] [--force]\n");
}

/* PLAN.md 6.4 hard-reject checks active since M10. Returns 1 = PASS. */
static int verdict(const Map *m, const MapStats *s, char *reasons, int cap)
{
    reasons[0] = '\0';
    int ok = 1;
#define REJECT(txt) do { ok = 0; strncat(reasons, reasons[0] ? "," txt : txt, (size_t)cap - strlen(reasons) - 1); } while (0)
    if (s->water_pct < 3.0 || s->water_pct > (m->design ? 40.0 : 25.0)) REJECT("water_share");   /* design: an island in the sea */
    if (m->roads_failed > 0) REJECT("site_unconnected");
    if (s->road_grade_max_pct > 15.0) REJECT("road_grade");
    if (s->towns < 4) REJECT("too_few_settlements");                   /* M13 */
    if (s->pad_slope_max_pct > 17.63) REJECT("pad_slope");             /* tan(10 deg) */
    if (s->unreachable_sites > 0) REJECT("site_unreachable");
    if (s->unreachable_doors > 0) REJECT("door_unreachable");
    if (s->compound != 1 || s->bunkers < 4 || s->comp_town_m < 150.0) REJECT("compound");                     /* M14 */
    if (s->audit_tris > 15000 || s->audit_draws > 60) REJECT("worst_view");        /* M14; 15k approved with the hand-made map */
    if (s->chunk_tris_lod0_max > (m->design ? 3600u : 2400u) || s->chunk_tris_lod1_max > (m->design ? 700u : 450u))
        REJECT("chunk_tris");                                                     /* design: scaled with the 15k budget */
    if (s->loot < 80 || s->loot_bad > 0) REJECT("loot");                            /* M16 */
    if (s->flight_paths < (int)MAP_FLIGHT_COUNT) REJECT("flight");                   /* M20 */
    if (s->landing < (int)MAP_LANDING_COUNT || s->landing_bad > 0 || (m->design && s->landing_site_min < 2)) REJECT("landing");    /* M24; design: every place */
#undef REJECT
    if (ok) strncat(reasons, "-", (size_t)cap - 1);
    return ok;
}

int main(int argc, char **argv)
{
    uint64_t seed = 0;
    int have_seed = 0, do_preview = 0, do_full = 0, force = 0;
    const char *design = NULL;
    const char *out = NULL, *preview_out = NULL, *props_out = NULL, *actors_out = NULL, *ui_out = NULL;
    const char *sights_out = NULL, *sight_bmp = NULL, *sounds_out = NULL, *sounds_wav = NULL;
    int sight_n = 4;
    for (int i = 1; i < argc; ++i) {
        if (!strcmp(argv[i], "--seed") && i + 1 < argc) { seed = strtoull(argv[++i], NULL, 10); have_seed = 1; }
        else if (!strcmp(argv[i], "--design") && i + 1 < argc) { design = argv[++i]; have_seed = 1; }
        else if (!strcmp(argv[i], "--preview")) do_preview = 1;
        else if (!strcmp(argv[i], "--full")) do_full = 1;
        else if (!strcmp(argv[i], "--force")) force = 1;
        else if (!strcmp(argv[i], "--out") && i + 1 < argc) out = argv[++i];
        else if (!strcmp(argv[i], "--preview-out") && i + 1 < argc) preview_out = argv[++i];
        else if (!strcmp(argv[i], "--props-out") && i + 1 < argc) props_out = argv[++i];
        else if (!strcmp(argv[i], "--actors-out") && i + 1 < argc) actors_out = argv[++i];
        else if (!strcmp(argv[i], "--ui-out") && i + 1 < argc) ui_out = argv[++i];
        else if (!strcmp(argv[i], "--sights-out") && i + 1 < argc) sights_out = argv[++i];
        else if (!strcmp(argv[i], "--sight-bmp") && i + 2 < argc) { sight_n = atoi(argv[++i]); sight_bmp = argv[++i]; }
        else if (!strcmp(argv[i], "--sounds-out") && i + 1 < argc) sounds_out = argv[++i];
        else if (!strcmp(argv[i], "--sounds-wav") && i + 1 < argc) sounds_wav = argv[++i];
        else { usage(); return 1; }
    }
    /* The soldier (M15) does not depend on the seed: --actors-out alone writes only actors.bin. */
    if (actors_out && actors_write(actors_out)) return 6;
    if (ui_out && !have_seed && ui_write(ui_out, NULL)) return 7;
    if (sights_out && sights_write(sights_out)) return 8;
    if (sight_bmp && sights_preview(sight_bmp, sight_n)) return 9;
    if (sounds_out && sounds_write(sounds_out, sounds_wav)) return 10;
    if ((actors_out || ui_out || sights_out || sight_bmp || sounds_out) && !have_seed && !do_preview && !do_full) return 0;
    if (!have_seed || (!do_preview && !do_full) || (do_full && !out) || (do_preview && !preview_out)) {
        usage();
        return 1;
    }

    /* Stages 1-5 (fixed order, PLAN.md 6.1). */
    memset(&g_map, 0, sizeof g_map);
    g_map.seed = seed;
    if (design) {                   /* hand-made island: stages 1-6 from the layout file */
        if (design_load(design)) return 11;
        design_build(&g_map);
    } else {
        heightmap_generate(&g_map);     /* 1 */
        water_apply(&g_map);            /* 2 */
        sites_place(&g_map);            /* 3 */
        pads_apply(&g_map);             /* 5a: pads first so roads route over them */
        roads_build(&g_map);            /* 4 */
        roads_carve(&g_map);            /* 5b */
        farms_place(&g_map);            /* lone farms near roads (own pads) */
        settlements_place(&g_map);      /* 6 */
    }
    house_pads(&g_map);
    heightmap_quantize(&g_map);
    statics_place(&g_map);          /* 8 (on the final, quantised ground) */
    statics_contact(&g_map);

    MapStats st;
    memset(&st, 0, sizeof st);
    heightmap_stats(&g_map, &st);
    roads_measure(&g_map, &st);
    for (int i = 0; i < g_map.nsites; ++i) {
        if (g_map.sites[i].type == MAP_SITE_TOWN) ++st.towns;
        else if (g_map.sites[i].type == MAP_SITE_COMPOUND) {
            ++st.compound;
            st.comp_x = g_map.sites[i].x; st.comp_z = g_map.sites[i].z;
        }
    }
    st.comp_town_m = 1e9;               /* PLAN 6.4: compound >= 150 m from every town */
    for (int i = 0; i < g_map.nsites && st.compound; ++i)
        if (g_map.sites[i].type == MAP_SITE_TOWN) {
            const double dx = g_map.sites[i].x - st.comp_x, dz = g_map.sites[i].z - st.comp_z;
            const double d = sqrt(dx * dx + dz * dz);
            if (d < st.comp_town_m) st.comp_town_m = d;
        }
    if (!st.compound) st.comp_town_m = 0.0;
    st.houses = g_map.nhouses;
    for (int i = 0; i < g_map.nsites; ++i) st.farms += g_map.sites[i].type == MAP_SITE_FARM;
    for (int i = 0; i < g_map.nhouses; ++i) {
        st.two_storey += k_btypes[g_map.houses[i].type].storeys > 1;
        {   /* design maps: any military building inside the compound counts as cover (bunker, tower, hangar, command, barracks, post) */
            const int t = g_map.houses[i].type;
            st.bunkers += t == 6 || (g_map.design && g_map.sites[g_map.houses[i].site].type == MAP_SITE_COMPOUND &&
                                     (t == 7 || t == 14 || t == 18 || t == 19 || t == 20 || t == 21 || t == 22));
        }
        st.towers += g_map.houses[i].type == 7;
    }
    st.gates = g_map.ngates;
    st.houses_town_min = 999;
    for (int i = 0; i < g_map.nsites; ++i) {
        if (g_map.sites[i].type != MAP_SITE_TOWN) continue;
        int n = 0;
        for (int k = 0; k < g_map.nhouses; ++k) n += g_map.houses[k].site == i;
        if (n < st.houses_town_min) st.houses_town_min = n;
        if (n > st.houses_town_max) st.houses_town_max = n;
        if ((!g_map.design || g_map.sites[i].pad) && g_map.sites[i].slope * 100.0 > st.pad_slope_max_pct)
            st.pad_slope_max_pct = g_map.sites[i].slope * 100.0;
    }
    if (st.houses_town_min == 999) st.houses_town_min = 0;
    reach_check(&g_map, &st);
    st.trees = g_map.ntrees;
    st.rocks = g_map.nrocks;
    {
        static int per_chunk[CHUNKS];
        memset(per_chunk, 0, sizeof per_chunk);
        for (int i = 0; i < g_map.ntrees; ++i) {
            const int c = (int)(g_map.trees[i].z / MAP_CHUNK_M) * MAP_CHUNK_COUNT + (int)(g_map.trees[i].x / MAP_CHUNK_M);
            if (++per_chunk[c] > st.trees_chunk_max) st.trees_chunk_max = per_chunk[c];
        }
    }
    static TerrainMesh terrain;
    static Bytes apron, coll, grid;
    static DoorRec doors[MAP_MAX_DOORS];
    int ndoors = 0;
    uint32_t apron_v = 0, ncoll = 0, nidx = 0;
    colliders_build(&g_map, &coll, &ncoll, &grid, &nidx, &st, doors, &ndoors);   /* 11 */
    st.doors = ndoors;
    static LootPt loot[MAP_MAX_LOOT];
    const int nloot = loot_place(&g_map, &coll, ncoll, loot, (int)MAP_MAX_LOOT, &st);   /* 12 */
    static FlightPath flights[MAP_FLIGHT_COUNT];
    const int nflight = flight_paths(&g_map, flights, &st);                              /* 14 */
    static LandPt lands[MAP_LANDING_COUNT];
    const int nland = landing_place(&g_map, &coll, ncoll, lands, &st);                   /* 15 */
    if (do_full) {
        terrain_light(&g_map);       /* 9 */
        terrain_mesh_build(&g_map, &terrain, &st);   /* 10 */
        apron_mesh_build(&g_map, &apron, &apron_v);
        audit_run(&g_map, &terrain, apron_v ? le_rd32(apron.p + 4) / 3u : 0u, &st);   /* 16 */
    }
    char reasons[96];
    const int pass = verdict(&g_map, &st, reasons, (int)sizeof reasons);
    char line[1024];
    const int n = stats_format(&g_map, &st, line, (int)sizeof line);
    snprintf(line + n, sizeof line - (size_t)n, " verdict=%s reasons=%s", pass ? "PASS" : "FAIL", reasons);
    printf("STATS %s\n", line);

    if (ui_out && have_seed && ui_write(ui_out, &g_map)) return 7;   /* v4: with the map picture */
    if (preview_out) {
        const int r = preview_write_bmp(&g_map, preview_out);
        if (r) { fprintf(stderr, "preview write failed (%d): %s\n", r, preview_out); return 2; }
        printf("PREVIEW %s\n", preview_out);
    }
    if (do_full && !pass && !force) {
        fprintf(stderr, "seed %llu FAILS the hard checks (%s): not writing map.bin (use --force)\n",
                (unsigned long long)seed, reasons);
        return 5;
    }
    if (do_full) {
        static uint8_t hm[HM_N * HM_N * 2];
        for (int i = 0; i < HM_N * HM_N; ++i) le_wr16(&hm[i * 2], g_map.hq[i]);
        static uint8_t sites[MAP_MAX_SITES * MAP_SITE_SIZE];
        memset(sites, 0, sizeof sites);
        for (int i = 0; i < g_map.nsites; ++i) {
            const Site *s = &g_map.sites[i];
            uint8_t *e = sites + i * MAP_SITE_SIZE;
            le_wr16(e + MSI_X, (uint16_t)(s->x * 16.0 + 0.5));
            le_wr16(e + MSI_Z, (uint16_t)(s->z * 16.0 + 0.5));
            le_wr16(e + MSI_RADIUS, (uint16_t)(s->r * 16.0 + 0.5));
            le_wr16(e + MSI_Y, (uint16_t)(int16_t)(s->y * MAP_POS_UNITS + 0.5));
            e[MSI_TYPE] = (uint8_t)s->type;
        }
        static Bytes roads;
        uint32_t road_pts = 0;
        for (int r = 0; r < g_map.nroads; ++r) {
            const Road *rd = &g_map.roads[r];
            for (int k = 0; k < rd->n && road_pts < MAP_MAX_ROAD_POINTS; ++k, ++road_pts) {
                uint8_t *e = bytes_grow(&roads, MAP_ROADPT_SIZE);
                le_wr16(e + MRP_X, (uint16_t)(rd->x[k] * 16.0 + 0.5));
                le_wr16(e + MRP_Z, (uint16_t)(rd->z[k] * 16.0 + 0.5));
                le_wr16(e + MRP_Y, (uint16_t)(int16_t)(hm_bilinear(&g_map, rd->x[k], rd->z[k]) * MAP_POS_UNITS + 0.5));
                e[MRP_ROAD] = (uint8_t)r;
                e[MRP_FLAGS] = (uint8_t)(rd->asphalt ? MAP_ROAD_ASPHALT : 0);
            }
        }
        static uint8_t houses[MAP_MAX_HOUSES * MAP_HOUSE_SIZE];
        memset(houses, 0, sizeof houses);
        for (int i = 0; i < g_map.nhouses; ++i) {
            const House *h = &g_map.houses[i];
            uint8_t *e = houses + i * MAP_HOUSE_SIZE;
            le_wr16(e + MHO_X, (uint16_t)(h->x * 16.0 + 0.5));
            le_wr16(e + MHO_Z, (uint16_t)(h->z * 16.0 + 0.5));
            le_wr16(e + MHO_Y, (uint16_t)(int16_t)(h->y * MAP_POS_UNITS + 0.5));
            e[MHO_TYPE] = (uint8_t)h->type;
            e[MHO_ROT] = (uint8_t)h->rot;
            e[MHO_SITE] = (uint8_t)h->site;
            e[MHO_HALF_W] = (uint8_t)(h->w * 0.5 * 4.0 + 0.5);
            e[MHO_HALF_D] = (uint8_t)(h->d * 0.5 * 4.0 + 0.5);
            e[MHO_FLAGS] = (uint8_t)((k_btypes[h->type].storeys > 1 ? 1 : 0) | (h->wall_style << 4) | (h->roof_style << 6));
            le_wr16(e + MHO_DOOR_X, (uint16_t)(h->door_x * 16.0 + 0.5));
            le_wr16(e + MHO_DOOR_Z, (uint16_t)(h->door_z * 16.0 + 0.5));
        }
        static uint8_t loot_bytes[MAP_MAX_LOOT * MAP_LOOT_SIZE];
        memset(loot_bytes, 0, sizeof loot_bytes);
        for (int i = 0; i < nloot; ++i) {
            uint8_t *e = loot_bytes + i * MAP_LOOT_SIZE;
            le_wr16(e + MLT_X, (uint16_t)(loot[i].x * 16.0 + 0.5));
            le_wr16(e + MLT_Z, (uint16_t)(loot[i].z * 16.0 + 0.5));
            le_wr16(e + MLT_Y, (uint16_t)(int16_t)(loot[i].y * MAP_POS_UNITS + 0.5));
            e[MLT_TIER] = (uint8_t)loot[i].tier;
            e[MLT_CAT] = (uint8_t)loot[i].cat;
        }
        static uint8_t flight_bytes[MAP_FLIGHT_COUNT * MAP_FLIGHT_SIZE];
        memset(flight_bytes, 0, sizeof flight_bytes);
        for (int i = 0; i < nflight; ++i) {
            uint8_t *e = flight_bytes + i * MAP_FLIGHT_SIZE;
            le_wr16(e + MFL_X0, (uint16_t)(int16_t)lround(flights[i].x0 * 8.0));
            le_wr16(e + MFL_Z0, (uint16_t)(int16_t)lround(flights[i].z0 * 8.0));
            le_wr16(e + MFL_X1, (uint16_t)(int16_t)lround(flights[i].x1 * 8.0));
            le_wr16(e + MFL_Z1, (uint16_t)(int16_t)lround(flights[i].z1 * 8.0));
            le_wr16(e + MFL_ALT, (uint16_t)lround(flights[i].alt * 16.0));
            e[MFL_POIS] = (uint8_t)flights[i].pois;
        }
        static uint8_t land_bytes[MAP_LANDING_COUNT * MAP_LANDING_SIZE];
        memset(land_bytes, 0, sizeof land_bytes);
        for (int i = 0; i < nland; ++i) {
            uint8_t *e = land_bytes + i * MAP_LANDING_SIZE;
            le_wr16(e + MLD_X, (uint16_t)(lands[i].x * 16.0 + 0.5));
            le_wr16(e + MLD_Z, (uint16_t)(lands[i].z * 16.0 + 0.5));
            le_wr16(e + MLD_Y, (uint16_t)(int16_t)(lands[i].y * MAP_POS_UNITS + 0.5));
            e[MLD_SITE] = (uint8_t)lands[i].site;
        }
        static uint8_t door_bytes[MAP_MAX_DOORS * MAP_DOOR_SIZE];
        memset(door_bytes, 0, sizeof door_bytes);
        for (int i = 0; i < ndoors; ++i) {
            const DoorRec *d = &doors[i];
            uint8_t *e = door_bytes + i * MAP_DOOR_SIZE;
            le_wr32(e + MDR_HINGE_X, (uint32_t)(int32_t)(d->hx * MAP_POS_UNITS + (d->hx >= 0 ? 0.5 : -0.5)));
            le_wr32(e + MDR_HINGE_Z, (uint32_t)(int32_t)(d->hz * MAP_POS_UNITS + (d->hz >= 0 ? 0.5 : -0.5)));
            le_wr16(e + MDR_Y, (uint16_t)(int16_t)(d->y * MAP_POS_UNITS + 0.5));
            le_wr16(e + MDR_W, (uint16_t)(d->w * MAP_POS_UNITS + 0.5));
            le_wr16(e + MDR_H, (uint16_t)(d->h * MAP_POS_UNITS + 0.5));
            e[MDR_DIR_CLOSED] = (uint8_t)d->dir_closed;
            e[MDR_DIR_OPEN] = (uint8_t)d->dir_open;
            le_wr16(e + MDR_HOUSE, (uint16_t)d->house);
            le_wr16(e + MDR_COLL, (uint16_t)d->coll);
        }
        const OutSection sec[15] = {
            { MAPSEC_HEIGHTMAP, HM_N * HM_N, 2, HM_N * HM_N * 2, hm },
            { MAPSEC_CHUNKS, CHUNKS, MAP_CHUNK_ENTRY_SIZE, CHUNKS * MAP_CHUNK_ENTRY_SIZE, terrain.chunks },
            { MAPSEC_VB_TERRAIN, terrain.vb.size / MAP_VERTEX_STRIDE, MAP_VERTEX_STRIDE, terrain.vb.size, terrain.vb.p },
            { MAPSEC_IB_TERRAIN, terrain.ib.size / 2u, 2, terrain.ib.size, terrain.ib.p },
            { MAPSEC_SITES, (uint32_t)g_map.nsites, MAP_SITE_SIZE, (uint32_t)g_map.nsites * MAP_SITE_SIZE, sites },
            { MAPSEC_ROADS, road_pts, MAP_ROADPT_SIZE, roads.size, roads.p },
            { MAPSEC_APRON, apron_v, MAP_VERTEX_STRIDE, apron.size, apron.p },
            { MAPSEC_COLLIDERS, ncoll, MAP_COLLIDER_SIZE, coll.size, coll.p },
            { MAPSEC_GRID, nidx, 0, grid.size, grid.p },
            { MAPSEC_HOUSES, (uint32_t)g_map.nhouses, MAP_HOUSE_SIZE, (uint32_t)g_map.nhouses * MAP_HOUSE_SIZE, houses },
            { MAPSEC_DOORS, (uint32_t)ndoors, MAP_DOOR_SIZE, (uint32_t)ndoors * MAP_DOOR_SIZE, door_bytes },
            { MAPSEC_LOOT, (uint32_t)nloot, MAP_LOOT_SIZE, (uint32_t)nloot * MAP_LOOT_SIZE, loot_bytes },
            { MAPSEC_FLIGHT, (uint32_t)nflight, MAP_FLIGHT_SIZE, (uint32_t)nflight * MAP_FLIGHT_SIZE, flight_bytes },
            { MAPSEC_LANDING, (uint32_t)nland, MAP_LANDING_SIZE, (uint32_t)nland * MAP_LANDING_SIZE, land_bytes },
            { MAPSEC_STATS, (uint32_t)strlen(line), 1, (uint32_t)strlen(line), (const uint8_t *)line },
        };
        uint32_t crc = 0, size = 0;
        const int r = mapfile_write(MAPFILE_MAGIC, MAPFILE_VERSION, g_map.seed, sec, 15, out, &crc, &size);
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
