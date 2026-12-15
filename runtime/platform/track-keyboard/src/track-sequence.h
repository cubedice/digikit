#ifndef DK_TRACK_SEQUENCE_H
#define DK_TRACK_SEQUENCE_H

#include "track-service.h"

bool tk_sequence_native_play(uint32_t pattern, uint8_t track, uint8_t step, bool midi,
                             TkSeed *seed);

typedef struct {
    uint32_t steps[TK_TRACKS][TK_STEPS / 32];
} TkSequencePolicy;

/* Snapshot track eligibility on the service task. */
/* A NULL pattern samples the one audible now or selected while stopped. */
uint64_t tk_service_sequence_backends(const TkPattern *pattern);
void tk_service_sequence_policy(TkSequencePolicy *policy);
void tk_service_sequence_policy_for(TkSequencePolicy *policy, const TkPattern *pattern);
void tk_service_end_seed(uint8_t track);

enum { TK_SEQUENCE_TARGETS = 3 };

typedef struct {
    uintptr_t address;
    const TkPattern *pattern;
    uint16_t blocked_tracks;
} TkSequenceTarget;

typedef struct {
    uint32_t address, kit;
} TkSequenceNativeTarget;

enum { TK_SEQUENCE_AUDIO, TK_SEQUENCE_MIDI, TK_SEQUENCE_SOURCES };
enum { TK_RETRIG_NONE, TK_RETRIG_SEQUENCE, TK_RETRIG_MANUAL, TK_RETRIG_LIVE };

typedef struct {
    uint8_t pitch, velocity, length;
} TkSequenceNote;

enum { TK_NATIVE_LOCKS_PER_HIT = 71 };

typedef struct {
    uint16_t parameter, value;
} TkSequenceLock;

typedef struct {
    uintptr_t sound;
    uint32_t flags;
    uint8_t count, pool_sound; /* Native Sound-lock index plus one. */
    TkSequenceLock locks[TK_NATIVE_LOCKS_PER_HIT];
} TkSequenceAudio;

typedef struct {
    uintptr_t pattern;
    uint8_t track, step, count;
    bool parameters_only : 1, inherited_length : 1;
    uint8_t retrig;
    int8_t velocity_delta;
    uint8_t progression_step;
    uint32_t retrig_id;
    TkSequenceNote notes[TK_NOTES];
    TkSequenceAudio audio;
} TkSequenceHit;

typedef struct {
    uint8_t write[TK_SEQUENCE_SOURCES];
} TkSequenceQueueEnds;

/* These queues have one native producer each. The service task consumes them.
 * A zero-note hit ends the previous phrase while stock plays the new trig.
 */
bool tk_sequence_offer(uint8_t source, const TkSequenceHit *hit);
bool tk_sequence_wants_seed(uintptr_t pattern, uint8_t track, uint8_t step);
bool tk_sequence_init(void);
bool tk_sequence_fw_init(void);
void tk_sequence_reset(void);
void tk_sequence_prepare(const TkSequenceTarget *targets, unsigned count);
const TkSequenceAudio *tk_sequence_audio(uint8_t track);
void tk_sequence_drain(uintptr_t pattern, bool running, uint16_t muted,
                       const uint32_t lengths[128]);
/* Pair a queue boundary with the live transport before deciding to discard
 * stopped events. A START after this snapshot can publish the next hit. */
TkSequenceQueueEnds tk_sequence_queue_ends(void);
/* Tell the service which trigs have a note hit queued (tk_service_seed_due). Call it before the tick that precedes a drain. */
void tk_sequence_due(void);
void tk_sequence_drain_through(uintptr_t pattern, bool running, uint16_t muted,
                               const uint32_t lengths[128], TkSequenceQueueEnds ends);

void tk_sequence_poll(uint32_t pattern, bool running);
void tk_sequence_native_targets(TkSequenceNativeTarget targets[TK_SEQUENCE_TARGETS]);
int tk_sequence_target_kind(uint32_t kit, uint8_t track);
void tk_sequence_set_midi(uint8_t track, bool midi);
void tk_sequence_set_relay(uint8_t track, bool relay);

/* Read the stock audio root or MIDI chord for the selected note trig. */
uint8_t tk_sequence_native_pitches(uint32_t pattern, uint8_t track, uint8_t step, bool midi,
                                   uint8_t pitches[4]);

enum { TK_PROG_FILL_UNAVAILABLE = -1, TK_PROG_FILL_TIMING = -2 };
/* Write native note trigs linked to the pattern anchors and return the count. */
/* `every`: also a trig on each multiple of that many pattern steps, zero for the changes alone.
 * `level`: every trig has the first chord's root pitch, the floor a LEAD track voices from. */
int tk_progression_fill_track(uint32_t pattern, uint8_t track, const TkPattern *progression,
                              unsigned every, bool level);
/* Map a native track step to the pattern's master grid, or -1 if unsupported.
 * A longer position holds the last progression step. */
int tk_progression_master_step(uint32_t pattern, uint8_t track, uint8_t step);
/* The pattern's master length in steps, at most the 128 the progression covers. */
unsigned tk_progression_length(uint32_t pattern);
unsigned tk_progression_step_ticks(uint32_t pattern);
/* Read and map the selected pattern's native step-record cursor, or -1 outside step record. */
int tk_progression_step_cursor(uint8_t track);
/* The track keyboard queues a note of its own for `track` itself. Call it with interrupts
 * masked, before the note is queued. */
void tk_fw_seq_seed_expect(uint8_t track, uint8_t pitch);

#endif
