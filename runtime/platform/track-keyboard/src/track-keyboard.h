#ifndef DK_TRACK_KEYBOARD_H
#define DK_TRACK_KEYBOARD_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "performance.h"

#define TK_NOTES 16
#define TK_INPUT_KEYS (2 * TK_NOTES)
#define TK_KEYS (TK_INPUT_KEYS + TK_NOTES)
#define TK_CANDIDATES (4 * TK_NOTES)
#define TK_TICKS_PER_QUARTER 21600000u

static inline int tk_clamp(int value, int low, int high)
{
    return value < low ? low : value > high ? high : value;
}

enum { TK_RATE_7Q = 17, TK_RATE_5Q };

enum TkOrder {
    TK_ORDER_PLAY,
    TK_ORDER_UP,
    TK_ORDER_DOWN,
    TK_ORDER_UPDN,
    TK_ORDER_RANDOM,
    TK_ORDER_PATTERN
};
enum TkReset { TK_RESET_TRIG, TK_RESET_PATTERN, TK_RESET_CONTINUE };
enum TkChord {
    TK_CHORD_PLAY,
    TK_CHORD_MAJ,
    TK_CHORD_MAJ6,
    TK_CHORD_SUS2,
    TK_CHORD_MIN6,
    TK_CHORD_MIN,
    TK_CHORD_SUS4,
    TK_CHORD_ADD9,
    TK_CHORD_DOM7,
    TK_CHORD_DIM,
    TK_CHORD_MIN7,
    TK_CHORD_USER,
    TK_CHORD_MAJ7,
    TK_CHORD_AUG,
    TK_CHORD_BUILD,
    TK_CHORD_PROG,       /* The pattern's chord, voiced in full. */
    TK_CHORD_PROG_ROOT,  /* Its root alone: a bass line under the chords. */
    TK_CHORD_PROG_TONE,  /* One of its notes, chosen by the trig's pitch. */
    TK_CHORD_PROG_SCALE, /* Fold the keyboard to its scale. Played pitches stay literal. */
    TK_CHORD_COUNT
};

/* The progression supplies the voicing or keyboard layout. */
static inline bool tk_chord_follows(uint8_t chord)
{
    return chord >= TK_CHORD_PROG && chord < TK_CHORD_COUNT;
}
/* These modes sound one note per key without requiring POLY. */
static inline bool tk_chord_single(uint8_t chord)
{
    return chord == TK_CHORD_PROG_ROOT || chord == TK_CHORD_PROG_TONE ||
           chord == TK_CHORD_PROG_SCALE;
}
/* The recorder can group these pitches directly into a multi-note trig. */
static inline bool tk_chord_literal(uint8_t chord)
{
    return chord == TK_CHORD_PLAY || chord == TK_CHORD_PROG_SCALE;
}
/* LEAD keeps a pattern chord within the octave above the played pitch, so chord
 * changes move each voice as little as possible. Other chords voice it as CLOSE. */
enum TkVoicing { TK_VOICE_CLOSE, TK_VOICE_OPEN, TK_VOICE_INV1, TK_VOICE_INV2, TK_VOICE_LEAD };
enum TkLane { TK_DIRECT, TK_ARP };
enum TkSource { TK_PANEL, TK_USB, TK_DIN, TK_SEQUENCER };
/* Virtual panel input kept separate from local keys, followers and previews. */
enum { TK_SPLIT_CHANNEL = 12, TK_LEAD_CHANNEL = 13 };

enum TkBuildType { TK_BUILD_AUTO, TK_BUILD_DIM, TK_BUILD_MIN, TK_BUILD_MAJ, TK_BUILD_SUS };
enum TkBuildExtension {
    TK_BUILD_TRI,
    TK_BUILD_6,
    TK_BUILD_7,
    TK_BUILD_M7,
    TK_BUILD_ADD9,
    TK_BUILD_9
};
enum {
    TK_BUILD_NOTES = 4,
    TK_BUILD_MINOR_C = 13,
    TK_BUILD_LAST_KEY = 24,
    TK_BUILD_MAX_INV = 3,
    TK_BUILD_AUTO_INV = TK_BUILD_MAX_INV + 1
};

typedef struct {
    uint8_t type, extension, key; /* Key: 0 off, then C through B major and natural minor. */
    int8_t inversion;
} TkBuild;

static inline bool tk_valid_build(TkBuild build)
{
    return build.type <= TK_BUILD_SUS && build.extension <= TK_BUILD_9 &&
           build.key <= TK_BUILD_LAST_KEY && build.inversion >= -TK_BUILD_MAX_INV &&
           build.inversion <= TK_BUILD_AUTO_INV;
}

typedef struct {
    uint8_t arp, poly, order, gate, rate;
    int8_t octaves;
    uint8_t swing, reset, chord, voicing;
    uint8_t legacy_swing; /* CANOPY Sound's exact alternating interval deviation. */
    uint16_t strum_ms;
    uint8_t voices;
    /* A track that follows the pattern's chords (PROG, ROOT, TONE): zero takes the octave
     * of each trig or key, 1 to TK_FOLLOW_OCTAVES play in the octave from C1 on up. */
    uint8_t follow_octave;
} TkParams;
enum { TK_FOLLOW_OCTAVES = 8 };
/* Whether the keyboard plays the track, including the single-note modes. */
static inline bool tk_keyed(const TkParams *p)
{
    return p->arp || p->poly || tk_chord_single(p->chord);
}

typedef struct {
    uint8_t count, pitches[TK_BUILD_NOTES]; /* Ascending MIDI pitches. */
} TkVoicingReference;

enum { TK_CHORD_MEMORIES = 4 };

typedef struct {
    uint8_t count;
    int8_t intervals[TK_BUILD_NOTES];
} TkChordMemory;

static inline bool tk_valid_memory(const TkChordMemory *memory)
{
    if (memory->count > TK_BUILD_NOTES)
        return false;
    for (uint8_t i = 0; i < memory->count; ++i)
        if (memory->intervals[i] == INT8_MIN ||
            (i && memory->intervals[i] <= memory->intervals[i - 1]))
            return false;
    return true;
}

typedef struct {
    int8_t interval;
    uint8_t velocity;
} TkRecipeNote;

typedef struct {
    uint8_t count;
    TkRecipeNote notes[TK_NOTES];
} TkRecipe;

/* Resolve a named chord exactly as a native trig would voice it. */
bool tk_fixed_chord_recipe(const TkParams *params, uint8_t root, TkRecipe *out);

typedef struct {
    uint8_t pitch, velocity;
    uint32_t delay_us;
    uint64_t gate_ticks;
} TkSeedNote;

/* A series of changes to the one recorded root. The pitch word contains
 * four 7-bit MIDI pitches and a 4-bit count, in ascending order. */
typedef struct {
    uint32_t ticks, voicing;
} TkVoicingChange;

enum { TK_MAX_VOICING_CHANGES = TK_NOTES - 1 };

static inline unsigned tk_voicing_count(uint32_t voicing)
{
    return voicing >> 28;
}

static inline uint8_t tk_voicing_pitch(uint32_t voicing, unsigned index)
{
    return (uint8_t)((voicing >> (7u * index)) & 127u);
}

typedef struct {
    uint8_t count, change_count;
    uint8_t previous_step,
        next_step; /* One-based linked chord changes, zero for an ordinary phrase. */
    uint64_t length_ticks;
    union {
        TkSeedNote notes[TK_NOTES];
        struct {
            TkSeedNote root;
            TkVoicingChange changes[TK_MAX_VOICING_CHANGES];
        } revoice;
    };
} TkSeed;
_Static_assert(sizeof(TkSeedNote) + sizeof(TkVoicingChange) * TK_MAX_VOICING_CHANGES <=
                   sizeof(TkSeedNote) * TK_NOTES,
               "revoicing fits inside the existing seed note storage");

#define TK_COPIES 3 /* the most chord notes a backend plays as copies of one voice (finding 375) */

typedef struct {
    uint32_t token;
    uint8_t pitch, velocity, lane, on, lanes, glide_ticket;
    /* A chord the backend plays from this one note: the other notes, in semitones from it. */
    uint8_t copies;
    int8_t intervals[TK_COPIES];
    bool manual_retrig;
    bool independent_chord : 1, arp_pattern : 1;
} TkNoteEvent;
_Static_assert(sizeof(TkNoteEvent) == 16, "pattern routing fits the existing voice event");

/* Return false to decline an onset. Accept every release for any accepted onset.
 * Run all calls for one state in the same event task. Callbacks cannot re-enter it.
 */
typedef bool (*TkOutput)(void *context, const TkNoteEvent *event);

typedef struct {
    uint32_t id;
    uint8_t source, channel, pitch, velocity, glide_ticket;
    int8_t retrig_rate;
    bool down, stolen, tone;
    TkBuild build;
    TkChordMemory memory;
} TkKey;

typedef struct {
    uint8_t pitch, velocity, glide_ticket;
} TkPitch;

typedef struct {
    TkNoteEvent note;
    uint64_t order;
    bool sent;
} TkVoice;

typedef struct {
    TkParams params;
    TkPerformance performance;
    TkRecipe user;
    TkBuild build;
    TkVoicingReference build_reference;
    TkChordMemory memory;
    TkKey keys[TK_KEYS]; /* In physical press order, with pedal ownership. */
    uint16_t pedal[3];
    TkPitch direct[TK_NOTES], candidates[TK_CANDIDATES];
    TkVoice voices[TK_NOTES], arp_voice;
    TkVoice arp_extra[TK_BUILD_NOTES - 1];
    uint8_t arp_extras, free_notes;
    bool tied, reverse, alternate;
    uint32_t strum_due;
    uint64_t clock, time_us, next, arp_off, cycle, strum_start;
    uint64_t seed_start, seed_time_us;
    uint64_t voice_order;
    uint32_t serial, rng, remainder, interval_remainder;
    uint16_t bpm;
    uint8_t key_count, direct_count, candidate_count, cursor, last_pitch, strum_index;
    uint8_t voice_limit;
    /* Chord notes the backend can play as copies of one voice (0: one voice per note), and the shape of the direct chord. */
    uint8_t copies, direct_copies;
    int8_t direct_intervals[TK_COPIES];
    bool playing, swung, have_last, have_cycle, blend, muted;
    TkSeed seed;
    uint16_t seed_started;
    uint8_t seed_change;
    TkOutput output;
    void *context;
} TkState;

TkParams tk_defaults(void);
bool tk_valid(const TkParams *params);
bool tk_valid_recipe(const TkRecipe *recipe);
/* Resolve up to four pitches in sounding order, relative to the root. */
TkRecipe tk_build_chord(TkBuild build, uint8_t root, uint8_t limit);
TkRecipe tk_memory_chord(const TkChordMemory *memory, uint8_t root, uint8_t limit);
/* Choose a concrete inversion for AUTO against the preceding live voicing. */
TkBuild tk_resolve_build(TkBuild build, uint8_t root, uint8_t limit,
                         const TkVoicingReference *reference);
/* Pitch-class bits for the key; with KEY off, every pitch class is available. */
uint16_t tk_build_scale(uint8_t key);
uint8_t tk_build_limit(const TkState *state);
uint8_t tk_pattern_pitches(const TkState *s, TkPitch notes[TK_NOTES]);
TkRecipe tk_held_build(const TkState *state, uint8_t root);
/* The sounding chord of a Split row's key, empty for any other key. */
TkRecipe tk_row_chord(const TkState *state, const TkKey *key);

/* The pitch classes of a chord's notes, bit 0 for its root. */
static inline uint16_t tk_recipe_classes(const TkRecipe *chord)
{
    uint16_t classes = 0;
    for (uint8_t i = 0; i < chord->count; ++i)
        classes |= (uint16_t)(1u << ((chord->notes[i].interval + 132) % 12));
    return classes;
}

/* Every note of a chord memory, as the chord builder's functions take a chord. */
static inline TkRecipe tk_memory_recipe(const TkChordMemory *memory)
{
    TkRecipe recipe = {.count = memory->count};
    for (uint8_t i = 0; i < memory->count; ++i)
        recipe.notes[i].interval = memory->intervals[i];
    return recipe;
}

/* The type key that names a chord's quality, from its third and fifth, or
 * TK_BUILD_AUTO for fewer than two notes or no such quality. */
static inline uint8_t tk_recipe_type(const TkRecipe *chord)
{
    uint16_t classes = tk_recipe_classes(chord);
    if (chord->count < 2)
        return TK_BUILD_AUTO;
    if ((classes & 0x48u) == 0x48u)
        return TK_BUILD_DIM;
    if (classes & 0x8u)
        return TK_BUILD_MIN;
    if (classes & 0x10u)
        return TK_BUILD_MAJ;
    return classes & 0x24u ? TK_BUILD_SUS : TK_BUILD_AUTO;
}
/* BUILD settings are read only at note-on. A held root keeps its voicing. */
void tk_set_build(TkState *state, TkBuild build);
void tk_set_memory(TkState *state, const TkChordMemory *memory);
bool tk_press_row(TkState *s, uint32_t id, uint8_t pitch, uint8_t velocity,
                  const TkChordMemory *chord);
/* Apply the current builder settings to held live roots. Sequencer seeds keep their snapshot. */
void tk_revoice_build(TkState *state);
/* Move held full chords to the next pattern chord without retuning folded notes.
 * Tonic 12 keeps each held root when there is no active chord. */
void tk_revoice_progression(TkState *state, uint8_t tonic, const TkChordMemory *memory);
/* The chord's pitch classes placed in the octave that starts at `floor`, as intervals
 * from it. No classes give the floor pitch alone. */
TkChordMemory tk_window_memory(uint16_t pitch_classes, uint8_t floor);
/* LEAD: held full chords keep their played pitch as the floor of the next chord. */
void tk_revoice_window(TkState *state, uint16_t pitch_classes);
bool tk_rate_division(uint8_t rate, uint8_t *numerator, uint8_t *denominator);
void tk_init(TkState *state, TkOutput output, void *context);
void tk_set_backend(TkState *state, uint8_t max_voices, bool mix_direct_and_arp);
/* A chord without strum then sounds as its first note, with the other notes (up to `copies`) as copies of that note's voice. */
void tk_set_copies(TkState *state, uint8_t copies);
bool tk_configure(TkState *state, const TkParams *params, const TkRecipe *user);
/* Update RATE, ORDR and OCTS for upcoming onsets, leaving an in-flight gate intact. */
void tk_arp_traversal(TkState *state, const TkParams *params);
bool tk_press(TkState *state, uint8_t source, uint8_t channel, uint32_t id, int pitch,
              int velocity);
/* Accepted live keys carry a native articulation ticket through their resolved voices. */
bool tk_press_gesture(TkState *state, uint8_t source, uint8_t channel, uint32_t id, int pitch,
                      int velocity, uint8_t ticket, int8_t retrig_rate);
/* A folded panel press or a chord-tone key contributes one pitch, released by its usual key ID. */
bool tk_press_tone(TkState *state, uint8_t source, uint8_t channel, uint32_t id, int pitch,
                   int velocity, uint8_t ticket, int8_t retrig_rate);
void tk_release(TkState *state, uint8_t source, uint8_t channel, uint32_t id);
void tk_pedal(TkState *state, uint8_t source, uint8_t channel, bool down);
void tk_clear_source(TkState *state, uint8_t source, uint8_t channel);
void tk_panic(TkState *state);
void tk_mute_output(TkState *state, bool muted);
void tk_retire_arp(TkState *state);
/* Manual RETRIGS owns one stock-pitch voice and shares live note identities. */
void tk_manual_retrig_voice(TkState *state, TkVoice *voice, uint8_t pitch, uint8_t velocity);
bool tk_retrig_live(TkState *state, uint8_t root);
/* One resolved trig. Length/gate zero means unlimited; delay is from its onset. */
bool tk_seed_valid(const TkSeed *seed);
bool tk_seed(TkState *state, const TkSeed *seed);
void tk_stop_seed(TkState *state);
void tk_stop_transport(TkState *state);
void tk_pattern_boundary(TkState *state);
/* bpm is in 1/120 BPM units. Zero or out of range retains the last valid value. */
bool tk_valid_tempo(uint16_t bpm);
void tk_tick(TkState *state, uint32_t elapsed_us, uint16_t bpm);

#endif
