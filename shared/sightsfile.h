/*
 * Survive Royale - sights.bin format. One picture per gun of its iron sights
 * seen through the eye, hand-made by the user (2026-12-13; before that baked
 * 3D renders): cut out by tools/sights/cut_sights.py into design/sights/NN_name.png
 * and packed by tools/sights/pack_sights.py (no generation in the baker).
 *
 * Each picture is the WHOLE view (not mirrored, so sights may be asymmetric):
 * SIGHT_W x SIGHT_H RGBA8888 (straight alpha), top row first, covering the
 * screen in reference units x = SIGHT_REF_X0 .. SIGHT_REF_X1, y =
 * SIGHT_REF_Y0 .. 480, with the aim point at (427, 240). Same container as
 * map.bin (shared/mapfile.h); kept out of the map lock.
 *
 * v5 (user: smaller APK): pictures are stored as runs of non-zero pixels, so
 * the empty (fully transparent, all-zero) parts cost nothing. SIGSEC_INDEX:
 * SIGHT_COUNT records of SIGHT_INDEX_SIZE bytes (u32 offset, u32 size into
 * SIGSEC_RUNS). A picture is SIGHT_H rows; a row is u16 run count, then per
 * run u16 x, u16 length and length * 4 bytes RGBA. Every other pixel is 0.
 * The game rebuilds one picture when it is needed (weapon change).
 */
#ifndef SR_SIGHTSFILE_H
#define SR_SIGHTSFILE_H

#include "mapfile.h"

#define SIGHTSFILE_MAGIC    0x47495352u   /* "RSIG" read as little-endian u32 */
#define SIGHTSFILE_VERSION  5u   /* v2: + the two red-dot views (user after M28); v3: + the logo; v4: whole hand-made pictures; v5: run-length */

#define SIGHT_IRON_COUNT 11               /* iron sights: weapons, weapon_shapes.h order */
#define SIGHT_RD_RIFLE   11               /* red dot on a rail (rifles, SMGs, shotguns, LMG) */
#define SIGHT_RD_PISTOL  12               /* mini red dot on a pistol slide (VIPER 9, COBRA) */
#define SIGHT_LOGO       13               /* not a sight: the game's logo (start screen), badge in the top-left SIGHT_LOGO_PX square */
#define SIGHT_LOGO_PX    256
#define SIGHT_COUNT      14
#define SIGHT_W       512
#define SIGHT_H       512
#define SIGHT_BYTES   (SIGHT_W * SIGHT_H * 4)
#define SIGHT_REF_X0  203.0f              /* left edge (reference units) */
#define SIGHT_REF_X1  651.0f              /* right edge */
#define SIGHT_REF_Y0  40.0f               /* top edge; the bottom is 480 */

enum { SIGSEC_INDEX = 2, SIGSEC_RUNS = 3 };   /* v5 (SIGSEC_IMAGES = 1, raw pictures, retired) */
#define SIGHT_INDEX_SIZE 8

#endif /* SR_SIGHTSFILE_H */
