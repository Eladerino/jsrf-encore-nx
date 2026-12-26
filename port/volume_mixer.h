/* volume_mixer.h -- MUSIC, EFFECTS, CHARACTER and NPC VOLUME: which level
 * a sound is on, and what a level does to the volume the game asks for.
 * The hooks are in port/recomp_manual.c; what is here is checked by
 * tests/volume_mixer.
 *
 * The game has no level for voices. Its own Options screen has two, music
 * and sound effects, and everything that is not music follows the second.
 * But it keeps the sounds apart well enough to add two more, one for the
 * cast and one for everyone else (the two took a single VOICE level's
 * place; a settings file that only has the old key seeds both):
 *
 *  - Streams (the ADX manager, 0x116E30): 0 plays music; 1 plays the other
 *    song of a change, a jingle or an event's speech, and its states tell
 *    which; 2 plays speech (DJ K, events, talk boxes); 3 the ambience.
 *    Streamed speech cannot be told apart by speaker where its volume is
 *    set, so it rides CHARACTER, DJ K being its standing voice.
 *  - Everything else is a numbered sound of a numbered bank, one bank a
 *    file of Media/Sounds/SE (the names are the table at 0x2227D0). The
 *    skaters have a file each (pv_*), DJ K has his (se_djk) and so have
 *    the people in the street (se_pple: what they shout when you run into
 *    them). The enemies' files mix shouts and noises. There the split is
 *    by number, from the event each number is asked for: seeing you,
 *    taunting, attacking, being hit and being beaten are shouts; steps,
 *    landings and weapons are not.
 *
 * Banks and events from the public decompilation Jet2Decomp (NOTICE).
 * Which numbers are speech was worked out from what asks for them, not by
 * ear -- and bank 49's set from the census of the files themselves
 * (sound_level_check), which found the first table's set wrong.
 *
 * Every volume passes one of two doors, in hundredths (banks) or tenths
 * (streams) of a decibel. A level only lowers the number on its way through:
 * at 100 it is not touched, so the sound is the game's own. There is nothing
 * here for the sound thread to do. */
#ifndef JSRF_VOLUME_MIXER_H
#define JSRF_VOLUME_MIXER_H

#include <math.h>
#include <stdint.h>

enum { MIX_MUSIC, MIX_EFFECTS, MIX_CHARACTER, MIX_NPC, MIX_LEVELS };

#define MIX_BANK_EVENTS 100     /* from here up: a cutscene's own effects */
#define MIX_BANK_SILENT (-9999) /* what the game itself sends at 0; at -10000 its mixer's range is empty */
#define MIX_STREAM_SILENT (-999)

/* The speech in an enemy bank, a bit for each sound. The cast's banks and
 * the people's are speech whole and are not here: mix_bank_level has them. */
static inline uint64_t mix_voices_in(uint32_t bank)
{
#define MIX_BITS(a, b) ((((uint64_t)1 << ((b) - (a) + 1)) - 1) << (a))
    switch (bank) {
    case 35: return MIX_BITS(0, 27);            /* e_police */
    case 36: return MIX_BITS(0, 7) | MIX_BITS(10, 11);      /* e_search; 8 and 9 are its light */
    case 37: return MIX_BITS(0, 11);            /* e_haya_g */
    case 38: return MIX_BITS(0, 12);            /* e_haya_b */
    case 39: return MIX_BITS(0, 19);            /* e_army */
    case 43: return MIX_BITS(6, 8);             /* e_tank */
    case 46: return MIX_BITS(0, 12);            /* e_fire_k */
    case 47: return MIX_BITS(0, 11);            /* e_arm_k */
    case 49: return MIX_BITS(2, 5) | MIX_BITS(8, 9) | MIX_BITS(12, 12) | MIX_BITS(14, 14);  /* e_boss: the census's certain speech, not the set first shipped */
    }
#undef MIX_BITS
    return 0;
}

static inline int mix_bank_level(uint32_t bank, uint32_t sound)
{
    if (sound >= 64) return MIX_EFFECTS;        /* past the table: not a sound */
    if (bank >= 11 && bank <= 33) return MIX_CHARACTER;   /* pv_*: the skaters */
    switch (bank) {
    case 9:                                     /* se_djk: DJ K */
    case 56:                                    /* se_grg: who you pick in the Garage */
    case 57: return MIX_CHARACTER;              /* pv_yoyob (port/voice_fix.h) */
    case 50: return MIX_NPC;                    /* se_pple: the people in the street */
    }
    return (mix_voices_in(bank) >> sound & 1) ? MIX_NPC : MIX_EFFECTS;
}

/* Stream 1 is the other song's, a jingle's or an event's. A jingle takes it
 * over without clearing the speech's state, so it is asked first. Streamed
 * speech rides CHARACTER: nothing where a stream's volume is set says who
 * is speaking, and DJ K is its standing voice. */
static inline int mix_stream_level(int stream, int jingle, int event_speech)
{
    if (stream == 3) return MIX_EFFECTS;
    if (stream == 2) return MIX_CHARACTER;
    return stream == 1 && event_speech && !jingle ? MIX_CHARACTER : MIX_MUSIC;
}

/* A volume at a level: percent of the amplitude, as VOLUME counts. unit is
 * 2000 for hundredths of a decibel and 200 for tenths. */
static inline int mix_lower(int volume, int percent, int unit, int silent)
{
    if (percent >= 100 || volume <= silent) return volume;
    if (percent <= 0) return silent;
    volume += (int)lround(unit * log10(percent / 100.0));
    return volume < silent ? silent : volume;
}
static inline int mix_bank_volume(int volume, int percent) { return mix_lower(volume, percent, 2000, MIX_BANK_SILENT); }
static inline int mix_stream_volume(int volume, int percent) { return mix_lower(volume, percent, 200, MIX_STREAM_SILENT); }

/* What each sound was started with, before its level. The game sets a sound's
 * volume only as it starts it, so one that loops has to be sent its volume
 * again when a level changes. A cutscene has one bank of its own at a time. */
#define MIX_BANKS 59            /* 0 to 57, and the cutscene's */
#define MIX_SOUNDS 64
#define MIX_NONE INT16_MIN
typedef struct {
    int16_t asked[MIX_BANKS][MIX_SOUNDS];
    uint32_t event_bank;
    int ready;
} MixSounds;

static inline void mix_clear(MixSounds *m, int slot)
{
    int i;
    for (i = 0; i < MIX_SOUNDS; i++) m->asked[slot][i] = MIX_NONE;
}
/* Returns 1 the first time a sound is asked for. */
static inline int mix_remember(MixSounds *m, uint32_t bank, uint32_t sound, int volume)
{
    int slot = (int)bank, i, first;
    if (!m->ready) {
        for (i = 0; i < MIX_BANKS; i++) mix_clear(m, i);
        m->ready = 1;
    }
    if (bank >= MIX_BANK_EVENTS) {
        slot = MIX_BANKS - 1;
        if (m->event_bank != bank) { mix_clear(m, slot); m->event_bank = bank; }
    } else if (bank >= MIX_BANKS - 1) return 0;
    if (sound >= MIX_SOUNDS) return 0;
    first = m->asked[slot][sound] == MIX_NONE;
    m->asked[slot][sound] = (int16_t)(volume < MIX_BANK_SILENT ? MIX_BANK_SILENT : volume > 0 ? 0 : volume);
    return first;
}
/* The next sound from *at on, or 0 at the end. */
static inline int mix_next(const MixSounds *m, int *at, uint32_t *bank, uint32_t *sound, int *volume)
{
    for (; m->ready && *at < MIX_BANKS * MIX_SOUNDS; ++*at) {
        const int slot = *at / MIX_SOUNDS, i = *at % MIX_SOUNDS;
        if (m->asked[slot][i] == MIX_NONE) continue;
        *bank = slot == MIX_BANKS - 1 ? m->event_bank : (uint32_t)slot;
        *sound = (uint32_t)i;
        *volume = m->asked[slot][i];
        ++*at;
        return 1;
    }
    return 0;
}

#endif /* JSRF_VOLUME_MIXER_H */
