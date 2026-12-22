/* A Lua mod's sounds, played (n64/src/mod_sounds.c) as coopdx's functions for them ask (n64/src/mod_audio.c). */
#pragma once
#include <ultra64.h>
#include <stdbool.h>
#include "types.h"
#include "macros.h"
#include "audio/internal.h"

/* The sound player's channels past its banks' (SOUND_BANK_COUNT), which vanilla's leaves unused: a sound each */
#define MOD_SOUND_CHANNELS 3
#define MOD_SOUND_CHANNEL 13

/* A sound as it's played: the sound engine's instrument for it, by which its notes find its samples and codebook until
 * they've died away. The game's thread fills one that's free; from ready on it's the sound thread's until it's free. */
enum { MOD_SOUND_FREE, MOD_SOUND_READY, MOD_SOUND_STARTED, MOD_SOUND_PLAYING, MOD_SOUND_ENDING };
struct N64ModSound {
    struct { u32 start, end, count, pad; } ALIGNED8 loop; /* struct AdpcmLoop's, of one that doesn't */
    struct { s32 order, npredictors; s16 book[32]; } ALIGNED8 book;
    struct AudioBankSample sample;
    struct Instrument instrument, *instruments;
    const void *of; /* what plays it (its struct ModAudio) */
    f32 volume, pan;
    u16 ticks; /* its length in the sound player's */
    u32 started;
    volatile u8 state;
    volatile bool stop;
};
#define MOD_SOUNDS (2 * MOD_SOUND_CHANNELS) /* (one that ends while another has its channel) */
extern struct N64ModSound gN64ModSounds[MOD_SOUNDS];
extern volatile bool gN64ModSoundsOn; /* any that isn't free */

/* On the sound thread, each of the game's frames that has one (src/audio/external.c) */
void n64_mod_sounds_update(void);
/* Whether p is in one of them (its instrument, src/audio/seqplayer.c) */
bool n64_mod_sound_memory(const void *p);
