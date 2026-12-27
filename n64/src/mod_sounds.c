/* A Lua mod's sounds on the sound thread. They play as the pack characters' voices do (n64/src/characters.c): on channels of
 * the sound player's, by the script that the build adds to it for the voices (n64/tools/characters.py), their ADPCM read
 * from the cartridge as it's played. Three at once; another takes the channel of the sample started first (a stream's, a
 * song maybe, if all three are). A stream goes on past a level's load, which ends every note, from where it was. */
#include "mod_sounds.h"
#include "characters.h"
#include "audio/heap.h"
#include "audio/data.h"
#include "audio/load.h"
#include "audio/seqplayer.h"
#include "audio/external.h"

void sequence_player_init_channels(struct SequencePlayer *seqPlayer, u16 channelBits); /* src/audio/seqplayer.c */
void sequence_channel_enable(struct SequencePlayer *seqPlayer, u8 channelIndex, void *script);

struct N64ModSound gN64ModSounds[MOD_SOUNDS];
volatile bool gN64ModSoundsOn;
static struct N64ModSound *sOn[MOD_SOUND_CHANNELS]; /* each channel's */
static u32 sStarted;
struct N64ModMusic gN64ModMusic[SEQUENCE_PLAYERS];
bool gN64ModMusicOn;

bool n64_mod_sound_memory(const void *p) {
    for (u32 i = 0; i < SEQUENCE_PLAYERS; i++) {
        const u8 *bank = gN64ModMusic[i].bank;
        if (bank != NULL && (const u8 *) p >= bank && (const u8 *) p < bank + gN64ModMusic[i].bankSize) { return true; }
    }
    return (const u8 *) p >= (const u8 *) gN64ModSounds && (const u8 *) p < (const u8 *) (gN64ModSounds + MOD_SOUNDS);
}

/* the note that plays a side of it, or is still dying away */
static struct Note *note_of(const struct N64ModSound *s, u32 side) {
    const struct Instrument *of = &s->instrument[side];
    for (s32 i = 0; i < gMaxSimultaneousNotes; i++) {
        if (gNotes[i].enabled && (const u8 *) gNotes[i].sound >= (const u8 *) of && (const u8 *) gNotes[i].sound < (const u8 *) (of + 1)) {
            return &gNotes[i];
        }
    }
    return NULL;
}

/* The 16 samples that sample `at` is among, as the RSP decodes them. Each is worked out of the two before it, which the sound
 * has after its bytes for every 32nd 16 (netplay/app/src/convert/sounds.rs's PLACES). */
static void samples_at(const struct N64ModSound *s, u32 side, u32 at, s16 state[16]) {
    enum { EVERY = 32 };
    static u8 sBytes[(EVERY * 9 + 15 + 15) & ~15] ALIGNED16;
    u32 last = at / 16, first = last / EVERY * EVERY, rom = (u32) s->sample[side].sampleAddr;
    u32 place = ((rom + s->sample[side].sampleSize + 15) & ~15) + first / EVERY * 4;
    n64_rom_read(sBytes, place & ~15, 16); /* (not the sound engine's way, which the game's thread may be using) */
    s32 a = ((s16 *) &sBytes[place & 15])[0], b = ((s16 *) &sBytes[place & 15])[1]; /* the two before */
    rom += first * 9;
    n64_rom_read(sBytes, rom & ~15, sizeof(sBytes));
    const u8 *frame = sBytes + (rom & 15);
    for (u32 i = first; i <= last; i++, frame += 9) {
        const s16 *book = &s->book.book[16 * (frame[0] & 1)];
        for (u32 k = 0; k < 16; k += 8) {
            s32 e[8];
            for (u32 n = 0; n < 8; n++) {
                e[n] = ((s32) ((u32) frame[1 + (k + n) / 2] << (n % 2 == 0 ? 24 : 28)) >> 28) << (frame[0] >> 4);
                s32 sum = book[n] * a + book[8 + n] * b + (e[n] << 11);
                for (u32 j = 0; j < n; j++) { sum += book[7 + n - j] * e[j]; }
                sum >>= 11;
                state[k + n] = MIN(MAX(sum, -0x8000), 0x7FFF);
            }
            a = state[k + 6];
            b = state[k + 7];
        }
    }
    osWritebackDCache(state, 16 * sizeof(s16));
}

/* What the game's thread asks of a channel's sound as it plays: another loop, to go on from somewhere else. The note reads
 * its samples from there on with the 16 it's among as they'd be, as if it went round (restart: src/audio/synthesis.c). */
static void change(struct N64ModSound *s, u32 c, struct Note *note) {
    if (s->loopChanged) {
        s->loopChanged = false;
        for (u32 k = 0; k < s->sides; k++) {
            struct N64ModLoop *loop = &s->loop[k];
            loop->start = s->loopStart;
            loop->end = s->loopEnd != 0 ? s->loopEnd : s->samples;
            loop->count = s->loopEnd != 0 ? -1 : 0;
            if (loop->count != 0) { samples_at(s, k, loop->start, loop->state); }
        }
    }
    struct Note *right = s->sides == 2 ? note_of(s, 1) : NULL;
    if (note == NULL || (s->sides == 2 && right == NULL)) { return; }
    for (u32 k = 0; k < s->sides; k++) { s->sample[k].loop = (struct AdpcmLoop *) &s->loop[k]; }
    if (s->seek < 0 && (u32) note->samplePosInt >= s->loop[0].end) { s->seek = s->loop[0].start; } /* (its loop's end is before it now) */
    if (s->seek >= 0) {
        static struct N64ModLoop sSeeks[MOD_SOUND_CHANNELS][2][2]; /* (the last one's may be still to be read) */
        static u8 sTurn[MOD_SOUND_CHANNELS];
        u32 to = MIN((u32) s->seek, s->loop[0].end - 1);
        sTurn[c] ^= 1;
        for (u32 k = 0; k < s->sides; k++) {
            struct N64ModLoop *loop = &sSeeks[c][sTurn[c]][k];
            loop->start = s->loop[k].start;
            loop->end = s->loop[k].end;
            loop->count = s->loop[k].count;
            samples_at(s, k, to, loop->state);
            s->sample[k].loop = (struct AdpcmLoop *) loop;
            struct Note *of = k == 0 ? note : right;
            of->samplePosInt = to;
            of->samplePosFrac = 0; /* (both sides as far) */
            of->restart = TRUE;
        }
        s->seek = -1;
    }
    s->position = note->samplePosInt;
}

#define HELD 0x7FFF /* as long as a note is held (341 s), which it is anew as it plays: it ends as its samples do */

static void start(struct N64ModSound *s) {
    struct SequencePlayer *sfx = &gSequencePlayers[SEQ_PLAYER_SFX];
    u32 c = 0;
    for (u32 i = 0; i < MOD_SOUND_CHANNELS; i++) {
        if (sOn[i] == NULL) { c = i; break; }
        if (sOn[i]->stream != sOn[c]->stream ? sOn[c]->stream : sOn[i]->started < sOn[c]->started) { c = i; }
    }
    if (sOn[c] != NULL) { sOn[c]->state = MOD_SOUND_ENDING; }
    sOn[c] = NULL;
    struct SequenceChannel *channel = sfx->channels[MOD_SOUND_CHANNEL + c];
    if (!IS_SEQUENCE_CHANNEL_VALID(channel)) { /* (the sound player started again: a level's load does) */
        sequence_player_init_channels(sfx, 1 << (MOD_SOUND_CHANNEL + c));
        sequence_channel_enable(sfx, MOD_SOUND_CHANNEL + c, sfx->seqData + gN64VoiceScript);
        channel = sfx->channels[MOD_SOUND_CHANNEL + c];
    }
    if (!IS_SEQUENCE_CHANNEL_VALID(channel)) {
        s->state = MOD_SOUND_FREE;
        return;
    }
    /* its bank, of this instrument alone, or its two sides', in the bank table's place for the channel, past the voices' (src/audio/load.c) */
    u32 bank = gAlCtlHeader->seqCount + 1 + c;
    gCtlEntries[bank].numInstruments = s->sides;
    gCtlEntries[bank].numDrums = 0;
    gCtlEntries[bank].instruments = s->instruments;
    gBankLoadStatus[bank] = SOUND_LOAD_STATUS_COMPLETE;
    channel->bankId = bank;
    channel->muteBehavior = 0; /* (coopdx plays them past the game's sound: no pause makes them softer) */
    channel->reverb = 0;
    channel->pan = s->pan;
    channel->panChannelWeight = s->apart ? 0.0f : 1.0f; /* (the layers' own: the script's) */
    channel->soundScriptIO[2] = s->sides == 2 ? 1 : -1;
    channel->soundScriptIO[6] = HELD >> 8;
    channel->soundScriptIO[7] = (s8) (HELD & 0xFF);
    channel->soundScriptIO[1] = 127;
    channel->soundScriptIO[4] = 0;
    channel->soundScriptIO[0] = 1;
    s->started = ++sStarted;
    s->state = MOD_SOUND_STARTED;
    sOn[c] = s;
}

void n64_mod_sounds_update(void) {
    struct SequencePlayer *sfx = &gSequencePlayers[SEQ_PLAYER_SFX];
    for (u32 c = 0; c < MOD_SOUND_CHANNELS; c++) {
        struct N64ModSound *s = sOn[c];
        struct SequenceChannel *channel = sfx->channels[MOD_SOUND_CHANNEL + c];
        if (s == NULL) { continue; }
        bool on = IS_SEQUENCE_CHANNEL_VALID(channel);
        struct Note *note = on ? note_of(s, 0) : NULL;
        if (!on && !s->stop && s->stream) { /* (a level's load, which starts the sound engine anew) */
            if (s->seek < 0) { s->seek = s->position; }
            s->state = MOD_SOUND_READY;
            sOn[c] = NULL;
            continue;
        }
        if (on && s->stop) {
            channel->soundScriptIO[0] = 0;
            on = false;
        }
        if (on && s->state == MOD_SOUND_STARTED && channel->soundScriptIO[0] == -1) { s->state = MOD_SOUND_PLAYING; } /* (the script took it) */
        if (!on || (s->state == MOD_SOUND_PLAYING && note == NULL)) {
            s->state = MOD_SOUND_ENDING;
            sOn[c] = NULL;
            continue;
        }
        change(s, c, note);
        for (u32 k = 0; k < s->sides; k++) {
            if (s->state == MOD_SOUND_PLAYING && channel->layers[k] != NULL) { channel->layers[k]->delay = HELD; }
        }
    }
    bool any = false;
    for (u32 i = 0; i < MOD_SOUNDS; i++) {
        struct N64ModSound *s = &gN64ModSounds[i];
        if (s->state == MOD_SOUND_READY && s->stop) { s->state = MOD_SOUND_FREE; }
        if (s->state == MOD_SOUND_READY) { start(s); }
        if (s->state == MOD_SOUND_ENDING && note_of(s, 0) == NULL && (s->sides == 1 || note_of(s, 1) == NULL)) { s->state = MOD_SOUND_FREE; }
        any |= s->state != MOD_SOUND_FREE;
    }
    for (u32 c = 0; c < MOD_SOUND_CHANNELS; c++) {
        const struct N64ModSound *s = sOn[c];
        if (s == NULL) { continue; }
        sfx->channels[MOD_SOUND_CHANNEL + c]->volume = s->seek >= 0 ? 0 : s->volume; /* (its start isn't heard, if it's to go on from elsewhere) */
        sfx->channels[MOD_SOUND_CHANNEL + c]->freqScale = s->pitch;
    }
    gN64ModSoundsOn = any;
}
