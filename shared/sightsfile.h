/*
 * Survive Royale - sights.bin format (user after M22b: realistic iron
 * sights). One baked picture per gun of its iron sights seen through the eye:
 * rendered offline by tools/baker (--sights-out) from own 3D designs (signed
 * distance fields: lit metal / polymer / wood, soft shadows, ambient
 * occlusion, depth of field - rear sight soft, front sight sharp).
 *
 * Each picture is the LEFT half of a symmetric view (the game mirrors it):
 * SIGHT_W x SIGHT_H RGBA8888 (straight alpha), covering the screen in
 * reference units x = SIGHT_REF_X0 .. 427 (the centre line), y =
 * SIGHT_REF_Y0 .. 480, with the aim point at (427, 240). Same container as
 * map.bin (shared/mapfile.h); kept out of the map lock.
 */
#ifndef SR_SIGHTSFILE_H
#define SR_SIGHTSFILE_H

#include "mapfile.h"

#define SIGHTSFILE_MAGIC    0x47495352u   /* "RSIG" read as little-endian u32 */
#define SIGHTSFILE_VERSION  3u   /* v2: + the two red-dot views (user after M28); v3: + the logo */

#define SIGHT_IRON_COUNT 11               /* iron sights: weapons, weapon_shapes.h order */
#define SIGHT_RD_RIFLE   11               /* red dot on a rail (rifles, SMGs, shotguns, LMG) */
#define SIGHT_RD_PISTOL  12               /* mini red dot on a pistol slide (VIPER 9, COBRA) */
#define SIGHT_LOGO       13               /* not a sight: the game's logo (start screen), badge in the top 256 x 256 */
#define SIGHT_COUNT      14
#define SIGHT_W       256
#define SIGHT_H       512
#define SIGHT_BYTES   (SIGHT_W * SIGHT_H * 4)
#define SIGHT_REF_X0  203.0f              /* left edge (reference units); the right edge is the centre 427 */
#define SIGHT_REF_Y0  40.0f               /* top edge; the bottom is 480 */
#define SIGHT_FOV_DEG 46.0f               /* vertical field of view the pictures are rendered with */

enum { SIGSEC_IMAGES = 1 };               /* SIGHT_COUNT records of SIGHT_BYTES */

#endif /* SR_SIGHTSFILE_H */
