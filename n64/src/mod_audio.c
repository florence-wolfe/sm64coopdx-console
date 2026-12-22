/* coopdx's functions for a mod's own sounds (src/pc/lua/utils/smlua_audio_utils.c), for the console: paged. The app makes
 * each of the mod's sound/ files ADPCM, which stays in the cartridge (netplay/app/src/convert/sounds.rs), and the sound
 * engine plays it (n64/src/mod_sounds.c). A stream plays as a sample does, but once at a time and in no place: looping one
 * isn't done, nor its position or frequency. One with no samples here (too long, or a kind of file the app doesn't read) is
 * silent. */
#include <ultra64.h>
#include <stdlib.h>
#include <string.h>
#include "types.h"
#include "sm64.h"
#include "audio/external.h"
#include "audio/data.h"
#include "audio/load.h"
#include "audio/effects.h"
#include "engine/math_util.h"
#include "game/camera.h"
#include "pc/pc_main.h"
#include "pc/lua/smlua.h"
#include "pc/lua/utils/smlua_audio_utils.h"
#include "pc/lua/utils/smlua_misc_utils.h"
#include "laotmod.h"
#include "mod_assets.h"
#include "mod_sounds.h"

f32 sound_get_level_intensity(f32 distance); /* src/audio/external.c */
f32 get_sound_pan(f32 x, f32 z);

#define TICKS_PER_SECOND 96 /* the sound player's */

struct Sound {
    struct ModAudio audio;
    const struct laot_Sound *row;
    u32 rom; /* its samples' place */
    struct Sound *next;
};
static struct Sound *sSounds;

static bool audio_sanity_check(struct ModAudio *audio, bool isStream, const char *action) {
    if (!audio || !audio->loaded) {
        LOG_LUA_LINE("Tried to %s unloaded audio %s", action, audio ? (audio->isStream ? "stream" : "sample") : "(NULL)");
        return false;
    }
    if (isStream != audio->isStream) {
        LOG_LUA_LINE(isStream ? "Tried to %s a sample as a stream" : "Tried to %s a stream as a sample", action);
        return false;
    }
    return true;
}

static struct ModAudio *mod_sound_load(const char *filename, bool isStream) {
    u32 rom;
    const struct laot_Sound *row = n64_mod_sound(filename, &rom);
    if (row == NULL) {
        LOG_LUA_LINE("Could not find audio file: '%s'", filename);
        return NULL;
    }
    for (struct Sound *s = sSounds; s != NULL; s = s->next) {
        if (s->row != row) { continue; }
        if (s->audio.isStream != isStream) {
            LOG_LUA_LINE(isStream ? "Tried to load a stream, when a sample already exists for '%s'"
                                  : "Tried to load a sample, when a stream already exists for '%s'", filename);
            return NULL;
        }
        return &s->audio;
    }
    struct Sound *s = calloc(1, sizeof(struct Sound));
    if (s == NULL) {
        LOG_LUA_LINE("Could not allocate space for new mod audio!");
        return NULL;
    }
    s->audio.filepath = row->name;
    s->audio.isStream = isStream;
    s->audio.baseVolume = 1.0f;
    s->audio.volChannel = MOD_AUDIO_CHANNEL_MUSIC;
    s->audio.loaded = s->audio.alive = true;
    s->row = row;
    s->rom = rom;
    s->next = sSounds;
    sSounds = s;
    return &s->audio;
}

static void mod_sound_stop(struct ModAudio *audio) {
    for (u32 i = 0; i < MOD_SOUNDS; i++) {
        if (gN64ModSounds[i].of == audio) { gN64ModSounds[i].stop = true; }
    }
}

/* The note's volume for a sound whose louder side is `volume` as loud as its samples are, as coopdx plays it (the game's
 * own are at most .7: a side's, in the middle). With the script's velocity and the envelope below, 1 is 32632 of the 32767
 * that the sound engine has, past which it has none. */
static f32 note_volume(f32 volume, f32 pan) {
    s32 at = (s32) (pan * 127.5f) & 127; /* (note_set_vel_pan_reverb's) */
    f32 side = gSoundMode == SOUND_MODE_MONO ? .707f : MAX(gDefaultPanVolume[at], gDefaultPanVolume[127 - at]);
    return MIN(MAX(volume, 0.0f), 1.0f) / side;
}

static void mod_sound_play(struct ModAudio *audio, f32 volume, f32 pan) {
    const struct laot_Sound *row = ((struct Sound *) audio)->row;
    struct N64ModSound *s = NULL;
    for (u32 i = 0; i < MOD_SOUNDS && s == NULL; i++) {
        if (gN64ModSounds[i].state == MOD_SOUND_FREE) { s = &gN64ModSounds[i]; }
    }
    if (s == NULL || row->size == 0) { return; } /* (as many as there are dying away; or silent) */
    static struct AdsrEnvelope sEnvelope[] = { { 1, 32700 }, { ADSR_HANG, 0 } };
    s->loop.end = row->samples;
    s->book.order = 2;
    s->book.npredictors = 2;
    memcpy(s->book.book, row->book, sizeof(s->book.book));
    s->sample = (struct AudioBankSample) { .loaded = 1, .sampleAddr = (u8 *) ((struct Sound *) audio)->rom,
                                           .loop = (struct AdpcmLoop *) &s->loop, .book = (struct AdpcmBook *) &s->book, .sampleSize = row->size };
    s->instrument = (struct Instrument) { .loaded = 1, .normalRangeHi = 127, .releaseRate = 208, .envelope = sEnvelope,
                                          .normalNotesSound = { &s->sample, row->rate / 32000.0f } };
    s->instruments = &s->instrument;
    osWritebackDCache(s, sizeof(*s)); /* for the RSP, which reads the codebook */
    s->of = audio;
    s->volume = note_volume(volume, pan);
    s->pan = pan;
    s->ticks = MIN(0x7FFF, row->samples * (u64) TICKS_PER_SECOND / row->rate + 2);
    s->stop = false;
    __asm__ volatile("" ::: "memory"); /* (the sound thread takes it from here) */
    s->state = MOD_SOUND_READY;
    gN64ModSoundsOn = true;
}

/* ---- samples ---- */

struct ModAudio *audio_sample_load(const char *filename) { return mod_sound_load(filename, false); }

void audio_sample_stop(struct ModAudio *audio) {
    if (audio_sanity_check(audio, false, "stop")) { mod_sound_stop(audio); }
}

void audio_sample_play(struct ModAudio *audio, Vec3f position, f32 volume) {
    if (!audio_sanity_check(audio, false, "play")) { return; }
    f32 dist = 0, pan = 0.5f;
    if (gCamera) {
        Vec3f d;
        vec3f_dif(d, position, gCamera->pos);
        dist = vec3f_length(d);
        f32 x = position[0] * gCamera->mtx[0][0] + position[1] * gCamera->mtx[1][0] + position[2] * gCamera->mtx[2][0] + gCamera->mtx[3][0];
        f32 z = position[0] * gCamera->mtx[0][2] + position[1] * gCamera->mtx[1][2] + position[2] * gCamera->mtx[2][2] + gCamera->mtx[3][2];
        pan = get_sound_pan(x * 10, z * 10);
    }
    mod_sound_play(audio, volume * sound_get_level_intensity(dist), pan);
}

/* ---- streams ---- */

struct ModAudio *audio_stream_load(const char *filename) { return mod_sound_load(filename, true); }

/* its volume by its channel's setting: the sound player has the sound effects' (audio_custom_update_volume) */
static f32 stream_volume(struct ModAudio *audio) {
    u8 of = audio->volChannel == MOD_AUDIO_CHANNEL_MUSIC ? gLuaVolumeLevel : audio->volChannel == MOD_AUDIO_CHANNEL_ENV ? gLuaVolumeEnv
          : audio->volChannel == MOD_AUDIO_CHANNEL_SFX ? gLuaVolumeSfx : 127;
    return gLuaVolumeSfx == 0 ? 0 : audio->baseVolume * of / gLuaVolumeSfx;
}

static void stream_volume_changed(struct ModAudio *audio) {
    for (u32 i = 0; i < MOD_SOUNDS; i++) {
        if (gN64ModSounds[i].of == audio) { gN64ModSounds[i].volume = note_volume(stream_volume(audio), 0.5f); }
    }
}

void audio_stream_stop(struct ModAudio *audio) {
    if (audio_sanity_check(audio, true, "stop")) { mod_sound_stop(audio); }
}

void audio_stream_play(struct ModAudio *audio, bool restart, f32 volume) {
    if (!audio_sanity_check(audio, true, "play")) { return; }
    audio->baseVolume = volume;
    bool playing = false;
    for (u32 i = 0; i < MOD_SOUNDS; i++) {
        struct N64ModSound *s = &gN64ModSounds[i];
        playing |= s->of == audio && !s->stop && s->state != MOD_SOUND_FREE && s->state != MOD_SOUND_ENDING;
    }
    if (playing && !restart) {
        stream_volume_changed(audio);
        return;
    }
    mod_sound_stop(audio);
    mod_sound_play(audio, stream_volume(audio), 0.5f);
}

void audio_stream_set_volume(struct ModAudio *audio, f32 volume) {
    if (!audio_sanity_check(audio, true, "set stream volume for")) { return; }
    audio->baseVolume = volume;
    stream_volume_changed(audio);
}

void audio_stream_set_volume_channel(struct ModAudio *audio, u8 channel) {
    if (!audio_sanity_check(audio, true, "set stream volume channel for")) { return; }
    if (channel > MOD_AUDIO_CHANNEL_ENV) {
        LOG_LUA_LINE("Tried to set volume channel to invalid value: %d", channel);
        return;
    }
    audio->volChannel = channel;
    stream_volume_changed(audio);
}

void audio_stream_set_looping(struct ModAudio *audio, UNUSED bool looping) {
    audio_sanity_check(audio, true, "set stream looping for");
}

void audio_stream_set_loop_points(struct ModAudio *audio, UNUSED s64 loopStart, UNUSED s64 loopEnd) {
    audio_sanity_check(audio, true, "set stream loop points for");
}

/* Lua stopped */
void smlua_audio_custom_deinit(void) {
    for (u32 i = 0; i < MOD_SOUNDS; i++) { gN64ModSounds[i].stop = true; }
    while (sSounds != NULL) {
        struct Sound *s = sSounds;
        sSounds = s->next;
        free(s);
    }
}
