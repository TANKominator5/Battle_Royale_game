/*
 * Survive Royale - actors.bin format (M15): the soldier. Same container as
 * map.bin (shared/mapfile.h) with its own magic, baked by tools/baker
 * (--actors-out). Kept out of props.bin so the locked map files stay
 * byte-identical (config/map_lock.txt).
 *
 * The soldier is rigid parts on a skeleton: every vertex names its part
 * (int16 w of the 12-byte world vertex), the game sends one 3x4 matrix per
 * part (P1 shader). Rest pose: feet at the origin, +Y up, facing -Z, arms
 * hanging. Units: ACTORS_MESH_UNITS per metre. Lighting is baked into the
 * vertex colours (no live sun, user 2026-12-06); gear parts (helmet, vest,
 * backpack) are baked light grey and tinted per level at runtime.
 */
#ifndef SR_ACTORSFILE_H
#define SR_ACTORSFILE_H

#include "mapfile.h"

#define ACTORSFILE_MAGIC    0x43414252u   /* "RBAC" read as little-endian u32 */
#define ACTORSFILE_VERSION  4u            /* v2 (M20): + helicopter; v3 (M21): + parachute; v4: parachute parts 0/1 */
#define ACTORS_MESH_UNITS   1024.0f

enum ActorsSectionId {
    ACTSEC_SKELETON   = 1,  /* ACT_PART_COUNT records of ACT_BONE_SIZE bytes */
    ACTSEC_SOLDIER_L0 = 2,  /* meshes: u32 vcount, u32 icount, vertices, u16 indices */
    ACTSEC_SOLDIER_L1 = 3,
    ACTSEC_SOLDIER_L2 = 4,
    ACTSEC_HELI       = 5,  /* helicopter (M20): parts ACT_HELI_* */
    ACTSEC_CHUTE      = 6   /* parachute (M21): part 0 canopy + upper line ends, part 1 lower line ends +
                             * risers (v4); drawn two-sided */
};

/* Helicopter parts and rotor axes (rest pose, metres; facing -Z). */
enum { ACT_HELI_BODY = 0, ACT_HELI_ROTOR = 1, ACT_HELI_TAIL = 2 };
#define ACT_HELI_ROTOR_X   0.0f      /* main rotor: vertical axis through here */
#define ACT_HELI_ROTOR_Z   0.0f
#define ACT_HELI_TAIL_Y    2.20f     /* tail rotor: axis along x through (y, z) */
#define ACT_HELI_TAIL_Z    6.15f
/* Parachute: the lines meet at the shoulders; the canopy unfolds (scales) from there. */
#define ACT_CHUTE_ANCHOR_Y 1.45f

/* Parts (frozen order). Parent always has a lower index. */
enum ActorPart {
    ACT_PELVIS = 0, ACT_CHEST, ACT_HEAD, ACT_HELMET, ACT_VEST, ACT_PACK,
    ACT_UARM_L, ACT_FARM_L, ACT_UARM_R, ACT_FARM_R,
    ACT_THIGH_L, ACT_SHIN_L, ACT_THIGH_R, ACT_SHIN_R,
    ACT_RIFLE, ACT_SHADOW,
    ACT_PART_COUNT
};

/* Skeleton record: pivot in rest-pose model units, parent (0xFF = root). */
#define ACT_BONE_SIZE   8
#define ABN_PIVOT_X     0   /* int16 */
#define ABN_PIVOT_Y     2
#define ABN_PIVOT_Z     4
#define ABN_PARENT      6   /* u8 */
#define ABN_FLAGS       7   /* u8, reserved */

#endif /* SR_ACTORSFILE_H */
