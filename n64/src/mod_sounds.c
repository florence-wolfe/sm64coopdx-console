/* A Lua mod's sounds on the sound thread. They play as the pack characters' voices do (n64/src/characters.c): on channels of
 * the sound player's, by the script that the build adds to it for the voices (n64/tools/characters.py), their ADPCM read
 * from the cartridge as it's played. Three at once; another takes the channel of the one started first. */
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

/* a note plays it, or is still dying away */
static bool sounding(const struct N64ModSound *s) {
    for (s32 i = 0; i < gMaxSimultaneousNotes; i++) {
        if (gNotes[i].enabled && (const u8 *) gNotes[i].sound >= (const u8 *) s && (const u8 *) gNotes[i].sound < (const u8 *) (s + 1)) {
            return true;
        }
    }
    return false;
}

static void start(struct N64ModSound *s) {
    struct SequencePlayer *sfx = &gSequencePlayers[SEQ_PLAYER_SFX];
    u32 c = 0;
    for (u32 i = 0; i < MOD_SOUND_CHANNELS; i++) {
        if (sOn[i] == NULL) { c = i; break; }
        if (sOn[i]->started < sOn[c]->started) { c = i; }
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
    /* its bank, of this instrument alone, in the bank table's place for the channel, past the voices' (src/audio/load.c) */
    u32 bank = gAlCtlHeader->seqCount + 1 + c;
    gCtlEntries[bank].numInstruments = 1;
    gCtlEntries[bank].numDrums = 0;
    gCtlEntries[bank].instruments = &s->instruments;
    gBankLoadStatus[bank] = SOUND_LOAD_STATUS_COMPLETE;
    channel->bankId = bank;
    channel->muteBehavior = 0; /* (coopdx plays them past the game's sound: no pause makes them softer) */
    channel->freqScale = 1.0f;
    channel->reverb = 0;
    channel->pan = s->pan;
    channel->soundScriptIO[6] = (s8) (s->ticks >> 8);
    channel->soundScriptIO[7] = (s8) (s->ticks & 0xFF);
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
        if (on && s->stop) {
            channel->soundScriptIO[0] = 0;
            on = false;
        }
        if (on && s->state == MOD_SOUND_STARTED && channel->soundScriptIO[0] == -1) { s->state = MOD_SOUND_PLAYING; } /* (the script took it) */
        if (!on || (s->state == MOD_SOUND_PLAYING && !sounding(s))) {
            s->state = MOD_SOUND_ENDING;
            sOn[c] = NULL;
        }
    }
    bool any = false;
    for (u32 i = 0; i < MOD_SOUNDS; i++) {
        struct N64ModSound *s = &gN64ModSounds[i];
        if (s->state == MOD_SOUND_READY && s->stop) { s->state = MOD_SOUND_FREE; }
        if (s->state == MOD_SOUND_READY) { start(s); }
        if (s->state == MOD_SOUND_ENDING && !sounding(s)) { s->state = MOD_SOUND_FREE; }
        any |= s->state != MOD_SOUND_FREE;
    }
    for (u32 c = 0; c < MOD_SOUND_CHANNELS; c++) {
        if (sOn[c] != NULL) { sfx->channels[MOD_SOUND_CHANNEL + c]->volume = sOn[c]->volume; }
    }
    gN64ModSoundsOn = any;
}
