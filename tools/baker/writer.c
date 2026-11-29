/* Survive Royale baker - map.bin container writer (layout in shared/mapfile.h). */
#include <stdlib.h>
#include <string.h>

#include "baker.h"

static uint32_t align16(uint32_t v) { return (v + (MAPFILE_ALIGN - 1)) & ~(MAPFILE_ALIGN - 1); }

int mapfile_write(uint32_t magic, uint32_t version, uint64_t seed, const OutSection *sec, uint32_t nsec, const char *path,
                  uint32_t *out_crc, uint32_t *out_size)
{
    if (nsec == 0 || nsec > MAPFILE_MAX_SECTIONS) return 1;
    uint32_t off = align16(MAPFILE_HEADER_SIZE + nsec * MAPFILE_SECTION_SIZE);
    uint32_t offsets[MAPFILE_MAX_SECTIONS];
    for (uint32_t i = 0; i < nsec; ++i) { offsets[i] = off; off = align16(off + sec[i].size); }
    const uint32_t file_size = off;

    uint8_t *buf = (uint8_t *)calloc(1, file_size);      /* zero padding everywhere */
    if (!buf) return 1;
    for (uint32_t i = 0; i < nsec; ++i) {
        memcpy(buf + offsets[i], sec[i].data, sec[i].size);
        uint8_t *e = buf + MAPFILE_HEADER_SIZE + i * MAPFILE_SECTION_SIZE;
        le_wr32(e + MS_ID, sec[i].id);
        le_wr32(e + MS_OFFSET, offsets[i]);
        le_wr32(e + MS_SIZE, sec[i].size);
        le_wr32(e + MS_CRC, mapfile_crc32(0, sec[i].data, sec[i].size));
        le_wr32(e + MS_COUNT, sec[i].count);
        le_wr32(e + MS_STRIDE, sec[i].stride);
    }
    le_wr32(buf + MH_MAGIC, magic);
    le_wr32(buf + MH_VERSION, version);
    le_wr32(buf + MH_SEED_LO, (uint32_t)seed);
    le_wr32(buf + MH_SEED_HI, (uint32_t)(seed >> 32));
    le_wr32(buf + MH_MAP_SIZE_MM, MAP_SIZE_MM);
    le_wr32(buf + MH_HM_RES, MAP_HM_RES);
    le_wr32(buf + MH_CHUNK_COUNT, MAP_CHUNK_COUNT);
    le_wr32(buf + MH_GRID_COUNT, MAP_GRID_COUNT);
    le_wr32(buf + MH_SECTION_COUNT, nsec);
    le_wr32(buf + MH_SECTION_TABLE, MAPFILE_HEADER_SIZE);
    le_wr32(buf + MH_FILE_SIZE, file_size);
    le_wr32(buf + MH_FILE_CRC, mapfile_crc32(0, buf + MAPFILE_HEADER_SIZE, file_size - MAPFILE_HEADER_SIZE));
    le_wr32(buf + MH_HEADER_CRC, 0);
    le_wr32(buf + MH_HEADER_CRC, mapfile_crc32(0, buf, MAPFILE_HEADER_SIZE));

    FILE *f = fopen(path, "wb");
    if (!f) { free(buf); return 2; }
    const size_t wrote = fwrite(buf, 1, file_size, f);
    fclose(f);
    *out_crc = mapfile_crc32(0, buf, file_size);       /* whole-file CRC, for the lock file */
    *out_size = file_size;
    free(buf);
    return wrote == file_size ? 0 : 3;
}
