#ifndef DK_TRACK_SERVICE_H
#define DK_TRACK_SERVICE_H

#include "track-config.h"
#include "split.h"

/* Backend registration and event dispatch belong to one firmware task. MIDI and
 * sequencer interrupt adapters enqueue inputs for that task before calling it.
 */
typedef bool (*TkTrackOutput)(void *context, uint8_t track, const TkNoteEvent *event);

typedef bool (*TkTrackAvailable)(uint8_t track);
typedef bool (*TkTrackInherit)(uint8_t track, TkTrackConfig *config);
typedef bool (*TkTrackPrepare)(uint8_t track, TkParams *params, TkRecipe *recipe, TkSeed *seed,
                               bool recorded, uint16_t *pinned_controls);

typedef struct {
    TkTrackOutput output;
    void *context;
    uint8_t voices;
    bool blend, live_native;
    TkTrackInherit inherit;
    TkTrackAvailable available;
    TkTrackPrepare prepare_seed;
    bool (*seed_waiting)(uint8_t track); /* A direct sequenced onset is waiting for a helper. */
} TkTrackBackend;

/* The pattern adapter owns this storage and supplies a stable pointer for the
 * active edit pattern. Its save/copy hooks serialize before reusing it.
 */
#define TK_LOCKED_STEPS 128
#define TK_RECORDED_STEPS 32
#define TK_PATTERN_HEADER 16
#define TK_PATTERN_CHORDS 16
#define TK_PATTERN_CHORD_BYTES (3 + TK_BUILD_NOTES)
#define TK_SPLIT_BYTES 8
#define TK_PATTERN_BYTES                                                                           \
    (TK_PATTERN_HEADER + TK_TRACKS * TK_CONFIG_BYTES + TK_LOCKED_STEPS * 64 +                      \
     TK_RECORDED_STEPS * (3 + TK_NOTES * 17) + 5 + TK_PATTERN_CHORDS * TK_PATTERN_CHORD_BYTES +    \
     TK_PERFORMANCE_BYTES + TK_SPLIT_BYTES)
typedef struct {
    uint16_t index; /* track * TK_STEPS + step + 1. Zero is unused. */
    TkStepLocks locks;
} TkPatternStep;

typedef struct {
    uint16_t index; /* Same step identity as TkPatternStep. */
    TkSeed seed;    /* Phrase length is supplied by the native trig. */
} TkPatternSeed;

typedef struct {
    TkStepLocks locks;
    TkSeed seed;
} TkStepAttachment;

enum TkAttachmentResult { TK_ATTACH_OK, TK_ATTACH_INVALID, TK_ATTACH_FULL };

typedef struct {
    uint8_t chord, voicing;
    uint16_t strum_ms;
    TkRecipe user;
    TkBuild build;
    TkVoicingReference build_reference;
    TkChordMemory memory;
    uint8_t build_limit;
} TkRecordedShape;

typedef struct {
    uint8_t step;
    uint8_t root; /* A note, C as 0. A chord has no octave: each track that plays it gives one. */
    TkChordMemory voicing;
} TkPatternChord;

static inline uint16_t tk_pattern_chord_classes(const TkPatternChord *chord)
{
    uint16_t classes = 0;
    for (uint8_t i = 0; chord && i < chord->voicing.count; ++i)
        classes |= (uint16_t)(1u << ((132 + chord->root + chord->voicing.intervals[i]) % 12));
    return classes;
}

typedef struct {
    uint8_t source, path, grid; /* Legacy source and path round-trip only. Grid is SNAP in steps. */
} TkNetConfig;

static inline bool tk_net_config_valid(TkNetConfig net)
{
    return net.source <= TK_TRACKS && net.path < 3 && net.grid && net.grid <= 16 &&
           !(net.grid & (net.grid - 1));
}

typedef struct {
    TkTrackConfig tracks[TK_TRACKS];
    TkPatternStep steps[TK_LOCKED_STEPS];
    TkPatternSeed seeds[TK_RECORDED_STEPS];
    uint8_t chord_count;
    TkPatternChord chords[TK_PATTERN_CHORDS]; /* Ordered by zero-based pattern step. */
    TkNetConfig net;
    TkSplitConfig split;
} TkPattern;

typedef struct {
    const TkPattern *pattern;
    uint32_t edit_generation;
    TkRecipe recipe;
    uint8_t track, step, first_pitch;
    bool open, learn, step_scope, clear;
} TkNotesDraft;

void tk_pattern_init(TkPattern *pattern);
bool tk_pattern_has_track(const TkPattern *pattern, uint8_t track);
bool tk_pattern_can_copy_track(const TkPattern *destination, uint8_t to, const TkPattern *source,
                               uint8_t from);
bool tk_pattern_copy_track(TkPattern *destination, uint8_t to, const TkPattern *source,
                           uint8_t from);
const TkPatternChord *tk_pattern_chord_exact(const TkPattern *pattern, uint8_t step);
/* The most recent change at or before this step, or NULL before the first change. */
const TkPatternChord *tk_pattern_chord_at(const TkPattern *pattern, uint8_t step);
/* A NULL voicing clears the change at this step. */
bool tk_pattern_set_chord(TkPattern *pattern, uint8_t step, uint8_t root,
                          const TkChordMemory *voicing);
bool tk_pattern_step_attachment(const TkPattern *pattern, uint8_t track, uint8_t step,
                                TkStepAttachment *out);
bool tk_pattern_set_attachment(TkPattern *pattern, uint8_t track, uint8_t step,
                               const TkStepAttachment *attachment);
enum TkAttachmentResult tk_pattern_attach_batch(TkPattern *pattern, uint8_t track,
                                                const int32_t *steps, uint8_t count,
                                                const TkStepAttachment *attachments, bool commit,
                                                bool *changed);
const TkSeed *tk_pattern_seed(const TkPattern *pattern, uint8_t track, uint8_t step);
bool tk_pattern_set_seed(TkPattern *pattern, uint8_t track, uint8_t step, const TkSeed *seed);
bool tk_service_store_edit_seed(uint8_t track, uint8_t step, const TkSeed *seed,
                                const TkRecordedShape *shape);
bool tk_service_edit_shape(uint8_t track, TkRecordedShape *shape);
bool tk_service_capture_slot(uint8_t track, uint8_t step);
bool tk_service_capture_split(uint8_t track, const int32_t steps[2], TkStepAttachment parts[2],
                              const TkRecordedShape shapes[2]);
/* Ordered settings and step locks for a pattern save transaction. The firmware
 * adapter supplies project/pattern identity and owns the durable write.
 */
size_t tk_pattern_encoded_size(const TkPattern *pattern);
/* Bytes written, or zero on failure. A partial record has no TKPT marker. */
size_t tk_pattern_encode_into(const TkPattern *pattern, uint8_t *data, size_t capacity);
bool tk_pattern_encode(const TkPattern *pattern, uint8_t *data, size_t size);
bool tk_pattern_decode(TkPattern *pattern, const uint8_t *data, size_t size);
bool tk_service_init(void);
void tk_service_edit_pattern(TkPattern *pattern);
void tk_service_edit_address(uint32_t address, const TkPattern *pattern);
void tk_service_play_address(uint32_t address, const TkPattern *pattern);
void tk_service_play_address_at(uint32_t address, const TkPattern *pattern, uint8_t position);
void tk_service_play_pattern(const TkPattern *pattern);
void tk_service_set_voice_capacity(uint8_t track, uint8_t voices);
/* How many chord notes the track's backend plays as copies of one voice (tk_set_copies; 0 for every backend but a stock sample machine's). */
void tk_service_set_copies(uint8_t track, uint8_t copies);
uint16_t tk_service_helpers(uint8_t track);
bool tk_service_assign_helpers(uint8_t track, uint16_t request, uint16_t selectable);
bool tk_service_set_backend(uint8_t track, const TkTrackBackend *backend);
const TkTrackConfig *tk_service_active_config(uint8_t track);
/* Sync live scheduling to the inherited Sound and return the DSP lane mask
 * (PAD 1, ARP 2, zero while the Sound is unavailable). */
unsigned tk_service_sync_lanes(uint8_t track);
/* Playback offsets for BUILD. Zero depth gives the saved chord memory and key. */
void tk_service_harmony_mod(uint8_t track, int8_t memory_delta, int8_t key_delta);
void tk_service_pattern_mod(uint8_t track, int8_t delta);
bool tk_service_enabled(uint8_t track);
/* Resolve a physical pad in the native folded layout from absolute pitch classes. */
int tk_fold_pitch(uint16_t pitch_classes, uint8_t base, uint8_t key);
uint16_t tk_service_build_keys(uint8_t track, uint8_t *type);
/* Resolve pitches and LED accents together from the same step. A PROG or ROOT
 * track can have a different keyboard tonic and chord root. */
typedef struct {
    uint16_t chord;
    uint8_t root, tonic;
} TkFold;
uint16_t tk_service_fold_notes(uint8_t track, uint8_t step, TkFold *fold);
/* Only tracks whose sounding pitches follow the progression need revoicing. */
bool tk_service_follows_progression(uint8_t track);
/* Includes SCALE, which follows only on the keyboard. Otherwise TK_CHORD_PLAY. */
uint8_t tk_service_progression_mode(uint8_t track);
void tk_service_progression_position(uint8_t step);
bool tk_service_press(uint8_t track, uint8_t source, uint8_t channel, uint32_t id, uint8_t pitch,
                      uint8_t velocity);
enum { TK_RETRIG_TRACK_DEFAULT = -2 };
bool tk_service_play_press(uint8_t track, uint8_t source, uint8_t channel, uint32_t id,
                           uint8_t pitch, uint8_t velocity, int rate);
bool tk_service_panel_tone(uint8_t track, uint32_t id, uint8_t pitch, uint8_t velocity,
                           bool performance, int rate);
int tk_service_split(uint8_t track, uint8_t base, uint8_t pad);
bool tk_service_free_note(uint8_t track, uint8_t pitch);
void tk_service_live_retrig(uint8_t track, uint32_t ticket, uint8_t pitch);
void tk_service_live_shadow_due(uint8_t track, uint8_t ticket, uint8_t pitch, bool on);
void tk_service_live_shadow_clear(uint8_t track, bool sequenced);
void tk_service_release(uint8_t track, uint8_t source, uint8_t channel, uint32_t id);
void tk_service_pedal(uint8_t track, uint8_t source, uint8_t channel, bool down);
void tk_service_cancel_track(uint8_t track);
void tk_service_clear_source(uint8_t track, uint8_t source, uint8_t channel);
bool tk_service_selector(uint8_t track, bool active, int8_t *octave, int8_t *channel);
bool tk_service_write_selector(uint8_t track, int8_t octave, int8_t channel);
void tk_service_select_chord(uint8_t track, enum TkChord chord);
bool tk_service_seed(uint8_t track, uint8_t step, const TkSeed *seed);
bool tk_service_seed_at(const TkPattern *pattern, uint32_t address, uint8_t track, uint8_t step,
                        const TkSeed *seed, bool inherited_length);
bool tk_service_seed_for(const TkPattern *pattern, uint8_t track, uint8_t step, const TkSeed *seed,
                         bool inherited_length);
void tk_service_tick(uint32_t elapsed_us, uint16_t bpm);
void tk_service_manual_retrig(uint8_t track, bool held);
uint32_t tk_service_manual_retrig_id(uint8_t track);
void tk_service_manual_retrig_note(uint8_t track, uint32_t id, uint8_t pitch, uint8_t velocity);
void tk_service_retrig_seed(const TkPattern *pattern, uint8_t track, uint8_t step,
                            const TkSeed *seed, int8_t velocity_delta, bool inherited_length);
void tk_service_boundary(void);
void tk_service_stop(void);

bool tk_trig_ready(uint8_t track);
uint8_t tk_trig_voice_capacity(uint8_t track);
int tk_trig_arp_pitch(uint8_t track, uint32_t *token);
uint8_t tk_trig_pitches(uint8_t track, TkPitch notes[TK_NOTES]);
bool tk_trig_fixed_notes(const TkParams *params, uint8_t track, int held, char *heading,
                         char *notes);
/* The KEYS page's keyboard: the pitch classes the track sounds (bit c for c = pitch % 12; a chord the backend plays as copies of one
 * voice shows every note), and in *held those of its held keys. */
uint16_t tk_trig_pitch_display(uint8_t track, uint16_t *held);
uint8_t tk_trig_held_pitches(uint8_t track, uint8_t pitches[TK_NOTES]);
bool tk_trig_display(uint8_t track, TkParams *out);
/* Current note count, or -1 outside LEARN. Only the painter needs a copy. */
int tk_trig_learn_read(uint8_t track, TkNotesDraft *out);
void tk_trig_learn_finish(uint8_t track, bool save);
bool tk_trig_performance(uint8_t track, TkPerformance *p, bool write);
bool tk_trig_build_display(uint8_t track, TkBuild *build, int *root, TkRecipe *voiced);
bool tk_trig_build_edit(uint8_t track, TkBuild *out);
/* Ordinary steps address the editor. These two read-only positions address
 * the playing pattern, including the return to a change on step one. */
enum { TK_PROG_CURRENT = TK_STEPS, TK_PROG_NEXT };
bool tk_trig_progression_read(uint8_t step, bool exact, uint8_t *root, TkChordMemory *voicing);
TkRecipe tk_trig_progression_recipe(uint8_t position, uint8_t voicing, uint8_t *pitch);
bool tk_trig_progression_write(uint8_t step, uint8_t root, const TkChordMemory *voicing);
bool tk_trig_progression_memory(uint8_t track, uint8_t slot, TkChordMemory *out);
/* Sound one chord at pitch, ignoring step. OR TK_AUDITION_SEQUENCE into track
 * for a stopped, one-pass preview with an optional draft at chord->step.
 * Older services reject the flagged track as out of range. */
enum { TK_AUDITION_SEQUENCE = 0x80 };
bool tk_trig_progression_audition(uint8_t track, uint8_t pitch, const TkPatternChord *chord);
/* Kept for firmware images using the original service vector. */
bool tk_trig_progression_fill(uint8_t track, uint8_t every);
/* Edits of the whole progression. Each returns a count or a step, or -1 when it does not fit. */
enum TkProgressionEdit {
    TK_PROG_COPY,         /* Keep every change for a paste, in this or another pattern. */
    TK_PROG_PASTE,        /* Add the kept changes from `step` on. */
    TK_PROG_TRANSPOSE,    /* Move every chord by `amount` semitones, round the twelve notes. */
    TK_PROG_NUDGE,        /* Move the change at `step` by `amount` steps onto a free step. */
    TK_PROG_ROTATE,       /* Move every change by `amount` steps around the pattern length. */
    TK_PROG_LENGTH,       /* The length of the edited pattern in steps. It changes nothing. */
    TK_PROG_PREVIEW_STEP, /* Read the independent audition cursor, -1 when stopped. */
    /* High/low halves: milliseconds per step and left in this step, or -1. */
    TK_PROG_PREVIEW_TIME,
    /* High half: step duration in ms. Low bytes: exclusive end and start
     * of the playing chord, or -1 if there is no chord to follow. */
    TK_PROG_PLAY_SPAN,
    /* Pass the audition track in step. Read the live master step, -1 for ordinary
     * editing or TK_PROG_GRID_RECORDING. Nonzero amount samples native note timing. */
    TK_PROG_RECORD_POSITION,
};
enum { TK_PROG_GRID_RECORDING = -2 };
int tk_trig_progression_edit(uint8_t edit, uint8_t step, int amount);
/* The KEY of the track's chord builder, zero when off. */
uint8_t tk_trig_progression_key(uint8_t track);
/* While the pattern plays: its step, with the pattern length in the high byte. Otherwise -1. */
int tk_trig_progression_now(void);
/* Pass zero to read the step spacing. A zero return means the operation failed. */
uint8_t tk_trig_snap(uint8_t grid);
/* The sequencer has queued a note hit of the trig at `step` of `track` in the pattern at `address`. A seed that hands its
 * notes to that trig (a linked chord change) waits for it: the next tick leaves that seed's clock where it is, so the drain
 * after the tick finds the seed still held, however late the poll runs. */
void tk_service_seed_due(uint32_t address, uint8_t track, uint8_t step);
bool tk_service_seed_at_position(const TkPattern *pattern, uint32_t address, uint8_t track,
                                 uint8_t step, uint8_t position, const TkSeed *seed,
                                 bool inherited_length);
bool tk_trig_build_write(uint8_t track, const TkBuild *build);
uint8_t tk_trig_memories(uint8_t track, uint8_t *selected);
bool tk_trig_memory_store(uint8_t track, uint8_t slot);
bool tk_trig_memory_recall(uint8_t track, uint8_t slot);
bool tk_service_build_type(uint8_t track, uint8_t source, uint8_t channel, uint32_t id,
                           uint8_t type, bool down);
bool tk_service_select_key(uint8_t track, uint8_t source, uint8_t channel, uint32_t id,
                           uint8_t pitch, bool down);
uint8_t tk_chord_view_track(void);
uint8_t tk_chord_view_root_base(uint8_t track);
void tk_chord_view_close(void);
bool tk_trig_write(uint8_t track, enum TkControl control, int value);
bool tk_trig_lock_display(uint8_t track, uint8_t step, TkParams *out, uint16_t *lock_mask);
bool tk_trig_lock_write(uint8_t track, uint8_t step, enum TkControl control, int value, bool clear);
bool tk_trig_lock_batch(uint8_t track, const uint32_t steps[4], enum TkControl control, int value,
                        bool clear);

bool tk_notes_open(uint8_t track, uint8_t step, bool step_scope, TkNotesDraft *draft);
void tk_notes_learn(TkNotesDraft *draft);
bool tk_notes_append(TkNotesDraft *draft, uint8_t pitch, uint8_t velocity);
bool tk_notes_commit(TkNotesDraft *draft);
bool tk_notes_play_commit(TkNotesDraft *draft, const TkSeed *expected, const TkSeed *edited);
bool tk_notes_timeline_read(const TkNotesDraft *draft, TkSeed *seed);
bool tk_notes_timeline_commit(TkNotesDraft *draft, const TkSeed *expected, const TkSeed *edited);
bool tk_notes_audition(const TkNotesDraft *draft, const TkRecipe *recipe, const TkSeedNote *root);
void tk_notes_stop_audition(void);

#endif
