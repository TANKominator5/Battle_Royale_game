/* Survive Royale - map.bin loader + validator (see map.h). */
#include "world/map.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "config.h"
#include "platform/clock.h"
#include "platform/log.h"
#include "world/collide.h"

#define CHUNKS (MAP_CHUNK_COUNT * MAP_CHUNK_COUNT)

static uint16_t s_heights[MAP_HM_RES * MAP_HM_RES];   /* 526 KB, CPU-resident (collision, camera) */
static Collider s_colliders[MAP_MAX_COLLIDERS];        /* 320 KB */
static uint16_t s_grid_first[MAP_GRID_COUNT * MAP_GRID_COUNT], s_grid_count[MAP_GRID_COUNT * MAP_GRID_COUNT];
static uint16_t s_grid_idx[MAP_MAX_GRID_INDICES];
static float    s_block_max[WORLD_BLOCK_N * WORLD_BLOCK_N], s_block_slope[WORLD_BLOCK_N * WORLD_BLOCK_N];
static uint16_t s_rgrid_first[WORLD_RGRID_N * WORLD_RGRID_N], s_rgrid_count[WORLD_RGRID_N * WORLD_RGRID_N];
static uint16_t s_rgrid_idx[WORLD_RGRID_MAX_IDX];
static RayEntry s_rgrid_ent[WORLD_RGRID_MAX_IDX];         /* 16 B each */
static int16_t  s_coll_group[MAP_MAX_COLLIDERS];
static uint16_t s_group_first[MAP_MAX_HOUSES], s_group_count[MAP_MAX_HOUSES];
static float    s_group_box[MAP_MAX_HOUSES * 6];
static RayBlock s_rblock[WORLD_RBLOCK_MAX];
static uint16_t s_group_blk_first[MAP_MAX_HOUSES], s_group_blk_count[MAP_MAX_HOUSES];
static char s_reason[96];

static const char *fail(const char *fmt, uint32_t a, uint32_t b)
{
    snprintf(s_reason, sizeof s_reason, fmt, a, b);
    return s_reason;
}

typedef struct SecRef { uint32_t off, size, count, stride; } SecRef;

/* Finds section `id` in an already bounds-checked table. */
int container_find_section(const uint8_t *d, uint32_t id, uint32_t *off, uint32_t *size, uint32_t *count, uint32_t *stride)
{
    const uint32_t nsec = le_rd32(d + MH_SECTION_COUNT);
    for (uint32_t i = 0; i < nsec; ++i) {
        const uint8_t *e = d + MAPFILE_HEADER_SIZE + i * MAPFILE_SECTION_SIZE;
        if (le_rd32(e + MS_ID) != id) continue;
        *off = le_rd32(e + MS_OFFSET); *size = le_rd32(e + MS_SIZE);
        *count = le_rd32(e + MS_COUNT); *stride = le_rd32(e + MS_STRIDE);
        return 1;
    }
    return 0;
}

static int find_section(const uint8_t *d, uint32_t id, SecRef *out)
{
    const uint32_t nsec = le_rd32(d + MH_SECTION_COUNT);
    for (uint32_t i = 0; i < nsec; ++i) {
        const uint8_t *e = d + MAPFILE_HEADER_SIZE + i * MAPFILE_SECTION_SIZE;
        if (le_rd32(e + MS_ID) != id) continue;
        out->off = le_rd32(e + MS_OFFSET);
        out->size = le_rd32(e + MS_SIZE);
        out->count = le_rd32(e + MS_COUNT);
        out->stride = le_rd32(e + MS_STRIDE);
        return 1;
    }
    return 0;
}

static const char *check_lod(const uint8_t *e, int lod, const SecRef *vb, const SecRef *ib)
{
    const uint32_t vo = le_rd32(e + (lod ? MC_LOD1_VB : MC_LOD0_VB)), vc = le_rd32(e + (lod ? MC_LOD1_VCOUNT : MC_LOD0_VCOUNT));
    const uint32_t io = le_rd32(e + (lod ? MC_LOD1_IB : MC_LOD0_IB)), ic = le_rd32(e + (lod ? MC_LOD1_ICOUNT : MC_LOD0_ICOUNT));
    if (vc == 0 || vc > 65535u || vo % MAP_VERTEX_STRIDE != 0 || vo > vb->size || vc * MAP_VERTEX_STRIDE > vb->size - vo)
        return fail("chunk vertex range bad (offset %u, count %u)", vo, vc);
    if (ic == 0 || ic % 3u != 0 || io % 2u != 0 || io > ib->size || ic * 2u > ib->size - io)
        return fail("chunk index range bad (offset %u, count %u)", io, ic);
    return NULL;
}

const char *container_validate(const uint8_t *d, uint32_t len, uint32_t magic, uint32_t want_version)
{
    if (!d || len < MAPFILE_HEADER_SIZE) return fail("truncated header (%u bytes)", len, 0);
    if (le_rd32(d + MH_MAGIC) != magic) return fail("bad magic 0x%08X", le_rd32(d + MH_MAGIC), 0);
    const uint32_t version = le_rd32(d + MH_VERSION);
    if (version != want_version) return fail("unsupported version %u (need %u)", version, want_version);

    uint8_t hdr[MAPFILE_HEADER_SIZE];
    memcpy(hdr, d, sizeof hdr);
    le_wr32(hdr + MH_HEADER_CRC, 0);
    if (mapfile_crc32(0, hdr, sizeof hdr) != le_rd32(d + MH_HEADER_CRC)) return fail("header crc mismatch", 0, 0);

    const uint32_t file_size = le_rd32(d + MH_FILE_SIZE);
    if (file_size != len) return fail("size mismatch (header %u, file %u)", file_size, len);

    const uint32_t nsec = le_rd32(d + MH_SECTION_COUNT), table = le_rd32(d + MH_SECTION_TABLE);
    if (nsec == 0 || nsec > MAPFILE_MAX_SECTIONS || table != MAPFILE_HEADER_SIZE)
        return fail("bad section table (%u entries at %u)", nsec, table);
    const uint32_t table_end = table + nsec * MAPFILE_SECTION_SIZE;
    if (table_end > len) return fail("section table past end of file", 0, 0);

    if (mapfile_crc32(0, d + MAPFILE_HEADER_SIZE, len - MAPFILE_HEADER_SIZE) != le_rd32(d + MH_FILE_CRC))
        return fail("file crc mismatch", 0, 0);

    for (uint32_t i = 0; i < nsec; ++i) {
        const uint8_t *e = d + table + i * MAPFILE_SECTION_SIZE;
        const uint32_t id = le_rd32(e + MS_ID), off = le_rd32(e + MS_OFFSET), size = le_rd32(e + MS_SIZE);
        if (off % MAPFILE_ALIGN != 0 || off < table_end || off > len || size > len - off)
            return fail("section %u out of bounds (offset %u)", id, off);
    }
    return NULL;
}

/* Mesh section layout: u32 nv, u32 ni, nv * 12-byte vertices, ni u16 indices. */
static const char *check_mesh_section(const uint8_t *d, const SecRef *s)
{
    if (s->stride != MAP_VERTEX_STRIDE || s->size < 8u) return fail("mesh section malformed (stride %u, size %u)", s->stride, s->size);
    const uint32_t nv = le_rd32(d + s->off), ni = le_rd32(d + s->off + 4);
    if (nv != s->count || nv > 65535u || ni % 3u || (nv == 0) != (ni == 0) ||
        (uint64_t)8u + (uint64_t)nv * MAP_VERTEX_STRIDE + (uint64_t)ni * 2u > s->size)
        return fail("mesh counts bad (%u vertices, %u indices)", nv, ni);
    const uint8_t *ib = d + s->off + 8u + nv * MAP_VERTEX_STRIDE;
    for (uint32_t i = 0; i < ni; ++i)
        if (le_rd16(ib + i * 2u) >= nv) return fail("mesh index %u out of range (%u vertices)", le_rd16(ib + i * 2u), nv);
    return NULL;
}

const char *map_validate(const uint8_t *d, uint32_t len)
{
    const char *err = container_validate(d, len, MAPFILE_MAGIC, MAPFILE_VERSION);
    if (err) return err;
    if (le_rd32(d + MH_MAP_SIZE_MM) != MAP_SIZE_MM || le_rd32(d + MH_HM_RES) != MAP_HM_RES ||
        le_rd32(d + MH_CHUNK_COUNT) != MAP_CHUNK_COUNT || le_rd32(d + MH_GRID_COUNT) != MAP_GRID_COUNT)
        return fail("map constants mismatch", 0, 0);

    SecRef hm, ch, vb, ib;
    if (!find_section(d, MAPSEC_HEIGHTMAP, &hm) || hm.size != MAP_HM_RES * MAP_HM_RES * 2u)
        return fail("heightmap section missing or wrong size %u", hm.size, 0);
    if (!find_section(d, MAPSEC_CHUNKS, &ch) || ch.size != CHUNKS * MAP_CHUNK_ENTRY_SIZE)
        return fail("chunk table missing or wrong size", 0, 0);
    if (!find_section(d, MAPSEC_VB_TERRAIN, &vb) || vb.stride != MAP_VERTEX_STRIDE || vb.size % MAP_VERTEX_STRIDE)
        return fail("terrain vertex section missing or bad", 0, 0);
    if (!find_section(d, MAPSEC_IB_TERRAIN, &ib) || ib.stride != 2u || ib.size % 2u)
        return fail("terrain index section missing or bad", 0, 0);
    for (uint32_t c = 0; c < CHUNKS; ++c) {
        const uint8_t *e = d + ch.off + c * MAP_CHUNK_ENTRY_SIZE;
        const char *lod_err = check_lod(e, 0, &vb, &ib);
        if (!lod_err) lod_err = check_lod(e, 1, &vb, &ib);
        if (lod_err) return lod_err;
    }
    SecRef si, rd, ap;
    if (!find_section(d, MAPSEC_SITES, &si) || si.stride != MAP_SITE_SIZE || si.count > MAP_MAX_SITES ||
        si.size != si.count * MAP_SITE_SIZE)
        return fail("sites section missing or bad (%u sites)", si.count, 0);
    for (uint32_t i = 0; i < si.count; ++i) {
        const uint8_t *e = d + si.off + i * MAP_SITE_SIZE;
        const uint32_t type = e[MSI_TYPE];
        if ((type != MAP_SITE_TOWN && type != MAP_SITE_COMPOUND && type != MAP_SITE_FARM) || le_rd16(e + MSI_X) > 16000u ||
            le_rd16(e + MSI_Z) > 16000u)
            return fail("site %u bad (type %u)", i, type);
    }
    if (!find_section(d, MAPSEC_ROADS, &rd) || rd.stride != MAP_ROADPT_SIZE || rd.count > MAP_MAX_ROAD_POINTS ||
        rd.size != rd.count * MAP_ROADPT_SIZE)
        return fail("roads section missing or bad (%u points)", rd.count, 0);
    if (!find_section(d, MAPSEC_APRON, &ap)) return fail("apron section missing", 0, 0);
    const char *mesh_err = check_mesh_section(d, &ap);
    if (mesh_err) return mesh_err;

    SecRef cl, gr;
    if (!find_section(d, MAPSEC_COLLIDERS, &cl) || cl.stride != MAP_COLLIDER_SIZE || cl.count > MAP_MAX_COLLIDERS ||
        cl.size != cl.count * MAP_COLLIDER_SIZE)
        return fail("colliders section missing or bad (%u)", cl.count, 0);
    for (uint32_t i = 0; i < cl.count; ++i) {
        const uint8_t *e = d + cl.off + i * MAP_COLLIDER_SIZE;
        const int16_t x0 = (int16_t)le_rd16(e + MCL_MINX), y0 = (int16_t)le_rd16(e + MCL_MINY), z0 = (int16_t)le_rd16(e + MCL_MINZ);
        const int16_t x1 = (int16_t)le_rd16(e + MCL_MAXX), y1 = (int16_t)le_rd16(e + MCL_MAXY), z1 = (int16_t)le_rd16(e + MCL_MAXZ);
        const uint32_t type = e[MCL_TYPE];
        if ((type != MAP_COLL_BOX && type != MAP_COLL_CYL) || x0 > x1 || y0 > y1 || z0 > z1 ||
            (type == MAP_COLL_CYL && x1 - x0 != z1 - z0))
            return fail("collider %u bad (type %u)", i, type);
    }
    SecRef ho;
    if (!find_section(d, MAPSEC_HOUSES, &ho) || ho.stride != MAP_HOUSE_SIZE || ho.count > MAP_MAX_HOUSES ||
        ho.size != ho.count * MAP_HOUSE_SIZE)
        return fail("houses section missing or bad (%u)", ho.count, 0);
    for (uint32_t i = 0; i < ho.count; ++i) {
        const uint8_t *e = d + ho.off + i * MAP_HOUSE_SIZE;
        if (e[MHO_ROT] > 3u || e[MHO_TYPE] >= MAP_HOUSE_TYPES || e[MHO_SITE] >= si.count || le_rd16(e + MHO_X) > 16000u ||
            le_rd16(e + MHO_Z) > 16000u || e[MHO_HALF_W] == 0 || e[MHO_HALF_D] == 0)
            return fail("house %u bad (rot %u)", i, e[MHO_ROT]);
    }
    if (!find_section(d, MAPSEC_GRID, &gr) || gr.count > MAP_MAX_GRID_INDICES ||
        gr.size != MAP_GRID_HEADER_SIZE + gr.count * 2u)
        return fail("grid section missing or bad (%u indices)", gr.count, 0);
    for (uint32_t c = 0; c < MAP_GRID_COUNT * MAP_GRID_COUNT; ++c) {
        const uint32_t first = le_rd16(d + gr.off + c * 4u), n = le_rd16(d + gr.off + c * 4u + 2u);
        if (first + n > gr.count) return fail("grid cell %u range past the index list", c, 0);
    }
    for (uint32_t i = 0; i < gr.count; ++i)
        if (le_rd16(d + gr.off + MAP_GRID_HEADER_SIZE + i * 2u) >= cl.count)
            return fail("grid index %u >= %u colliders", le_rd16(d + gr.off + MAP_GRID_HEADER_SIZE + i * 2u), cl.count);
    SecRef dr;
    if (!find_section(d, MAPSEC_DOORS, &dr) || dr.stride != MAP_DOOR_SIZE || dr.count > MAP_MAX_DOORS ||
        dr.size != dr.count * MAP_DOOR_SIZE)
        return fail("doors section missing or bad (%u)", dr.count, 0);
    for (uint32_t i = 0; i < dr.count; ++i) {
        const uint8_t *e = d + dr.off + i * MAP_DOOR_SIZE;
        const uint32_t dc = e[MDR_DIR_CLOSED], dopen = e[MDR_DIR_OPEN], coll = le_rd16(e + MDR_COLL);
        if (dc > 3u || dopen > 3u || ((dc ^ dopen) & 1u) == 0 || le_rd16(e + MDR_HOUSE) >= ho.count || coll >= cl.count ||
            !(d[cl.off + coll * MAP_COLLIDER_SIZE + MCL_FLAGS] & MAP_COLL_DOOR) || le_rd16(e + MDR_W) == 0)
            return fail("door %u bad (collider %u)", i, coll);
    }
    SecRef lt;
    if (!find_section(d, MAPSEC_LOOT, &lt) || lt.stride != MAP_LOOT_SIZE || lt.count > MAP_MAX_LOOT ||
        lt.size != lt.count * MAP_LOOT_SIZE)
        return fail("loot section missing or bad (%u)", lt.count, 0);
    for (uint32_t i = 0; i < lt.count; ++i) {
        const uint8_t *e = d + lt.off + i * MAP_LOOT_SIZE;
        const uint32_t x = le_rd16(e + MLT_X), z = le_rd16(e + MLT_Z);
        if (e[MLT_TIER] < 1u || e[MLT_TIER] > 3u || e[MLT_CAT] >= MAP_LOOT_CAT_COUNT || x > 16000u || z > 16000u)
            return fail("loot point %u bad (tier %u)", i, e[MLT_TIER]);
    }
    SecRef fl;
    if (!find_section(d, MAPSEC_FLIGHT, &fl) || fl.stride != MAP_FLIGHT_SIZE || fl.count < 1 || fl.count > MAP_FLIGHT_COUNT ||
        fl.size != fl.count * MAP_FLIGHT_SIZE)
        return fail("flight section missing or bad (%u)", fl.count, 0);
    SecRef ld;
    if (!find_section(d, MAPSEC_LANDING, &ld) || ld.stride != MAP_LANDING_SIZE || ld.count < 20 || ld.count > MAP_LANDING_COUNT ||
        ld.size != ld.count * MAP_LANDING_SIZE)
        return fail("landing section missing or bad (%u)", ld.count, 0);
    for (uint32_t i = 0; i < ld.count; ++i) {
        const uint8_t *e = d + ld.off + i * MAP_LANDING_SIZE;
        if (le_rd16(e + MLD_X) > 16000u || le_rd16(e + MLD_Z) > 16000u) return fail("landing point %u bad", i, 0);
    }
    return NULL;
}

static void set_geometry(World *w, AAsset *a, const uint8_t *d)
{
    SecRef vb, ib, ap;
    find_section(d, MAPSEC_VB_TERRAIN, &vb);
    find_section(d, MAPSEC_IB_TERRAIN, &ib);
    find_section(d, MAPSEC_APRON, &ap);
    w->asset = a;
    w->vb = d + vb.off;
    w->vb_size = vb.size;
    w->ib = d + ib.off;
    w->ib_size = ib.size;
    w->apron_vcount = le_rd32(d + ap.off);
    w->apron_icount = le_rd32(d + ap.off + 4);
    w->apron_vb = d + ap.off + 8u;
    w->apron_ib = w->apron_vb + w->apron_vcount * MAP_VERTEX_STRIDE;
}

int world_load(World *w, AAssetManager *am, const char *name)
{
    memset(w, 0, sizeof *w);
    MapInfo *mi = &w->info;
    const int64_t t0 = clock_now_ns();

    AAsset *a = am ? AAssetManager_open(am, name, AASSET_MODE_BUFFER) : NULL;
    if (!a) {
        snprintf(mi->error, sizeof mi->error, "asset '%s' not found", name);
        LOGE("map: %s", mi->error);
        return 0;
    }
    const uint8_t *data = (const uint8_t *)AAsset_getBuffer(a);
    const off_t len = AAsset_getLength(a);
    mi->asset_allocated = AAsset_isAllocated(a);
    const int64_t t1 = clock_now_ns();

    const char *err = (data && len > 0 && len < 0x7FFFFFFF) ? map_validate(data, (uint32_t)len) : "bad asset";
    const int64_t t2 = clock_now_ns();
    if (err) {
        snprintf(mi->error, sizeof mi->error, "%s", err);
        LOGE("map: invalid %s: %s", name, err);
        AAsset_close(a);
        return 0;
    }

    /* CPU-resident copies: heightmap + chunk table. */
    SecRef hm, ch, st;
    find_section(data, MAPSEC_HEIGHTMAP, &hm);
    find_section(data, MAPSEC_CHUNKS, &ch);
    uint16_t lo = 0xFFFF, hi = 0;
    for (uint32_t i = 0; i < MAP_HM_RES * MAP_HM_RES; ++i) {
        const uint16_t v = le_rd16(data + hm.off + i * 2u);
        s_heights[i] = v;
        if (v < lo) lo = v;
        if (v > hi) hi = v;
    }
    for (uint32_t c = 0; c < CHUNKS; ++c) {
        const uint8_t *e = data + ch.off + c * MAP_CHUNK_ENTRY_SIZE;
        ChunkInfo *ci = &w->chunks[c];
        for (int lod = 0; lod < 2; ++lod) {
            ci->lod[lod].vb_offset = le_rd32(e + (lod ? MC_LOD1_VB : MC_LOD0_VB));
            ci->lod[lod].vcount = le_rd32(e + (lod ? MC_LOD1_VCOUNT : MC_LOD0_VCOUNT));
            ci->lod[lod].ib_offset = le_rd32(e + (lod ? MC_LOD1_IB : MC_LOD0_IB));
            ci->lod[lod].icount = le_rd32(e + (lod ? MC_LOD1_ICOUNT : MC_LOD0_ICOUNT));
        }
        ci->min_y = (float)(int32_t)le_rd32(e + MC_MIN_Y) / MAP_POS_UNITS;
        ci->max_y = (float)(int32_t)le_rd32(e + MC_MAX_Y) / MAP_POS_UNITS;
        ci->min_x = (float)(int32_t)le_rd32(e + MC_MIN_X) / MAP_POS_UNITS;
        ci->max_x = (float)(int32_t)le_rd32(e + MC_MAX_X) / MAP_POS_UNITS;
        ci->min_z = (float)(int32_t)le_rd32(e + MC_MIN_Z) / MAP_POS_UNITS;
        ci->max_z = (float)(int32_t)le_rd32(e + MC_MAX_Z) / MAP_POS_UNITS;
    }
    /* Colliders + grid (decoded once; CPU-resident). */
    {
        SecRef cl, gr;
        find_section(data, MAPSEC_COLLIDERS, &cl);
        find_section(data, MAPSEC_GRID, &gr);
        for (uint32_t i = 0; i < cl.count; ++i) {
            const uint8_t *e = data + cl.off + i * MAP_COLLIDER_SIZE;
            Collider *c = &s_colliders[i];
            c->x0 = (float)(int16_t)le_rd16(e + MCL_MINX) / MAP_COLL_UNITS;
            c->y0 = (float)(int16_t)le_rd16(e + MCL_MINY) / MAP_COLL_UNITS;
            c->z0 = (float)(int16_t)le_rd16(e + MCL_MINZ) / MAP_COLL_UNITS;
            c->x1 = (float)(int16_t)le_rd16(e + MCL_MAXX) / MAP_COLL_UNITS;
            c->y1 = (float)(int16_t)le_rd16(e + MCL_MAXY) / MAP_COLL_UNITS;
            c->z1 = (float)(int16_t)le_rd16(e + MCL_MAXZ) / MAP_COLL_UNITS;
            c->type = e[MCL_TYPE];
            c->flags = e[MCL_FLAGS];
            c->owner = le_rd16(e + MCL_OWNER);
            collider_finish(c);
            collider_mark_roof(c);                       /* flat roofs: land and walk on them (M21) */
        }
        for (uint32_t c = 0; c < MAP_GRID_COUNT * MAP_GRID_COUNT; ++c) {
            s_grid_first[c] = le_rd16(data + gr.off + c * 4u);
            s_grid_count[c] = le_rd16(data + gr.off + c * 4u + 2u);
        }
        for (uint32_t i = 0; i < gr.count; ++i) s_grid_idx[i] = le_rd16(data + gr.off + MAP_GRID_HEADER_SIZE + i * 2u);
        w->colliders = s_colliders;
        w->ncolliders = cl.count;
        w->grid_first = s_grid_first;
        w->grid_count = s_grid_count;
        w->grid_idx = s_grid_idx;
        w->grid_nidx = gr.count;
        /* Building groups: each building's colliders are one contiguous range (baker order);
         * door blockers name their door, which names the building. */
        SecRef hs, ds;
        find_section(data, MAPSEC_HOUSES, &hs);
        find_section(data, MAPSEC_DOORS, &ds);
        const int ngroups = (int)hs.count;
        for (int g = 0; g < ngroups; ++g) { s_group_first[g] = 0xFFFF; s_group_count[g] = 0; }
        for (uint32_t i = 0; i < cl.count; ++i) {
            const Collider *c = &s_colliders[i];
            int g = -1;
            if (c->owner != MAP_COLL_OWNER_NONE) {
                if (c->flags & MAP_COLL_DOOR) g = c->owner < ds.count ? le_rd16(data + ds.off + c->owner * MAP_DOOR_SIZE + MDR_HOUSE) : -1;
                else g = c->owner < (uint32_t)ngroups ? (int)c->owner : -1;
            }
            s_coll_group[i] = (int16_t)g;
            if (g < 0) continue;
            float *b = &s_group_box[g * 6];
            if (s_group_first[g] == 0xFFFF) {
                s_group_first[g] = (uint16_t)i;
                b[0] = c->x0; b[1] = c->y0; b[2] = c->z0; b[3] = c->x1; b[4] = c->y1; b[5] = c->z1;
            } else {
                if (c->x0 < b[0]) b[0] = c->x0;
                if (c->y0 < b[1]) b[1] = c->y0;
                if (c->z0 < b[2]) b[2] = c->z0;
                if (c->x1 > b[3]) b[3] = c->x1;
                if (c->y1 > b[4]) b[4] = c->y1;
                if (c->z1 > b[5]) b[5] = c->z1;
            }
            s_group_count[g] = (uint16_t)(i - s_group_first[g] + 1u);
        }
        /* A building whose range holds a foreign collider (should not happen with the
         * baker's order) is not grouped: its pieces are listed one by one instead. */
        for (int g = 0; g < ngroups; ++g) {
            if (!s_group_count[g]) continue;
            int contiguous = 1;
            for (uint32_t k = s_group_first[g]; k < (uint32_t)s_group_first[g] + s_group_count[g]; ++k)
                if (s_coll_group[k] != g) { contiguous = 0; break; }
            if (contiguous) continue;
            LOGE("map: building %d colliders not contiguous: not grouped", g);
            for (uint32_t k = 0; k < cl.count; ++k) if (s_coll_group[k] == g) s_coll_group[k] = -1;
            s_group_count[g] = 0;
            s_group_box[g * 6] = 1e9f; s_group_box[g * 6 + 3] = -1e9f;   /* empty box: never entered */
        }
        /* Fine ray grid derived from the baked colliders (acceleration data, not content). */
        if (collide_build_ray_grid(s_colliders, cl.count, s_coll_group, s_group_box, ngroups, s_rgrid_first, s_rgrid_count,
                                   s_rgrid_idx, s_rgrid_ent, WORLD_RGRID_MAX_IDX) < 0) {
            snprintf(mi->error, sizeof mi->error, "too many colliders for the ray grid");
            LOGE("map: %s", mi->error);
            AAsset_close(a);
            return 0;
        }
        w->rgrid_first = s_rgrid_first;
        w->rgrid_count = s_rgrid_count;
        w->rgrid_ent = s_rgrid_ent;
        w->group_first = s_group_first;
        w->group_count = s_group_count;
        w->group_box = s_group_box;
        if (collide_build_ray_blocks(s_colliders, s_group_first, s_group_count, ngroups, s_rblock, s_group_blk_first,
                                     s_group_blk_count, WORLD_RBLOCK_MAX) < 0) {
            snprintf(mi->error, sizeof mi->error, "too many building colliders for the ray blocks");
            LOGE("map: %s", mi->error);
            AAsset_close(a);
            return 0;
        }
        w->rblock = s_rblock;
        w->group_blk_first = s_group_blk_first;
        w->group_blk_count = s_group_blk_count;
    }

    /* Houses. */
    {
        SecRef ho;
        find_section(data, MAPSEC_HOUSES, &ho);
        w->nhouses = (int)ho.count;
        for (int i = 0; i < w->nhouses; ++i) {
            const uint8_t *e = data + ho.off + (uint32_t)i * MAP_HOUSE_SIZE;
            MapHouse *h = &w->houses[i];
            h->x = le_rd16(e + MHO_X) / 16.0f;
            h->z = le_rd16(e + MHO_Z) / 16.0f;
            h->y = (float)(int16_t)le_rd16(e + MHO_Y) / MAP_POS_UNITS;
            h->type = e[MHO_TYPE];
            h->rot = e[MHO_ROT];
            h->site = e[MHO_SITE];
            h->half_w = e[MHO_HALF_W] / 4.0f;
            h->half_d = e[MHO_HALF_D] / 4.0f;
            h->door_x = le_rd16(e + MHO_DOOR_X) / 16.0f;
            h->door_z = le_rd16(e + MHO_DOOR_Z) / 16.0f;
        }
    }

    /* Doors. */
    {
        SecRef dr;
        find_section(data, MAPSEC_DOORS, &dr);
        w->ndoors = (int)dr.count;
        for (int i = 0; i < w->ndoors; ++i) {
            const uint8_t *e = data + dr.off + (uint32_t)i * MAP_DOOR_SIZE;
            MapDoor *dd = &w->doors[i];
            dd->hx = (float)(int32_t)le_rd32(e + MDR_HINGE_X) / MAP_POS_UNITS;
            dd->hz = (float)(int32_t)le_rd32(e + MDR_HINGE_Z) / MAP_POS_UNITS;
            dd->y = (float)(int16_t)le_rd16(e + MDR_Y) / MAP_POS_UNITS;
            dd->w = le_rd16(e + MDR_W) / MAP_POS_UNITS;
            dd->h = le_rd16(e + MDR_H) / MAP_POS_UNITS;
            dd->dir_closed = e[MDR_DIR_CLOSED];
            dd->dir_open = e[MDR_DIR_OPEN];
            dd->house = le_rd16(e + MDR_HOUSE);
            dd->coll = le_rd16(e + MDR_COLL);
        }
    }

    /* Loot points (M16). */
    {
        SecRef lt;
        find_section(data, MAPSEC_LOOT, &lt);
        w->nloot = (int)lt.count;
        for (int i = 0; i < w->nloot; ++i) {
            const uint8_t *e = data + lt.off + (uint32_t)i * MAP_LOOT_SIZE;
            MapLoot *l = &w->loot[i];
            l->x = le_rd16(e + MLT_X) / 16.0f;
            l->z = le_rd16(e + MLT_Z) / 16.0f;
            l->y = (float)(int16_t)le_rd16(e + MLT_Y) / MAP_POS_UNITS;
            l->tier = e[MLT_TIER];
            l->cat = e[MLT_CAT];
        }
    }

    /* Bot landing points (M24). */
    {
        SecRef ld;
        find_section(data, MAPSEC_LANDING, &ld);
        w->nlanding = (int)ld.count;
        for (int i = 0; i < w->nlanding; ++i) {
            const uint8_t *e = data + ld.off + (uint32_t)i * MAP_LANDING_SIZE;
            w->landing[i].x = le_rd16(e + MLD_X) / 16.0f;
            w->landing[i].z = le_rd16(e + MLD_Z) / 16.0f;
            w->landing[i].y = (float)(int16_t)le_rd16(e + MLD_Y) / MAP_POS_UNITS;
            w->landing[i].site = e[MLD_SITE];
        }
    }

    /* Flight paths (M20). */
    {
        SecRef fl;
        find_section(data, MAPSEC_FLIGHT, &fl);
        w->nflight = (int)fl.count;
        for (int i = 0; i < w->nflight; ++i) {
            const uint8_t *e = data + fl.off + (uint32_t)i * MAP_FLIGHT_SIZE;
            MapFlight *f = &w->flight[i];
            f->x0 = (float)(int16_t)le_rd16(e + MFL_X0) / 8.0f;
            f->z0 = (float)(int16_t)le_rd16(e + MFL_Z0) / 8.0f;
            f->x1 = (float)(int16_t)le_rd16(e + MFL_X1) / 8.0f;
            f->z1 = (float)(int16_t)le_rd16(e + MFL_Z1) / 8.0f;
            f->alt = le_rd16(e + MFL_ALT) / 16.0f;
            f->pois = e[MFL_POIS];
        }
    }

    /* Sites, roads, water share, apron extent. */
    SecRef si, rd, ap;
    find_section(data, MAPSEC_SITES, &si);
    find_section(data, MAPSEC_ROADS, &rd);
    find_section(data, MAPSEC_APRON, &ap);
    w->nsites = (int)si.count;
    for (int i = 0; i < w->nsites; ++i) {
        const uint8_t *e = data + si.off + (uint32_t)i * MAP_SITE_SIZE;
        MapSite *s = &w->sites[i];
        s->x = le_rd16(e + MSI_X) / 16.0f;
        s->z = le_rd16(e + MSI_Z) / 16.0f;
        s->r = le_rd16(e + MSI_RADIUS) / 16.0f;
        s->y = (float)(int16_t)le_rd16(e + MSI_Y) / MAP_POS_UNITS;
        s->type = e[MSI_TYPE];
        if (s->type == MAP_SITE_TOWN) w->towns++;
    }
    w->road_points = rd.count;
    w->nroad_pts = (int)rd.count;
    for (uint32_t i = 0; i < rd.count; ++i) {
        const uint8_t *e = data + rd.off + i * MAP_ROADPT_SIZE;
        w->road_x[i] = le_rd16(e + MRP_X) / 16.0f;
        w->road_z[i] = le_rd16(e + MRP_Z) / 16.0f;
        w->road_id[i] = e[MRP_ROAD];
    }
    float road_m = 0.0f;
    for (uint32_t i = 1; i < rd.count; ++i) {
        const uint8_t *a0 = data + rd.off + (i - 1) * MAP_ROADPT_SIZE, *a1 = a0 + MAP_ROADPT_SIZE;
        if (a0[MRP_ROAD] != a1[MRP_ROAD]) continue;
        const float dx = ((float)le_rd16(a1 + MRP_X) - (float)le_rd16(a0 + MRP_X)) / 16.0f;
        const float dz = ((float)le_rd16(a1 + MRP_Z) - (float)le_rd16(a0 + MRP_Z)) / 16.0f;
        road_m += sqrtf(dx * dx + dz * dz);
    }
    w->road_km = road_m / 1000.0f;
    uint32_t wet = 0;
    const uint16_t sea = (uint16_t)(MAP_SEA_LEVEL_M * MAP_HEIGHT_UNITS);
    for (uint32_t i = 0; i < MAP_HM_RES * MAP_HM_RES; ++i) wet += s_heights[i] < sea;
    w->water_pct = 100.0f * (float)wet / (float)(MAP_HM_RES * MAP_HM_RES);
    const uint32_t anv = le_rd32(data + ap.off);
    w->apron_min[0] = w->apron_min[1] = 1e9f;
    w->apron_max[0] = w->apron_max[1] = -1e9f;
    for (uint32_t i = 0; i < anv; ++i) {
        const uint8_t *v = data + ap.off + 8u + i * MAP_VERTEX_STRIDE;
        const float x = (float)(int16_t)le_rd16(v) / MAP_APRON_UNITS, z = (float)(int16_t)le_rd16(v + 4) / MAP_APRON_UNITS;
        if (x < w->apron_min[0]) w->apron_min[0] = x;
        if (z < w->apron_min[1]) w->apron_min[1] = z;
        if (x > w->apron_max[0]) w->apron_max[0] = x;
        if (z > w->apron_max[1]) w->apron_max[1] = z;
    }
    if (find_section(data, MAPSEC_STATS, &st)) {
        uint32_t n = st.size < sizeof mi->stats - 1 ? st.size : (uint32_t)sizeof mi->stats - 1;
        memcpy(mi->stats, data + st.off, n);
        mi->stats[n] = '\0';
    }
    mi->seed = (uint64_t)le_rd32(data + MH_SEED_LO) | ((uint64_t)le_rd32(data + MH_SEED_HI) << 32);
    mi->version = le_rd32(data + MH_VERSION);
    mi->file_size = (uint32_t)len;
    mi->sections = le_rd32(data + MH_SECTION_COUNT);
    set_geometry(w, a, data);                         /* kept open for the GPU upload */
    const int64_t t3 = clock_now_ns();

    w->heights = s_heights;
    collide_block_max(s_heights, s_block_max, s_block_slope);
    w->block_max = s_block_max;
    w->block_slope = s_block_slope;
    mi->h_min_m = (float)lo / MAP_HEIGHT_UNITS;
    mi->h_max_m = (float)hi / MAP_HEIGHT_UNITS;
    mi->t_open_ms = ns_to_ms(t1 - t0);
    mi->t_validate_ms = ns_to_ms(t2 - t1);
    mi->t_copy_ms = ns_to_ms(t3 - t2);
    mi->t_total_ms = ns_to_ms(t3 - t0);
    mi->ok = 1;
    LOGI("map: %s v%u seed %llu, %u bytes, %u sections, heights %.2f..%.2f m, terrain VB %u B IB %u B | "
         "open %.1f ms, validate+crc %.1f ms, copy %.1f ms, total %.1f ms | asset %s",
         name, mi->version, (unsigned long long)mi->seed, mi->file_size, mi->sections, mi->h_min_m, mi->h_max_m,
         w->vb_size, w->ib_size, mi->t_open_ms, mi->t_validate_ms, mi->t_copy_ms, mi->t_total_ms,
         mi->asset_allocated ? "HEAP COPY (compressed in APK!)" : "mmapped (stored uncompressed)");
    LOGI("map stats: %s", mi->stats);
    return 1;
}

int world_geometry_acquire(World *w, AAssetManager *am, const char *name)
{
    if (w->asset) return 1;
    if (!w->info.ok) return 0;
    AAsset *a = AAssetManager_open(am, name, AASSET_MODE_BUFFER);
    if (!a) return 0;
    const uint8_t *data = (const uint8_t *)AAsset_getBuffer(a);
    const uint32_t len = (uint32_t)AAsset_getLength(a);
    /* Same APK as at load: a cheap header check is enough here. */
    if (!data || len != w->info.file_size || le_rd32(data + MH_MAGIC) != MAPFILE_MAGIC) {
        AAsset_close(a);
        LOGE("map: geometry reacquire failed");
        return 0;
    }
    set_geometry(w, a, data);
    return 1;
}

void world_geometry_release(World *w)
{
    if (w->asset) AAsset_close(w->asset);
    w->asset = NULL;
    w->vb = w->ib = NULL;
    w->vb_size = w->ib_size = 0;
    w->apron_vb = w->apron_ib = NULL;   /* counts stay: the renderer keeps its upload */
}

float world_height(const World *w, float x, float z)
{
    if (!w->heights) return 0.0f;
    const float step = 1000.0f / (float)(MAP_HM_RES - 1);
    float fx = x / step, fz = z / step;
    const float maxf = (float)(MAP_HM_RES - 1) - 0.001f;
    if (fx < 0.0f) fx = 0.0f;
    if (fz < 0.0f) fz = 0.0f;
    if (fx > maxf) fx = maxf;
    if (fz > maxf) fz = maxf;
    const int ix = (int)fx, iz = (int)fz;
    const float tx = fx - (float)ix, tz = fz - (float)iz;
    const uint16_t *r0 = &w->heights[iz * MAP_HM_RES + ix], *r1 = r0 + MAP_HM_RES;
    const float a = r0[0] + (r0[1] - r0[0]) * tx, b = r1[0] + (r1[1] - r1[0]) * tx;
    return (a + (b - a) * tz) / MAP_HEIGHT_UNITS;
}

/* ---- Dev self-test ----------------------------------------------------------- */

#if SR_DEV_TOOLS
static uint8_t s_scratch[25u << 20];  /* map.bin budget (25 MB): corruption-test copy, dev only, untouched until used */

static void reseal(uint8_t *d, uint32_t len)  /* recompute both CRCs after an edit */
{
    le_wr32(d + MH_FILE_CRC, mapfile_crc32(0, d + MAPFILE_HEADER_SIZE, len - MAPFILE_HEADER_SIZE));
    le_wr32(d + MH_HEADER_CRC, 0);
    le_wr32(d + MH_HEADER_CRC, mapfile_crc32(0, d, MAPFILE_HEADER_SIZE));
}

int map_selftest(AAssetManager *am, const char *name)
{
    AAsset *a = AAssetManager_open(am, name, AASSET_MODE_BUFFER);
    if (!a) { LOGE("map selftest: no asset"); return 1; }
    const uint32_t len = (uint32_t)AAsset_getLength(a);
    if (len > sizeof s_scratch) { AAsset_close(a); LOGE("map selftest: asset too big"); return 1; }
    const uint8_t *src = (const uint8_t *)AAsset_getBuffer(a);

    static const char *const names[9] = { "pristine", "flipped byte", "bad magic", "truncated by 1000 bytes",
                                          "version 99", "section offset past end", "chunk index range past IB",
                                          "apron index past vertices", "grid index past colliders" };
    int failures = 0;
    for (int c = 0; c < 9; ++c) {
        memcpy(s_scratch, src, len);
        uint32_t n = len;
        switch (c) {
        case 1: s_scratch[len / 2] ^= 0x40; break;
        case 2: s_scratch[0] ^= 0xFF; break;
        case 3: n = len - 1000; break;
        case 4: le_wr32(s_scratch + MH_VERSION, 99); break;
        case 5: le_wr32(s_scratch + MAPFILE_HEADER_SIZE + MS_OFFSET, len + 4096); reseal(s_scratch, len); break;
        case 6: {
            SecRef ch;
            find_section(s_scratch, MAPSEC_CHUNKS, &ch);
            le_wr32(s_scratch + ch.off + 255 * MAP_CHUNK_ENTRY_SIZE + MC_LOD1_IB, 0x7FFFFFF0u);
            reseal(s_scratch, len);
            break;
        }
        case 7: {
            SecRef ap;
            find_section(s_scratch, MAPSEC_APRON, &ap);
            const uint32_t nv = le_rd32(s_scratch + ap.off), ni = le_rd32(s_scratch + ap.off + 4);
            if (ni) le_wr16(s_scratch + ap.off + 8u + nv * MAP_VERTEX_STRIDE, (uint16_t)nv);
            else le_wr32(s_scratch + ap.off + 4, 3);   /* no apron: claim indices that are not there */
            reseal(s_scratch, len);
            break;
        }
        case 8: {
            SecRef cl, gr;
            find_section(s_scratch, MAPSEC_COLLIDERS, &cl);
            find_section(s_scratch, MAPSEC_GRID, &gr);
            if (gr.count) le_wr16(s_scratch + gr.off + MAP_GRID_HEADER_SIZE, (uint16_t)cl.count);
            else le_wr16(s_scratch + gr.off + 2u, 1);   /* empty grid: claim an index that is not there */
            reseal(s_scratch, len);
            break;
        }
        default: break;
        }
        const char *err = map_validate(s_scratch, n);
        const int pass = (c == 0) ? (err == NULL) : (err != NULL);
        if (!pass) ++failures;
        LOGI("map selftest %-26s -> %s : %s", names[c], err ? err : "valid", pass ? "PASS" : "FAIL");
    }
    AAsset_close(a);
    LOGI("map selftest: %d failure(s)", failures);
    return failures;
}
#else
int map_selftest(AAssetManager *am, const char *name) { (void)am; (void)name; return 0; }
#endif
