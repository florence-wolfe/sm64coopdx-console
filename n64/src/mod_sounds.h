/* A Lua mod's sounds and music, played (n64/src/mod_sounds.c) as coopdx's functions for them ask (n64/src/mod_audio.c). */
#pragma once
#include <ultra64.h>
#include <stdbool.h>
#include "types.h"
#include "macros.h"
#include "audio/internal.h"

/* The sound player's channels past its banks' (SOUND_BANK_COUNT), which vanilla's leaves unused: a sound each */
#define MOD_SOUND_CHANNELS 3
#define MOD_SOUND_CHANNEL 13

/* struct AdpcmLoop: at `end` a sound goes on from `start`, if count isn't 0, whose 16 samples (those it's among) are in
 * `state`. The sound engine goes on by one from anywhere else too, with the samples there in it. */
struct N64ModLoop { u32 start, end, count, pad; s16 state[16]; } ALIGNED8;

/* A sound as it's played: the sound engine's instrument for it, by which its notes find its samples and codebook until
 * they've died away. The game's thread fills one that's free; from ready on it's the sound thread's until it's free, which
 * does what the game's asks of it meanwhile (its loop, where it goes on from) before the next sound it makes. */
enum { MOD_SOUND_FREE, MOD_SOUND_READY, MOD_SOUND_STARTED, MOD_SOUND_PLAYING, MOD_SOUND_ENDING };
struct N64ModSound {
    struct N64ModLoop loop[2]; /* its left side's, or all it has, and a stereo one's right side's, as each of these */
    struct { s32 order, npredictors; s16 book[32]; } ALIGNED8 book;
    struct AudioBankSample sample[2];
    struct Instrument instrument[2], *instruments[2];
    const void *of; /* what plays it (its struct ModAudio) */
    f32 volume, pan, pitch;
    u8 sides;    /* 2: it's stereo, a layer of its channel's for each side */
    bool apart;  /* its left side's left and its right side's right, not both at its pan */
    bool stream; /* it keeps its channel before any sample */
    u32 samples, loopStart, loopEnd; /* how many it has, and where it goes round (loopEnd 0: it doesn't) */
    volatile bool loopChanged;
    volatile s32 seek; /* the sample it goes on from next; -1: none */
    volatile u32 position; /* the sample it's at */
    u32 started;
    volatile u8 state;
    volatile bool stop;
};
#define MOD_SOUNDS (2 * MOD_SOUND_CHANNELS) /* (one that ends while another has its channel) */
extern struct N64ModSound gN64ModSounds[MOD_SOUNDS];
extern volatile bool gN64ModSoundsOn; /* any that isn't free */

/* On the sound thread, each of the game's frames that has one (src/audio/external.c) */
void n64_mod_sounds_update(void);

/* What each sequence player plays of a mod's music, in the heap: its sequence, and what that uses of its bank (none: it
 * plays the game's own). The game's thread changes it, the sound thread waiting (n64/src/mod_audio.c). */
struct N64ModMusic { u8 *sequence, *bank; u32 bankSize; };
extern struct N64ModMusic gN64ModMusic[SEQUENCE_PLAYERS];
extern bool gN64ModMusicOn; /* a mod has given some, or some plays */
/* its bank's place in the bank table, past the sounds' (src/audio/load.c) */
#define MOD_MUSIC_BANK(player) (gAlCtlHeader->seqCount + 1 + MOD_SOUND_CHANNELS + (player))
/* A sequence for a player to start, as a mod has given it (src/audio/load.c); false: the game's own. What the player
 * played of a mod's is gone. (Paged: called long.) */
bool n64_mod_music_load(u32 player, u32 seqId) __attribute__((long_call));

/* Whether p is in one of a mod's sounds or its music's bank (its instrument, src/audio/seqplayer.c) */
bool n64_mod_sound_memory(const void *p);
