/* Vanilla's sound data (as the decomp's sound/sound_data.c), its four parts cut from the ROM by
 * n64/Makefile. It sits in the ROM-only "assets" segment: the audio code DMAs what it needs. */
unsigned char gSoundDataADSR[] = {
#include "sound/sound_data.ctl.inc.c"
};

unsigned char gSoundDataRaw[] = {
#include "sound/sound_data.tbl.inc.c"
};

unsigned char gMusicData[] = { /* with a pack's voices' channel in the sound player (n64/tools/characters.py) */
#include "n64gen/sequences.bin.inc.c"
};

unsigned char gBankSetsData[] = {
#include "sound/bank_sets.inc.c"
};
