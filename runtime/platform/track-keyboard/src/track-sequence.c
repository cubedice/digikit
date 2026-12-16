#include "track-sequence.h"
#include "track-memory.h"
#include "tk-seam.h"

#ifdef __m68k__
extern void *tk_trig_stock_alloc(uint32_t);
extern uint32_t pp_step_for_onset(uint32_t pattern);
extern uint32_t dkrt_irq_mask(void);
extern void dkrt_irq_restore(uint32_t);
#endif
extern uint32_t tk_pattern_fw_generation(uint32_t);

enum { QUEUE_CAPACITY = 32 };

/* Only the first eight bytes are needed for an end marker. A stock hit can
 * follow an onset in the same drain, before the track has an active seed. */
typedef struct {
    uintptr_t pattern;
    uint8_t track, step, count;
    bool parameters_only : 1, inherited_length : 1;
    uint8_t retrig : 2;
    union {
        uint8_t progression_step;
        int8_t velocity_delta;
        uint32_t retrig_id;
    };
    TkSequenceNote notes[TK_NOTES];
} TkQueuedHit;

_Static_assert(TK_RETRIG_LIVE < 4, "queued retrig kind fits two bits");
_Static_assert(sizeof(TkQueuedHit) <= 64, "keep Sound and lock storage out of the MIDI queue");

typedef struct {
    TkQueuedHit hits[QUEUE_CAPACITY];
    volatile uint8_t write, read;
} TkSequenceQueue;

typedef struct {
    uintptr_t address;
    const TkPattern *pattern;
    uint32_t generation;
    uint64_t backends;
    uint16_t blocked;
    TkSequencePolicy policy;
} TkPreparedSequence;

typedef struct {
    TkSequenceQueue queues[TK_SEQUENCE_SOURCES];
    /* Published and released with the corresponding audio queue slot. */
    TkSequenceAudio queued_audio[QUEUE_CAPACITY];
    TkSequenceAudio audio[TK_TRACKS];
    TkPreparedSequence prepared[2][TK_SEQUENCE_TARGETS];
} TkSequenceState;

static TkSequenceState *state;
static TkSequencePolicy policies[2];
static uint32_t policy_generation;
static uint64_t policy_backends;
static volatile uint8_t active_policy;
static volatile uint8_t active_prepared;
static volatile uintptr_t active_pattern;
static uintptr_t track_pattern[TK_TRACKS];
static bool was_running;

static void publish(void)
{
    __asm__ volatile("" ::: "memory");
}

bool tk_sequence_init(void)
{
    if (state)
        return true;
#ifdef __m68k__
    TkSequenceState *allocated = tk_trig_stock_alloc(sizeof *allocated);
    if (!allocated)
        return false;
    memset(allocated, 0, sizeof *allocated);
    publish();
    state = allocated;
#else
    static TkSequenceState test_state;
    state = &test_state;
#endif
    return true;
}

const TkSequenceAudio *tk_sequence_audio(uint8_t track)
{
    if (!state || track >= TK_TRACKS || !state->audio[track].sound)
        return NULL;
    return &state->audio[track];
}

static const TkPreparedSequence *prepared_pattern(uintptr_t address)
{
    if (!state || !address)
        return NULL;
    const TkPreparedSequence *targets = state->prepared[active_prepared];
    for (unsigned i = 0; i < TK_SEQUENCE_TARGETS; ++i)
        if (targets[i].address == address)
            return &targets[i];
    return NULL;
}

void tk_sequence_prepare(const TkSequenceTarget *targets, unsigned count)
{
    if (!state)
        return;
    uint8_t bank = active_prepared ^ 1u;
    const TkPreparedSequence *previous = state->prepared[active_prepared];
    if (!count && !previous[0].address)
        return;
    TkPreparedSequence *prepared = state->prepared[bank];
    unsigned used = 0, reused = 0;
    for (unsigned i = 0; i < count && used < TK_SEQUENCE_TARGETS; ++i) {
        const TkSequenceTarget *target = &targets[i];
        if (!target->address || !target->pattern || target->blocked_tracks == UINT16_MAX)
            continue;
        uint32_t generation = tk_pattern_fw_generation((uint32_t)target->address);
        uint64_t backends = tk_service_sequence_backends(target->pattern);
        const TkPreparedSequence *old = &previous[used];
        TkPreparedSequence *entry = &prepared[used++];
        if (old->backends == backends && old->address == target->address &&
            old->pattern == target->pattern && old->generation == generation &&
            old->blocked == target->blocked_tracks) {
            reused |= 1u << (used - 1u);
            continue;
        }
        entry->address = target->address;
        entry->pattern = target->pattern;
        entry->generation = generation;
        entry->backends = backends;
        entry->blocked = target->blocked_tracks;
        tk_service_sequence_policy_for(&entry->policy, target->pattern);
        for (uint8_t track = 0; track < TK_TRACKS; ++track)
            if (target->blocked_tracks & (UINT32_C(1) << track))
                memset(entry->policy.steps[track], 0, sizeof entry->policy.steps[track]);
    }
    if (reused == ((1u << used) - 1u) && (used == TK_SEQUENCE_TARGETS || !previous[used].address))
        return;
    for (unsigned i = 0; i < used; ++i)
        if (reused & (1u << i))
            prepared[i] = previous[i];
    for (unsigned i = used; i < TK_SEQUENCE_TARGETS; ++i)
        prepared[i].address = 0;
    publish();
    active_prepared = bank;
}

bool tk_sequence_wants_seed(uintptr_t pattern, uint8_t track, uint8_t step)
{
    if (!pattern || track >= TK_TRACKS || step >= TK_STEPS)
        return false;
    if (active_pattern == pattern)
        return (policies[active_policy].steps[track][step / 32] & (UINT32_C(1) << (step % 32))) !=
               0;
    const TkPreparedSequence *prepared = prepared_pattern(pattern);
    if (!prepared)
        return false;
    return (prepared->policy.steps[track][step / 32] & (UINT32_C(1) << (step % 32))) != 0;
}

static void copy_audio(TkSequenceAudio *to, const TkSequenceAudio *from)
{
    memcpy(to, from, offsetof(TkSequenceAudio, locks) + from->count * sizeof from->locks[0]);
}

bool tk_sequence_offer(uint8_t source, const TkSequenceHit *hit)
{
    if (!state || source >= TK_SEQUENCE_SOURCES || !hit || hit->track >= TK_TRACKS ||
        hit->step >= TK_STEPS || hit->count > TK_NOTES || hit->retrig > TK_RETRIG_LIVE)
        return false;
    if (hit->parameters_only && (source != TK_SEQUENCE_AUDIO || hit->retrig || hit->count))
        return false;
    bool audio =
        source == TK_SEQUENCE_AUDIO && !hit->retrig && (hit->count || hit->parameters_only);
    if (audio && hit->audio.count > TK_NATIVE_LOCKS_PER_HIT)
        return false;
    if (hit->retrig == TK_RETRIG_MANUAL || hit->retrig == TK_RETRIG_LIVE) {
        if (source != TK_SEQUENCE_AUDIO || !hit->retrig_id || hit->count != 1)
            return false;
    } else if (!hit->pattern ||
               (active_pattern != hit->pattern && !prepared_pattern(hit->pattern))) {
        return false;
    }
    for (uint8_t i = 0; i < hit->count; ++i)
        if (hit->notes[i].pitch > 127 || !hit->notes[i].velocity || hit->notes[i].velocity > 127 ||
            hit->notes[i].length > 127)
            return false;
    TkSequenceQueue *q = &state->queues[source];
    uint8_t write = q->write;
    uint8_t next = (uint8_t)((write + 1u) % QUEUE_CAPACITY);
    if (next == q->read)
        return false;
    TkQueuedHit *queued = &q->hits[write];
    queued->pattern = hit->pattern;
    queued->track = hit->track;
    queued->step = hit->step;
    queued->count = hit->count;
    queued->parameters_only = hit->parameters_only;
    queued->inherited_length = hit->inherited_length;
    queued->retrig = hit->retrig;
    for (uint8_t i = 0; i < hit->count; ++i)
        queued->notes[i] = hit->notes[i];
    if (audio)
        copy_audio(&state->queued_audio[write], &hit->audio);
    if (hit->retrig == TK_RETRIG_MANUAL || hit->retrig == TK_RETRIG_LIVE) {
        queued->retrig_id = hit->retrig_id;
    } else if (hit->retrig == TK_RETRIG_SEQUENCE) {
        queued->velocity_delta = hit->velocity_delta;
    } else if (hit->count) {
#ifdef __m68k__
        uint32_t sr = dkrt_irq_mask();
        uint32_t step = pp_step_for_onset((uint32_t)hit->pattern);
        dkrt_irq_restore(sr);
        queued->progression_step = (uint8_t)(step < TK_STEPS ? step : TK_STEPS - 1u);
#else
        queued->progression_step = hit->step;
#endif
    }
    publish();
    q->write = next;
    return true;
}

static void end(uint8_t track)
{
    if (track_pattern[track])
        tk_service_end_seed(track);
    track_pattern[track] = 0;
    state->audio[track].sound = 0;
}

static void accept(const TkQueuedHit *hit, const TkSequenceAudio *snapshot,
                   const TkPattern *prepared, const uint32_t lengths[128])
{
    if (hit->parameters_only) {
        TkSequenceAudio *audio = &state->audio[hit->track];
        if (!snapshot || track_pattern[hit->track] != hit->pattern || !audio->sound)
            return;
        for (uint8_t i = 0; i < snapshot->count; ++i) {
            TkSequenceLock lock = snapshot->locks[i];
            uint8_t index = 0;
            while (index < audio->count && audio->locks[index].parameter != lock.parameter)
                ++index;
            if (index < TK_NATIVE_LOCKS_PER_HIT) {
                audio->locks[index] = lock;
                if (index == audio->count)
                    ++audio->count;
            }
        }
        return;
    }
    if (hit->retrig && track_pattern[hit->track] != hit->pattern)
        return;
    if (!hit->count) {
        end(hit->track);
        return;
    }
    TkSeed seed = {
        .count = hit->count,
        .length_ticks = (uint64_t)lengths[hit->notes[0].length] * 2u,
    };
    for (uint8_t i = 0; i < hit->count; ++i) {
        TkSequenceNote note = hit->notes[i];
        /* Native LEN table is expressed in half-sequencer ticks. */
        uint64_t duration = (uint64_t)lengths[note.length] * 2u;
        if (seed.length_ticks && duration > seed.length_ticks)
            duration = seed.length_ticks;
        seed.notes[i] =
            (TkSeedNote){.pitch = note.pitch, .velocity = note.velocity, .gate_ticks = duration};
    }
    if (hit->retrig) {
        tk_service_retrig_seed(prepared, hit->track, hit->step, &seed, hit->velocity_delta,
                               hit->inherited_length);
        return;
    }
    if (snapshot)
        copy_audio(&state->audio[hit->track], snapshot);
    else
        state->audio[hit->track].sound = 0;
    bool started =
        tk_service_seed_at_position(prepared, (uint32_t)hit->pattern, hit->track, hit->step,
                                    hit->progression_step, &seed, hit->inherited_length);
    if (started)
        track_pattern[hit->track] = hit->pattern;
    else
        end(hit->track);
}

void tk_sequence_due(void)
{
    if (!state)
        return;
    for (uint8_t source = 0; source < TK_SEQUENCE_SOURCES; ++source) {
        const TkSequenceQueue *q = &state->queues[source];
        uint8_t end = q->write;
        for (uint8_t read = q->read; read != end; read = (uint8_t)((read + 1u) % QUEUE_CAPACITY)) {
            const TkQueuedHit *hit = &q->hits[read];
            if (hit->pattern && hit->count && !hit->retrig && !hit->parameters_only)
                tk_service_seed_due((uint32_t)hit->pattern, hit->track, hit->step);
        }
    }
}

TkSequenceQueueEnds tk_sequence_queue_ends(void)
{
    TkSequenceQueueEnds ends = {0};
    if (state)
        for (uint8_t source = 0; source < TK_SEQUENCE_SOURCES; ++source)
            ends.write[source] = state->queues[source].write;
    return ends;
}

void tk_sequence_drain_through(uintptr_t pattern, bool running, uint16_t muted,
                               const uint32_t lengths[128], TkSequenceQueueEnds ends)
{
    if (!state)
        return;
    bool changed = active_pattern != pattern;
    if (changed || (was_running && !running))
        active_pattern = 0;
    if (!running) {
        tk_sequence_prepare(NULL, 0);
        muted = UINT16_MAX;
    }
    was_running = running;
    for (uint8_t track = 0; track < TK_TRACKS; ++track)
        if (track_pattern[track] &&
            ((muted & (UINT32_C(1) << track)) || (changed && track_pattern[track] != pattern)))
            end(track);
    for (uint8_t source = 0; source < TK_SEQUENCE_SOURCES; ++source) {
        TkSequenceQueue *q = &state->queues[source];
        uint8_t end = ends.write[source];
        while (q->read != end) {
            uint8_t read = q->read;
            const TkQueuedHit *hit = &q->hits[read];
            if (hit->retrig == TK_RETRIG_MANUAL) {
                tk_service_manual_retrig_note(hit->track, hit->retrig_id, hit->notes[0].pitch,
                                              hit->notes[0].velocity);
            } else if (hit->retrig == TK_RETRIG_LIVE) {
                tk_service_live_retrig(hit->track, hit->retrig_id, hit->notes[0].pitch);
            } else if (running && !(muted & (UINT32_C(1) << hit->track))) {
                const TkSequenceAudio *snapshot =
                    source == TK_SEQUENCE_AUDIO ? &state->queued_audio[read] : NULL;
                if (hit->pattern == pattern) {
                    accept(hit, snapshot, NULL, lengths);
                } else {
                    const TkPreparedSequence *prepared = prepared_pattern(hit->pattern);
                    if (prepared)
                        accept(hit, snapshot, prepared->pattern, lengths);
                }
            }
            publish();
            q->read = (uint8_t)((read + 1u) % QUEUE_CAPACITY);
        }
    }
    if (pattern) {
        /* Arm the selected pattern even before PLAY. A native start can
         * deliver its first due event before the next service poll. */
        uint32_t generation = tk_pattern_fw_generation((uint32_t)pattern);
        uint64_t backends = tk_service_sequence_backends(NULL);
        if (changed || !active_pattern || generation != policy_generation ||
            backends != policy_backends) {
            uint8_t next_policy = active_policy ^ 1u;
            tk_service_sequence_policy(&policies[next_policy]);
            policy_generation = generation;
            policy_backends = backends;
            publish();
            active_policy = next_policy;
        }
        active_pattern = pattern;
    }
}

void tk_sequence_drain(uintptr_t pattern, bool running, uint16_t muted, const uint32_t lengths[128])
{
    tk_sequence_drain_through(pattern, running, muted, lengths, tk_sequence_queue_ends());
}

void tk_sequence_reset(void)
{
    tk_sequence_drain(0, false, UINT16_MAX, NULL);
}
