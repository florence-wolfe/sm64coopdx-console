/* coopdx's functions for a mod's own sounds and music (src/pc/lua/utils/smlua_audio_utils.c), for the console: paged. The app makes
 * each of the mod's sound/ files ADPCM, which stays in the cartridge (netplay/app/src/convert/sounds.rs), and the sound
 * engine plays it (n64/src/mod_sounds.c). A stream, a whole song maybe, plays as a sample does, but once at a time and in no
 * place, and it can go round, go on from anywhere and play faster or slower. One with no samples here (a kind of file the app
 * doesn't read, or no room for it) is silent.
 * A sequence (.m64) is in the cartridge as its file is, and read into the heap as it starts, with the instruments it uses of
 * its bank (Flood's 140: 11 KB in the middle, 34 the most). */
#include <ultra64.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "types.h"
#include "sm64.h"
#include "seq_ids.h"
#include "audio/external.h"
#include "audio/data.h"
#include "audio/load.h"
#include "audio/effects.h"
#include "audio/heap.h"
#include "audio/seqplayer.h"
#include "engine/math_util.h"
#include "game/area.h"
#include "game/camera.h"
#include "game/sound_init.h"
#include "pc/pc_main.h"
#include "pc/lua/smlua.h"
#include "pc/lua/utils/smlua_audio_utils.h"
#include "pc/lua/utils/smlua_misc_utils.h"
#include "laotmod.h"
#include "characters.h"
#include "mod_assets.h"
#include "mod_sounds.h"

f32 sound_get_level_intensity(f32 distance); /* src/audio/external.c */
f32 get_sound_pan(f32 x, f32 z);

struct Sound {
    struct ModAudio audio;
    const struct laot_Sound *row;
    u32 rom; /* its samples' place */
    f32 pitch; /* a stream's, as the rest: how fast it plays, */
    bool looping;
    u32 loopStart, loopEnd; /* where it goes round, */
    u32 position; /* and the sample it stopped at */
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
    s->pitch = 1.0f;
    s->loopEnd = row->samples;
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

/* And a stereo one's, each side of it a note: a stream's has a side of the sound to itself; else, and in mono, they're both heard
 * together, half as loud each. */
static f32 sound_volume(const struct laot_Sound *row, bool isStream, f32 volume, f32 pan) {
    return row->right == 0 ? note_volume(volume, pan) : isStream && gSoundMode != SOUND_MODE_MONO ? note_volume(volume, 0.0f) : note_volume(volume, pan) / 2;
}

static void mod_sound_play(struct ModAudio *audio, f32 volume, f32 pan) {
    const struct Sound *sound = (const struct Sound *) audio;
    const struct laot_Sound *row = sound->row;
    struct N64ModSound *s = NULL;
    for (u32 i = 0; i < MOD_SOUNDS && s == NULL; i++) {
        if (gN64ModSounds[i].state == MOD_SOUND_FREE) { s = &gN64ModSounds[i]; }
    }
    if (s == NULL || row->size == 0) { return; } /* (as many as there are dying away; or silent) */
    static struct AdsrEnvelope sEnvelope[] = { { 1, 32700 }, { ADSR_HANG, 0 } };
    s->book.order = 2;
    s->book.npredictors = 2;
    memcpy(s->book.book, row->book, sizeof(s->book.book));
    s->sides = row->right != 0 ? 2 : 1;
    s->apart = s->sides == 2 && audio->isStream;
    for (u32 k = 0; k < s->sides; k++) {
        s->loop[k] = (struct N64ModLoop) { .end = row->samples };
        s->sample[k] = (struct AudioBankSample) { .loaded = 1, .sampleAddr = (u8 *) sound->rom + k * row->right, .loop = (struct AdpcmLoop *) &s->loop[k],
                                                  .book = (struct AdpcmBook *) &s->book, .sampleSize = row->size };
        s->instrument[k] = (struct Instrument) { .loaded = 1, .normalRangeHi = 127, .releaseRate = 208, .envelope = sEnvelope,
                                                 .normalNotesSound = { &s->sample[k], row->rate / 32000.0f } };
        s->instruments[k] = &s->instrument[k];
    }
    osWritebackDCache(s, sizeof(*s)); /* for the RSP, which reads the codebook */
    s->of = audio;
    s->volume = sound_volume(row, audio->isStream, volume, pan);
    s->pan = pan;
    s->pitch = sound->pitch;
    s->stream = audio->isStream;
    s->samples = row->samples;
    s->loopStart = sound->loopStart;
    s->loopEnd = sound->looping ? sound->loopEnd : 0;
    s->loopChanged = sound->looping;
    s->seek = -1;
    s->position = 0;
    s->stop = false;
    __asm__ volatile("" ::: "memory"); /* (the sound thread takes it from here) */
    s->state = MOD_SOUND_READY;
    gN64ModSoundsOn = true;
}

/* loaded anew, it's the same one */
static void mod_sound_destroy(struct ModAudio *audio) {
    struct Sound **at = &sSounds;
    mod_sound_stop(audio);
    while (*at != NULL && &(*at)->audio != audio) { at = &(*at)->next; }
    struct Sound *s = *at;
    if (s == NULL) { return; }
    *at = s->next;
    smlua_cobject_invalidate(audio, LOT_MODAUDIO);
    free(s);
}

/* ---- samples ---- */

struct ModAudio *audio_sample_load(const char *filename) { return mod_sound_load(filename, false); }

void audio_sample_destroy(struct ModAudio *audio) {
    if (audio_sanity_check(audio, false, "destroy")) { mod_sound_destroy(audio); }
}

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
        if (gN64ModSounds[i].of == audio) { gN64ModSounds[i].volume = sound_volume(((struct Sound *) audio)->row, true, stream_volume(audio), 0.5f); }
    }
}

/* what plays it, if anything does */
static struct N64ModSound *stream_playing(const struct ModAudio *audio) {
    for (u32 i = 0; i < MOD_SOUNDS; i++) {
        struct N64ModSound *s = &gN64ModSounds[i];
        if (s->of == audio && !s->stop && s->state != MOD_SOUND_FREE && s->state != MOD_SOUND_ENDING) { return s; }
    }
    return NULL;
}

/* the sample it's at, or stopped at */
static u32 stream_position(const struct ModAudio *audio) {
    const struct N64ModSound *s = stream_playing(audio);
    s32 seek = s != NULL ? s->seek : -1;
    return s == NULL ? ((const struct Sound *) audio)->position : seek >= 0 ? (u32) seek : s->position;
}

void audio_stream_destroy(struct ModAudio *audio) {
    if (audio_sanity_check(audio, true, "destroy")) { mod_sound_destroy(audio); }
}

void audio_stream_stop(struct ModAudio *audio) {
    if (!audio_sanity_check(audio, true, "stop")) { return; }
    mod_sound_stop(audio);
    ((struct Sound *) audio)->position = 0;
}

/* (played again it starts anew, as coopdx's does) */
void audio_stream_pause(struct ModAudio *audio) {
    if (!audio_sanity_check(audio, true, "pause")) { return; }
    ((struct Sound *) audio)->position = stream_position(audio);
    mod_sound_stop(audio);
}

void audio_stream_play(struct ModAudio *audio, bool restart, f32 volume) {
    if (!audio_sanity_check(audio, true, "play")) { return; }
    audio->baseVolume = volume;
    if (stream_playing(audio) != NULL && !restart) {
        stream_volume_changed(audio);
        return;
    }
    mod_sound_stop(audio);
    mod_sound_play(audio, stream_volume(audio), 0.5f);
    ((struct Sound *) audio)->position = ((struct Sound *) audio)->row->samples; /* (if nothing stops it before its end) */
}

f32 audio_stream_get_volume(struct ModAudio *audio) {
    return audio_sanity_check(audio, true, "get stream volume from") ? audio->baseVolume : 0;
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

u8 audio_stream_get_volume_channel(struct ModAudio *audio) {
    return audio_sanity_check(audio, true, "get stream volume channel from") ? audio->volChannel : 0;
}

/* (in its file's seconds; coopdx's are, of a file at the rate its player plays at) */
f32 audio_stream_get_position(struct ModAudio *audio) {
    if (!audio_sanity_check(audio, true, "get stream position from")) { return 0; }
    const struct laot_Sound *row = ((struct Sound *) audio)->row;
    return row->rate == 0 ? 0 : (f32) stream_position(audio) / row->rate;
}

void audio_stream_set_position(struct ModAudio *audio, f32 pos) {
    if (!audio_sanity_check(audio, true, "set stream position for")) { return; }
    const struct laot_Sound *row = ((struct Sound *) audio)->row;
    f32 at = MAX(pos, 0.0f) * row->rate;
    u32 to = at < row->samples ? (u32) at : row->samples;
    struct N64ModSound *s = stream_playing(audio);
    if (s != NULL) { s->seek = to; } else { ((struct Sound *) audio)->position = to; }
}

static void stream_loop_changed(struct ModAudio *audio) {
    const struct Sound *sound = (const struct Sound *) audio;
    struct N64ModSound *s = stream_playing(audio);
    if (s == NULL) { return; }
    s->loopStart = sound->loopStart;
    s->loopEnd = sound->looping ? sound->loopEnd : 0;
    __asm__ volatile("" ::: "memory");
    s->loopChanged = true;
}

bool audio_stream_get_looping(struct ModAudio *audio) {
    return audio_sanity_check(audio, true, "get stream looping from") && ((struct Sound *) audio)->looping;
}

void audio_stream_set_looping(struct ModAudio *audio, bool looping) {
    if (!audio_sanity_check(audio, true, "set stream looping for")) { return; }
    ((struct Sound *) audio)->looping = looping;
    stream_loop_changed(audio);
}

/* in its file's samples, from its end if they're negative (an end of 0 too) */
void audio_stream_set_loop_points(struct ModAudio *audio, s64 loopStart, s64 loopEnd) {
    if (!audio_sanity_check(audio, true, "set stream loop points for")) { return; }
    struct Sound *sound = (struct Sound *) audio;
    const struct laot_Sound *row = sound->row;
    if (row->rate == 0) { return; }
    s64 length = (u64) row->samples * row->file_rate / row->rate;
    if (loopStart < 0) { loopStart += length; }
    if (loopEnd <= 0) { loopEnd += length; }
    loopEnd = MIN(loopEnd, length);
    /* (one shorter than 16 ms would have the sound engine go round more often than it has room for in a frame's commands) */
    if (loopStart < 0 || loopEnd - loopStart < row->file_rate / 64) { return; }
    sound->loopStart = (u64) loopStart * row->rate / row->file_rate;
    sound->loopEnd = (u64) loopEnd * row->rate / row->file_rate;
    stream_loop_changed(audio);
}

f32 audio_stream_get_frequency(struct ModAudio *audio) {
    return audio_sanity_check(audio, true, "get stream frequency from") ? ((struct Sound *) audio)->pitch : 0;
}

void audio_stream_set_frequency(struct ModAudio *audio, f32 freq) {
    if (!audio_sanity_check(audio, true, "set stream frequency for") || freq <= 0) { return; }
    ((struct Sound *) audio)->pitch = freq;
    struct N64ModSound *s = stream_playing(audio);
    if (s != NULL) { s->pitch = freq; }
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

/* ---- sequences ---- */

void discard_bank(s32 bankId); /* src/audio/heap.c */

/* coopdx's bank 42, which vanilla hasn't, of vanilla's samples (n64/tools/extended_bank.py) */
#define EXTENDED_BANK 42
extern const struct Instrument *const gN64ExtendedInstruments[204];
extern const struct Drum *const gN64ExtendedDrums[64];

#define ALIGN16(val) (((val) + 0xF) & ~0xF)

struct Music {
    u8 sequenceId, bankId;
    const struct laot_Music *row;
    u32 rom; /* its place */
    struct Music *next;
};
static struct Music *sMusic;

/* What a sequence uses of its bank, put together in a block: once for its size, then there. */
struct Packing {
    u8 *to; /* NULL: only its size */
    u32 size, count;
    struct { const void *from; void *at; } had[128]; /* samples and envelopes, which instruments share */
    u8 nowhere[sizeof(gN64ExtendedInstruments)] ALIGNED8;
};

static void *pack(struct Packing *p, const void *from, u32 size) {
    void *at = p->to != NULL ? p->to + p->size : p->nowhere;
    memcpy(at, from, size);
    p->size += ALIGN16(size);
    return at;
}

static void *packed(const struct Packing *p, const void *from) {
    for (u32 i = 0; i < p->count; i++) {
        if (p->had[i].from == from) { return p->had[i].at; }
    }
    return NULL;
}

static void *pack_shared(struct Packing *p, const void *from, u32 size) {
    p->had[p->count].from = from;
    return p->had[p->count++].at = pack(p, from, size);
}

static void pack_sound(struct Packing *p, struct AudioBankSound *sound) {
    const struct AudioBankSample *from = sound->sample;
    if (from == NULL) { return; }
    struct AudioBankSample *sample = packed(p, from);
    if (sample == NULL) {
        sample = pack_shared(p, from, sizeof(*from));
        struct AdpcmLoop *loop = pack(p, from->loop, from->loop->count != 0 ? sizeof(struct AdpcmLoop) : 16);
        struct AdpcmBook *book = pack(p, from->book, 8 + 16 * from->book->order * from->book->npredictors);
        sample->loop = loop;
        sample->book = book;
    }
    sound->sample = sample;
}

static struct AdsrEnvelope *pack_envelope(struct Packing *p, const struct AdsrEnvelope *from) {
    u32 count = 0;
    while (from[count++].delay > 0) {}
    void *envelope = packed(p, from);
    return envelope != NULL ? envelope : pack_shared(p, from, count * sizeof(*from));
}

static void pack_bank(struct Packing *p, struct CtlEntry *to, const struct CtlEntry *from, const bool *used) {
    p->size = p->count = 0;
    to->numInstruments = from->numInstruments;
    to->instruments = pack(p, from->instruments, from->numInstruments * sizeof(*from->instruments));
    for (u32 i = 0; i < from->numInstruments; i++) {
        struct Instrument *instrument = NULL;
        if (used[i] && from->instruments[i] != NULL) {
            struct Instrument own = *from->instruments[i];
            pack_sound(p, &own.lowNotesSound);
            pack_sound(p, &own.normalNotesSound);
            pack_sound(p, &own.highNotesSound);
            own.envelope = pack_envelope(p, own.envelope);
            instrument = pack(p, &own, sizeof(own));
        }
        to->instruments[i] = instrument;
    }
    to->numDrums = used[0x7F] ? from->numDrums : 0;
    to->drums = pack(p, from->drums, to->numDrums * sizeof(*from->drums));
    for (u32 i = 0; i < to->numDrums; i++) {
        struct Drum *drum = NULL;
        if (from->drums[i] != NULL) {
            struct Drum own = *from->drums[i];
            pack_sound(p, &own.sound);
            own.envelope = pack_envelope(p, own.envelope);
            drum = pack(p, &own, sizeof(own));
        }
        to->drums[i] = drum;
    }
}

/* The instruments a sequence sets (seqplayer.c's chan_setinstr and layer_setinstr), the one it finds for each as
 * get_instrument does: what follows any byte that may be one of the two, and so some that it doesn't. 0x7F: the drums. */
static void find_used(bool *used, const u8 *sequence, u32 size, const struct CtlEntry *bank) {
    for (u32 i = 0; i + 1 < size; i++) {
        if (sequence[i] != 0xC1 && sequence[i] != 0xC6) { continue; }
        u32 id = sequence[i + 1];
        if (id >= 0x80 && id <= 0x83) { continue; } /* (a wave, no instrument) */
        if (id != 0x7F) {
            id = MIN(id, (u32) bank->numInstruments - 1);
            while (id > 0 && bank->instruments[id] == NULL) { id--; }
        }
        used[id] = true;
    }
}

/* Its bank read from vanilla's in the cartridge, each pointer to where it is, for free(); NULL: no room */
static u8 *read_bank(u32 bankId, struct CtlEntry *bank) {
    u32 size = ALIGN16(gAlCtlHeader->seqArray[bankId].len);
    u8 *data = malloc(size);
    if (data == NULL) { return NULL; }
    n64_rom_read(data, (u32) gAlCtlHeader->seqArray[bankId].offset, size);
    struct AudioBank *of = (struct AudioBank *) (data + 16);
    u32 instruments = ((u32 *) data)[0], drums = ((u32 *) data)[1];
    patch_audio_bank(of, gAlTbl->seqArray[bankId].offset, instruments, drums);
    *bank = (struct CtlEntry) { .numInstruments = instruments, .numDrums = drums, .instruments = of->instruments, .drums = of->drums };
    return data;
}

/* a sequence and its bank read for a player; false: no room */
static bool music_read(const struct Music *m, u32 player) {
    struct CtlEntry bank = { .numInstruments = ARRAY_COUNT(gN64ExtendedInstruments), .numDrums = ARRAY_COUNT(gN64ExtendedDrums),
                             .instruments = (struct Instrument **) gN64ExtendedInstruments, .drums = (struct Drum **) gN64ExtendedDrums };
    u8 *data = m->bankId == EXTENDED_BANK ? NULL : read_bank(m->bankId, &bank);
    struct Packing *p = malloc(sizeof(struct Packing));
    struct N64ModMusic music = { .sequence = malloc(ALIGN16(m->row->size)) };
    if (p != NULL && music.sequence != NULL && (data != NULL || m->bankId == EXTENDED_BANK)) {
        n64_rom_read(music.sequence, m->rom, ALIGN16(m->row->size));
        bool used[256] = { false };
        find_used(used, music.sequence, m->row->size, &bank);
        struct CtlEntry *to = &gCtlEntries[MOD_MUSIC_BANK(player)];
        p->to = NULL;
        pack_bank(p, to, &bank, used);
        music.bankSize = p->size;
        p->to = music.bank = malloc(music.bankSize);
        if (music.bank != NULL) {
            pack_bank(p, to, &bank, used);
            osWritebackDCache(music.bank, music.bankSize); /* for the RSP, which reads the codebooks */
        }
    }
    free(p);
    free(data);
    if (music.bank == NULL) {
        free(music.sequence);
        return false;
    }
    gN64ModMusic[player] = music;
    return true;
}

static void music_leave(u32 player) {
    sequence_player_disable(&gSequencePlayers[player]);
    discard_bank(MOD_MUSIC_BANK(player)); /* (its notes that die away yet) */
}

bool n64_mod_music_load(u32 player, u32 seqId) {
    struct N64ModMusic before = gN64ModMusic[player];
    const struct Music *m = sMusic;
    while (m != NULL && m->sequenceId != seqId) { m = m->next; }
    if (m == NULL && before.sequence == NULL) { return false; }
    music_leave(player);
    gN64ModMusic[player] = (struct N64ModMusic) { 0 };
    bool loaded = m != NULL && music_read(m, player);
    free(before.sequence); /* (after the next's is read, if there's room for both: the RSP may still play the last of it) */
    free(before.bank);
    if (m == NULL) { return false; }
    if (!loaded && !music_read(m, player)) {
        LOG_LUA_LINE("No room for the music '%s'", m->row->name);
        return true;
    }
    /* (as load_sequence_internal, src/audio/load.c) */
    struct SequencePlayer *seqPlayer = &gSequencePlayers[player];
    seqPlayer->defaultBank[0] = MOD_MUSIC_BANK(player);
    gBankLoadStatus[MOD_MUSIC_BANK(player)] = SOUND_LOAD_STATUS_COMPLETE;
    seqPlayer->seqId = seqId;
    gSeqLoadStatus[seqId] = SOUND_LOAD_STATUS_COMPLETE;
    init_sequence_player(player);
    seqPlayer->scriptState.depth = 0;
    seqPlayer->delay = 0;
    seqPlayer->enabled = TRUE;
    seqPlayer->seqData = gN64ModMusic[player].sequence;
    seqPlayer->scriptState.pc = seqPlayer->seqData;
    printf("lua: music %s for sequence %u: %u bytes, %u of its bank %u\n", m->row->name, seqId, m->row->size, gN64ModMusic[player].bankSize, m->bankId);
    return true;
}

/* no player plays a mod's `seqId` any more (less than 0: any), the sound thread waiting as it does for a load */
static void music_stop(s32 seqId) {
    gAudioLoadLock = AUDIO_LOCK_LOADING;
    for (u32 i = 0; i < SEQUENCE_PLAYERS; i++) {
        if (gN64ModMusic[i].sequence == NULL || (seqId >= 0 && gSequencePlayers[i].seqId != seqId)) { continue; }
        music_leave(i);
        free(gN64ModMusic[i].sequence);
        free(gN64ModMusic[i].bank);
        gN64ModMusic[i] = (struct N64ModMusic) { 0 };
    }
    gAudioLoadLock = AUDIO_LOCK_NOT_LOADING;
}

u8 smlua_audio_utils_allocate_sequence(void) {
    for (u32 id = SEQ_COUNT + 1; id < MAX_AUDIO_OVERRIDE; id++) {
        struct Music *m = sMusic;
        while (m != NULL && m->sequenceId != id) { m = m->next; }
        if (m == NULL) { return id; }
    }
    return MAX_AUDIO_OVERRIDE;
}

void smlua_audio_utils_replace_sequence(u8 sequenceId, u8 bankId, u8 defaultVolume, const char *m64Name) {
    if (gLuaActiveMod == NULL) { return; }
    if (sequenceId >= MAX_AUDIO_OVERRIDE) {
        LOG_LUA_LINE("Invalid sequenceId given to smlua_audio_utils_replace_sequence(): %d", sequenceId);
        return;
    }
    if (bankId >= gAlCtlHeader->seqCount && bankId != EXTENDED_BANK) { /* (coopdx's others are its characters' voices) */
        LOG_LUA_LINE("Invalid bankId given to smlua_audio_utils_replace_sequence(): %d", bankId);
        return;
    }
    char path[64];
    snprintf(path, sizeof(path), "sound/%s.m64", m64Name);
    u32 rom;
    const struct laot_Music *row = n64_mod_music(path, &rom);
    if (row == NULL) {
        LOG_LUA_LINE("Could not find m64 at path: %s", path);
        return;
    }
    struct Music *m = sMusic;
    while (m != NULL && m->sequenceId != sequenceId) { m = m->next; }
    if (m != NULL) {
        music_stop(sequenceId);
    } else {
        m = malloc(sizeof(struct Music));
        if (m == NULL) { return; }
        m->next = sMusic;
        sMusic = m;
    }
    m->sequenceId = sequenceId;
    m->bankId = bankId;
    m->row = row;
    m->rom = rom;
    sound_set_background_music_default_volume(sequenceId, defaultVolume);
    gN64ModMusicOn = true;
}

/* Lua stopped */
void smlua_audio_utils_reset_all(void) {
    if (!gN64ModMusicOn) { return; }
    bool level = gN64ModMusic[SEQ_PLAYER_LEVEL].sequence != NULL;
    music_stop(-1);
    while (sMusic != NULL) {
        struct Music *m = sMusic;
        sMusic = m->next;
        sound_reset_background_music_default_volume(m->sequenceId);
        free(m);
    }
    gN64ModMusicOn = false;
    if (level && gCurrentArea != NULL) { /* in a level, as a mod can be turned off here: its own again */
        fadeout_level_music(1);
        set_background_music(gCurrentArea->musicParam, gCurrentArea->musicParam2, 0);
    }
}

#ifdef N64_AUTOPLAY
static bool same_sound(const struct AudioBankSound *a, const struct AudioBankSound *b) {
    if (a->sample == NULL || b->sample == NULL) { return a->sample == b->sample; }
    const struct AdpcmBook *book = a->sample->book;
    return a->tuning == b->tuning && a->sample->sampleAddr == b->sample->sampleAddr
        && memcmp(book, b->sample->book, 8 + 16 * book->order * book->npredictors) == 0
        && memcmp(a->sample->loop, b->sample->loop, a->sample->loop->count != 0 ? sizeof(struct AdpcmLoop) : 16) == 0;
}

static bool same_envelope(const struct AdsrEnvelope *a, const struct AdsrEnvelope *b) {
    while (a->delay == b->delay && a->arg == b->arg && a->delay > 0) { a++, b++; }
    return a->delay == b->delay && a->arg == b->arg;
}

/* The test's (n64/src/autoplay.c): a bank as one that uses all of it has it, against itself; what's as it is there, the
 * drums from 1000 on (0: something isn't, or there's no room), and its bytes */
u32 n64_mod_music_bank_test(u32 bankId, u32 *size) {
    struct CtlEntry to, bank = { .numInstruments = ARRAY_COUNT(gN64ExtendedInstruments), .numDrums = ARRAY_COUNT(gN64ExtendedDrums),
                                 .instruments = (struct Instrument **) gN64ExtendedInstruments, .drums = (struct Drum **) gN64ExtendedDrums };
    u8 *data = bankId == EXTENDED_BANK ? NULL : read_bank(bankId, &bank);
    struct Packing *p = malloc(sizeof(struct Packing));
    bool used[256];
    memset(used, true, sizeof(used));
    p->to = NULL;
    pack_bank(p, &to, &bank, used);
    *size = p->size;
    u8 *block = p->to = malloc(p->size);
    pack_bank(p, &to, &bank, used);
    bool same = block != NULL && p->size == *size && to.numInstruments == bank.numInstruments && to.numDrums == bank.numDrums;
    u32 count = 0;
    for (u32 i = 0; same && i < bank.numInstruments; i++) {
        const struct Instrument *a = bank.instruments[i], *b = to.instruments[i];
        if (a == NULL) { same = b == NULL; continue; }
        same = (u8 *) b >= block && (u8 *) b < block + p->size && memcmp(a, b, 4) == 0 && same_envelope(a->envelope, b->envelope)
            && same_sound(&a->lowNotesSound, &b->lowNotesSound) && same_sound(&a->normalNotesSound, &b->normalNotesSound)
            && same_sound(&a->highNotesSound, &b->highNotesSound);
        count++;
    }
    for (u32 i = 0; same && i < bank.numDrums; i++) {
        const struct Drum *a = bank.drums[i], *b = to.drums[i];
        same = a != NULL && memcmp(a, b, 3) == 0 && same_envelope(a->envelope, b->envelope) && same_sound(&a->sound, &b->sound);
        count += 1000;
    }
    free(block);
    free(p);
    free(data);
    return same ? count : 0;
}
#endif
