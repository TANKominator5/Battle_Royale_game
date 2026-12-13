/*
 * Survive Royale - sounds.bin format (M30, optional OpenSL ES audio).
 * Every sound is synthesised offline by tools/baker (--sounds-out) from own
 * recipes (filtered noise, damped resonances, envelopes); the game only
 * plays them back. Mono 16-bit PCM at SND_RATE. Same container as map.bin
 * (shared/mapfile.h); kept out of the map lock.
 */
#ifndef SR_SOUNDSFILE_H
#define SR_SOUNDSFILE_H

#include "mapfile.h"

#define SOUNDSFILE_MAGIC    0x444E5352u   /* "RSND" read as little-endian u32 */
#define SOUNDSFILE_VERSION  2u   /* v2 (user): one reload sound per gun */
#define SND_RATE            22050

/* SNDSEC_TABLE: SND_COUNT records of SND_REC_BYTES:
 *   u32 first sample (index into SNDSEC_PCM), u32 frames, u8 loop, u8 pad[3]
 * SNDSEC_PCM: int16 samples, little-endian. */
enum { SNDSEC_TABLE = 1, SNDSEC_PCM = 2 };
#define SND_REC_BYTES 12

typedef enum SoundId {
    /* gunshots, weapon_shapes.h order (item ITEM_* - 1) */
    SND_SHOT_VIPER = 0, SND_SHOT_COBRA, SND_SHOT_HORNET, SND_SHOT_MAMBA, SND_SHOT_RAPTOR, SND_SHOT_FALCON,
    SND_SHOT_HAWK, SND_SHOT_GRIZZLY, SND_SHOT_BULLDOG, SND_SHOT_JACKAL, SND_SHOT_LONGBOW,
    SND_FAR_LIGHT, SND_FAR_MEDIUM, SND_FAR_HEAVY,        /* distant shots: pistols/SMGs, rifles, shotguns/LMG/sniper */
    SND_DRY,
    SND_RELOAD_VIPER, SND_RELOAD_COBRA, SND_RELOAD_HORNET, SND_RELOAD_MAMBA, SND_RELOAD_RAPTOR, SND_RELOAD_FALCON,
    SND_RELOAD_HAWK, SND_RELOAD_GRIZZLY, SND_RELOAD_BULLDOG, SND_RELOAD_JACKAL, SND_RELOAD_LONGBOW,   /* gun order */
    SND_EQUIP_GUN,
    SND_IMPACT_DIRT, SND_IMPACT_HARD, SND_WHIZ,
    SND_HURT, SND_HITMARK, SND_HEADSHOT, SND_KILL,
    SND_STEP_GRASS1, SND_STEP_GRASS2, SND_STEP_GRASS3, SND_STEP_FLOOR1, SND_STEP_FLOOR2, SND_LAND,
    SND_HELI_LOOP, SND_WIND_LOOP, SND_CHUTE_OPEN,
    SND_PICKUP, SND_GEAR, SND_DOOR, SND_BANDAGE, SND_SYRINGE,
    SND_UI, SND_DEATH, SND_WIN,
    SND_COUNT
} SoundId;

#endif /* SR_SOUNDSFILE_H */
