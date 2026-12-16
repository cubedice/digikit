#include "track-capture.h"

#include "track-memory.h"

extern uint32_t dkrt_blocks(void);
extern uint32_t dkrt_irq_mask(void);
extern void dkrt_irq_restore(uint32_t);
extern TkCaptureLength tk_capture_write_native_length(uintptr_t editor, uint32_t pattern,
                                                      uint8_t track, uint8_t step, uint8_t pitch,
                                                      uint64_t ticks, bool await_stock)
    __attribute__((weak));
extern bool tk_capture_grid_position(uint32_t pattern, uint8_t track, TkCaptureGrid *grid)
    __attribute__((weak));
extern bool tk_capture_write_native_step(uintptr_t owner, uint32_t pattern, uint8_t track,
                                         TkCaptureGrid grid, uint8_t pitch, uint8_t velocity,
                                         bool enable) __attribute__((weak));

enum {
    NOTE_TABLE = 0x6a50,
    CAPTURE_HISTORY = 2 * TK_NOTES,
    INLINE_VOICINGS = 8,
    CAPTURE_HEAP_BLOCK = 4096,
    COMMIT_CAPACITY = 64,
    MATCH_BLOCKS = 1500,
    UNKNOWN_PITCH = 128,
    REJECTED_STEP = 254,
    UNKNOWN_STEP = 255,
};

typedef struct {
    TkVoicingChange changes[TK_MAX_VOICING_CHANGES];
    TkCaptureGrid grid[TK_MAX_VOICING_CHANGES];
} CaptureVoicing;

typedef struct {
    uint32_t id, started, released_at;
    TkRecordedShape shape;
    uint16_t group, bpm;
    uint8_t pitch, velocity, channel, source, step, change_count;
    bool released : 1, step_record : 1, native_live : 1;
    bool length_pending : 1, length_written : 1, tone : 1, split : 1, full : 1;
} Input;

typedef struct {
    Input inputs[CAPTURE_HISTORY];
    uintptr_t native_editor;
    CaptureVoicing *extra_voicings;
    uint16_t step_group[TK_STEPS], group;
    uint8_t count;
    bool step_mode, tone;
    /* These fit in the track's existing 4 KiB buddy allocation. Initialize
     * only the entries used by a chord change. */
    CaptureVoicing inline_voicings[INLINE_VOICINGS];
} CaptureTrack;

#define EXTRA_VOICING_BYTES ((CAPTURE_HISTORY - INLINE_VOICINGS) * sizeof(CaptureVoicing))
_Static_assert(sizeof(CaptureTrack) <= CAPTURE_HEAP_BLOCK &&
                   EXTRA_VOICING_BYTES <= CAPTURE_HEAP_BLOCK,
               "capture needs at most two stock heap blocks");

typedef struct {
    uint32_t pattern, arrived;
    uintptr_t native_editor;
    uint8_t track, step, pitch, velocity;
} Commit;

#ifdef __m68k__
extern void *tk_trig_stock_alloc(uint32_t);
#else
#include <stdlib.h>
#endif

/* Capture input and reset run on the control path. Only the native commit
 * queue is shared with the writer. Keep allocated histories for reuse. */
static void *capture_allocate(size_t size)
{
#ifdef __m68k__
    return tk_trig_stock_alloc(size);
#else
    return malloc(size);
#endif
}
static CaptureTrack *tracks[TK_TRACKS];
static Commit commits[COMMIT_CAPACITY];
static volatile uint8_t read_commit, write_commit;
static volatile uint32_t pattern;
static uint16_t tempo, pending_lengths;

volatile uint32_t tk_capture_committed, tk_capture_dropped;
volatile uint32_t tk_capture_last_count;

static CaptureVoicing *capture_voicing(CaptureTrack *t, uint8_t i)
{
    if (i < INLINE_VOICINGS)
        return &t->inline_voicings[i];
    return t->extra_voicings ? &t->extra_voicings[i - INLINE_VOICINGS] : NULL;
}

static uint8_t group_placement(const CaptureTrack *t, uint8_t index)
{
    const Input *note = &t->inputs[index];
    /* A stock audio trig can report just one pitch for a held PLAY chord.
     * Use its placement for the other known pitches until stock supplies
     * their own. Keep distinct native placements when the gesture spans steps. */
    for (uint8_t i = index; i > 0; --i) {
        const Input *earlier = &t->inputs[i - 1u];
        if (earlier->group == note->group && earlier->step < TK_STEPS)
            return earlier->full ? UNKNOWN_STEP : earlier->step;
    }
    for (uint8_t i = index + 1u; i < t->count; ++i) {
        const Input *later = &t->inputs[i];
        if (later->group == note->group && later->step < TK_STEPS)
            return later->full ? UNKNOWN_STEP : later->step;
    }
    return UNKNOWN_STEP;
}

static uint8_t placement(const CaptureTrack *t, uint8_t index)
{
    const Input *note = &t->inputs[index];
    if (note->step != UNKNOWN_STEP || note->pitch == UNKNOWN_PITCH ||
        !tk_chord_literal(note->shape.chord))
        return note->step;
    return group_placement(t, index);
}

static TkRecipe initial_voicing(const Input *note)
{
    const TkRecordedShape *shape = &note->shape;
    if (shape->memory.count)
        return tk_memory_chord(&shape->memory, note->pitch, shape->build_limit);
    TkBuild build =
        tk_resolve_build(shape->build, note->pitch, shape->build_limit, &shape->build_reference);
    return tk_build_chord(build, note->pitch, shape->build_limit);
}

static uint32_t pack_voicing(const TkRecipe *recipe, int root)
{
    if (!recipe->count || recipe->count > TK_BUILD_NOTES)
        return 0;
    uint32_t word = (uint32_t)recipe->count << 28;
    for (unsigned i = 0; i < recipe->count; ++i) {
        int pitch = root + recipe->notes[i].interval;
        if (pitch < 0 || pitch > 127)
            return 0;
        word |= (uint32_t)pitch << (7u * i);
    }
    return word;
}

static bool rethink(uint8_t track, uint8_t step, uint16_t group)
{
    CaptureTrack *t = tracks[track];
    if (step >= TK_STEPS || t->step_group[step] != group)
        return true;
    TkSeed seed = {0};
    Input *opening = NULL;
    uint32_t first = 0, last = 0;
    for (uint8_t i = 0; i < t->count; ++i) {
        Input *note = &t->inputs[i];
        if (note->group != group || placement(t, i) != step)
            continue;
        if (!seed.count) {
            /* Published split trigs now own their timing and links. Another
             * release in the same group must not restore the old timeline. */
            if (note->split)
                return true;
            first = last = note->started;
            opening = note;
        }
        if (note->full || seed.count == TK_NOTES) {
            /* An unplaced key may still get its own native step. */
            if (note->step == UNKNOWN_STEP)
                continue;
            ++tk_capture_dropped;
            return false;
        }
        /* MIDI is timestamped before dispatch and can follow a later panel
         * event. Preserve admission order and the measured duration. STEP
         * always attacks together and measures release from the first key. */
        if ((int32_t)(note->started - last) > 0)
            last = note->started;
        uint32_t delay = note->step_record ? 0 : last - first;
        uint64_t gate = 0;
        if (note->released) {
            uint32_t start = note->step_record ? first : note->started;
            int32_t held = (int32_t)(note->released_at - start);
            gate = ((uint64_t)delay + (held > 0 ? (uint32_t)held : 0)) * 2u * note->bpm;
        }
        seed.notes[seed.count++] = (TkSeedNote){
            .pitch = note->pitch,
            .velocity = note->velocity,
            .delay_us = (uint32_t)((uint64_t)delay * 2000u / 3u),
            .gate_ticks = note->released && !gate ? 1 : gate,
        };
    }
    if (!seed.count)
        return true;
    TkRecordedShape shape = opening->shape;
    if (shape.chord == TK_CHORD_BUILD) {
        /* The native trig supplies placement. Keep the states of its original
         * root together, even if several key presses quantize to this step. */
        shape.user = initial_voicing(opening);
        shape.chord = TK_CHORD_USER;
        shape.voicing = TK_VOICE_CLOSE;
        seed.count = 1;
        seed.change_count = opening->change_count;
        if (seed.change_count) {
            const CaptureVoicing *detail = capture_voicing(t, (uint8_t)(opening - t->inputs));
            memcpy(seed.revoice.changes, detail->changes,
                   seed.change_count * sizeof detail->changes[0]);
        }
    }
    if (!tk_service_store_edit_seed(track, step, &seed, &shape)) {
        ++tk_capture_dropped;
        return false;
    }
    if (opening->shape.chord == TK_CHORD_BUILD && opening->native_live && !opening->step_record &&
        opening->released && !opening->length_written && seed.notes[0].gate_ticks) {
        opening->length_pending = true;
        pending_lengths |= (uint16_t)(1u << track);
    }
    tk_capture_last_count = seed.count;
    ++tk_capture_committed;
    return true;
}

static void build_segment(TkSeed *seed, TkRecordedShape *shape, const Input *note,
                          const CaptureVoicing *detail, uint8_t first, uint8_t end,
                          uint8_t previous, uint8_t next, uint64_t gate)
{
    *shape = note->shape;
    shape->chord = TK_CHORD_USER;
    shape->voicing = TK_VOICE_CLOSE;
    uint32_t anchor = 0;
    if (!first) {
        shape->user = initial_voicing(note);
    } else {
        const TkVoicingChange *opening = &detail->changes[first - 1u];
        anchor = opening->ticks;
        shape->strum_ms = 0;
        shape->user = (TkRecipe){.count = (uint8_t)tk_voicing_count(opening->voicing)};
        for (uint8_t i = 0; i < shape->user.count; ++i)
            shape->user.notes[i].interval =
                (int8_t)(tk_voicing_pitch(opening->voicing, i) - note->pitch);
    }
    *seed = (TkSeed){
        .count = 1,
        .change_count = (uint8_t)(end - first),
        .previous_step = previous,
        .next_step = next,
        .notes = {{.pitch = note->pitch, .velocity = note->velocity, .gate_ticks = gate - anchor}},
    };
    for (uint8_t i = first; i < end; ++i) {
        TkVoicingChange change = detail->changes[i];
        change.ticks -= anchor;
        seed->revoice.changes[i - first] = change;
    }
}

static bool publish_split(uint8_t track, uintptr_t owner, const Input *note, TkCaptureGrid grid,
                          const int32_t steps[2], TkStepAttachment parts[2],
                          const TkRecordedShape shapes[2], uint64_t original_gate)
{
    if (!tk_capture_write_native_step(owner, pattern, track, grid, note->pitch, note->velocity,
                                      true))
        return false;
    /* The original attachment still carries the full remainder. Publish the
     * two replacement attachments together, after both native LENs stick. */
    uint8_t source = (uint8_t)steps[0];
    if (tk_capture_write_native_length(owner, pattern, track, grid.step, note->pitch,
                                       parts[1].seed.notes[0].gate_ticks,
                                       false) == TK_CAPTURE_LENGTH_WRITTEN) {
        if (tk_capture_write_native_length(owner, pattern, track, source, note->pitch,
                                           parts[0].seed.notes[0].gate_ticks,
                                           false) == TK_CAPTURE_LENGTH_WRITTEN &&
            tk_service_capture_split(track, steps, parts, shapes))
            return true;
        tk_capture_write_native_length(owner, pattern, track, source, note->pitch, original_gate,
                                       false);
    }
    tk_capture_write_native_step(owner, pattern, track, grid, note->pitch, note->velocity, false);
    return false;
}

/* Keep the original live-recorder note and attach a new native step only
 * when its slot is free. Retain a change on the current timeline if setup
 * fails or two changes quantize to that step. */
static void split_recorded_chord(uint8_t track, uintptr_t owner, Input *note,
                                 const CaptureVoicing *detail, uint64_t held)
{
    if (!tk_capture_write_native_step)
        return;
    uint8_t step = note->step, first = 0, previous = 0;
    uint32_t anchor = 0;
    for (uint8_t i = 0; i < note->change_count; ++i) {
        TkCaptureGrid grid = detail->grid[i];
        uint32_t ticks = detail->changes[i].ticks;
        if (grid.step >= TK_STEPS || grid.step == step || ticks <= anchor || ticks >= held ||
            !tk_service_capture_slot(track, grid.step))
            continue;
        int32_t steps[2] = {step, grid.step};
        TkStepAttachment parts[2] = {0};
        TkRecordedShape shapes[2];
        build_segment(&parts[0].seed, &shapes[0], note, detail, first, i, previous, grid.step + 1u,
                      ticks);
        build_segment(&parts[1].seed, &shapes[1], note, detail, i + 1u, note->change_count,
                      step + 1u, 0, held);
        if (!publish_split(track, owner, note, grid, steps, parts, shapes, held - anchor))
            continue;
        note->split = true;
        previous = step + 1u;
        step = grid.step;
        first = i + 1u;
        anchor = ticks;
    }
}

static void flush_lengths(void)
{
    if (!pending_lengths)
        return;
    uint32_t now = dkrt_blocks();
    for (uint8_t track = 0; track < TK_TRACKS; ++track) {
        uint16_t bit = (uint16_t)(1u << track);
        if (!(pending_lengths & bit))
            continue;
        CaptureTrack *t = tracks[track];
        pending_lengths &= (uint16_t)~bit;
        for (uint8_t i = 0; i < t->count; ++i) {
            Input *note = &t->inputs[i];
            if (!note->length_pending)
                continue;
            /* The stock release handler writes its own LEN before this later
             * control tick can publish the measured hold. */
            if ((int32_t)(now - note->released_at) <= 0) {
                pending_lengths |= bit;
                continue;
            }
            if (note->step < TK_STEPS && t->step_group[note->step] == note->group &&
                tk_capture_write_native_length) {
                uint64_t ticks = (uint64_t)(note->released_at - note->started) * 2u * note->bpm;
                bool await_stock = now - note->released_at <= MATCH_BLOCKS;
                TkCaptureLength length =
                    tk_capture_write_native_length(t->native_editor, pattern, track, note->step,
                                                   note->pitch, ticks ? ticks : 1, await_stock);
                if (length == TK_CAPTURE_LENGTH_PENDING && await_stock) {
                    pending_lengths |= bit;
                    continue;
                }
                if (length == TK_CAPTURE_LENGTH_WRITTEN && note->change_count)
                    split_recorded_chord(track, t->native_editor, note, capture_voicing(t, i),
                                         ticks);
            }
            note->length_pending = false;
            note->length_written = true;
        }
    }
}

static bool release(uint8_t track, uint8_t source, uint8_t channel, uint32_t id, uint32_t now)
{
    CaptureTrack *t = tracks[track];
    if (!t)
        return false;
    for (uint8_t i = 0; i < t->count; ++i) {
        Input *note = &t->inputs[i];
        if (note->released || note->source != source || note->channel != channel || note->id != id)
            continue;
        note->released = true;
        note->released_at = now;
        rethink(track, placement(t, i), note->group);
        return true;
    }
    return false;
}

/* Only compact a live gesture under pressure. A later release rebuilds
 * its entire step, including released notes. Keep those steps together,
 * along with late native placements and the last step that can still gain
 * inferred pitches. Resolve placements before moving any history entries. */
static uint32_t finished_inputs(CaptureTrack *t, uint32_t now)
{
    _Static_assert(CAPTURE_HISTORY <= 32, "capture history index fits the mask");
    uint8_t steps[CAPTURE_HISTORY];
    uint32_t pinned[TK_STEPS / 32] = {0}, finished = 0;
    uint8_t last = UNKNOWN_STEP, anchor = 0;
    for (uint8_t i = 0; i < t->count; ++i) {
        const Input *note = &t->inputs[i];
        if (note->group != t->group)
            continue;
        if (note->step < TK_STEPS) {
            last = note->step;
            anchor = i;
        }
        uint8_t step = placement(t, i);
        steps[i] = step;
        if (note->released && !note->length_pending &&
            (note->step != UNKNOWN_STEP || (int32_t)(now - note->released_at) > MATCH_BLOCKS))
            finished |= UINT32_C(1) << i;
        else if (step < TK_STEPS)
            pinned[step / 32u] |= UINT32_C(1) << (step % 32u);
    }
    uint32_t latest = 0;
    unsigned count = 0;
    for (uint8_t i = 0; i < t->count; ++i) {
        uint32_t bit = UINT32_C(1) << i;
        if (!(finished & bit))
            continue;
        uint8_t step = steps[i];
        if (step >= TK_STEPS)
            continue;
        if (pinned[step / 32u] & (UINT32_C(1) << (step % 32u)))
            finished &= ~bit;
        else if (step == last) {
            latest |= bit;
            ++count;
        }
    }
    /* A full, released step cannot gain another pitch. Keep just its
     * placement as a barrier so inference cannot reach an earlier drone
     * and a later commit on this step cannot overwrite the saved chord. */
    if (count >= TK_NOTES) {
        t->inputs[anchor].full = true;
        latest = UINT32_C(1) << anchor;
    }
    return finished & ~latest;
}

static void reclaim(CaptureTrack *t, uint32_t now)
{
    uint32_t finished = t->count == CAPTURE_HISTORY && !t->step_mode ? finished_inputs(t, now) : 0;
    uint8_t kept = 0;
    for (uint8_t i = 0; i < t->count; ++i) {
        if (finished & (UINT32_C(1) << i))
            continue;
        Input note = t->inputs[i];
        if (note.group != t->group && note.released && !note.length_pending) {
            bool pending = false;
            for (uint8_t j = 0; j < t->count; ++j) {
                const Input *other = &t->inputs[j];
                if (other->group == note.group &&
                    (!other->released || (other->step == UNKNOWN_STEP &&
                                          (int32_t)(now - other->released_at) <= MATCH_BLOCKS))) {
                    pending = true;
                    break;
                }
            }
            if (!pending)
                continue;
        }
        if (kept != i && note.change_count) {
            const CaptureVoicing *source = capture_voicing(t, i);
            CaptureVoicing *dest = capture_voicing(t, kept);
            memcpy(dest->changes, source->changes, note.change_count * sizeof dest->changes[0]);
            memcpy(dest->grid, source->grid, note.change_count * sizeof dest->grid[0]);
        }
        t->inputs[kept++] = note;
    }
    t->count = kept;
}

static bool capture_input(uint8_t track, uint8_t source, uint8_t channel, uint32_t id,
                          uint8_t pitch, uint8_t velocity, bool step_record, uint32_t now,
                          bool tone)
{
    if (!pattern || track >= TK_TRACKS || source >= TK_SEQUENCER || channel > 15)
        return false;
    if (!velocity)
        return release(track, source, channel, id, now);
    TkParams params;
    TkRecordedShape shape;
    bool unset_pitch = step_record && source == TK_PANEL && pitch == UNKNOWN_PITCH;
    if ((!unset_pitch && pitch > 127) || velocity > 127 || !tk_trig_display(track, &params) ||
        !tk_keyed(&params) || !tk_service_edit_shape(track, &shape))
        return false;
    /* Keep SCALE on the trig: it enables literal playback even with POLY
     * and ARP off. Panel and external notes can share the same take. */
    if (params.chord == TK_CHORD_PROG_SCALE)
        tone = true;
    if (tone)
        shape = (TkRecordedShape){.chord = params.chord == TK_CHORD_PROG_SCALE ? TK_CHORD_PROG_SCALE
                                                                               : TK_CHORD_PLAY};
    CaptureTrack *t = tracks[track];
    if (!t) {
        t = capture_allocate(sizeof *t);
        if (!t) {
            ++tk_capture_dropped;
            return false;
        }
        memset(t, 0, offsetof(CaptureTrack, inline_voicings));
        tracks[track] = t;
    }
    uint8_t held = 0, group_count = 0;
    for (uint8_t i = 0; i < t->count; ++i) {
        const Input *note = &t->inputs[i];
        if (note->group != t->group)
            continue;
        ++group_count;
        if (!note->released) {
            if (note->source == source && note->channel == channel && note->id == id)
                return false;
            ++held;
        }
    }
    if (!held || t->step_mode != step_record || t->tone != tone) {
        if (!++t->group)
            ++t->group;
        t->step_mode = step_record;
        t->tone = tone;
        held = group_count = 0;
    }
    reclaim(t, now);
    /* A drone can span many completed steps. Bound live keys and the
     * notes on each trig separately, not the entire legato phrase. */
    if (t->count == CAPTURE_HISTORY || (step_record ? group_count : held) >= TK_NOTES) {
        ++tk_capture_dropped;
        return false;
    }
    t->inputs[t->count++] = (Input){
        .id = id,
        .started = now,
        .group = t->group,
        .pitch = pitch,
        .velocity = velocity,
        .channel = channel,
        .source = source,
        .step = UNKNOWN_STEP,
        .shape = shape,
        .bpm = tempo,
        .step_record = step_record,
        .tone = tone,
    };
    if (group_count)
        rethink(track, placement(t, t->count - 1u), t->group);
    return true;
}

bool tk_capture_input_at(uint8_t track, uint8_t source, uint8_t channel, uint32_t id, uint8_t pitch,
                         uint8_t velocity, bool step_record, uint32_t now)
{
    bool tone = (source == TK_USB || source == TK_DIN) && tk_service_free_note(track, pitch);
    return capture_input(track, source, channel, id, pitch, velocity, step_record, now, tone);
}

void tk_capture_revoice(uint8_t track, const TkKey *root, const TkRecipe *recipe)
{
    if (!pattern || track >= TK_TRACKS || tk_capture_midi_mode() != TK_CAPTURE_LIVE)
        return;
    CaptureTrack *t = tracks[track];
    if (!t)
        return;
    uint32_t voicing = pack_voicing(recipe, root->pitch);
    if (!voicing)
        return;
    for (uint8_t i = t->count; i > 0; --i) {
        Input *note = &t->inputs[i - 1u];
        if (note->released || note->step_record || note->shape.chord != TK_CHORD_BUILD ||
            note->source != root->source || note->channel != root->channel ||
            note->id != root->id || note->pitch != root->pitch)
            continue;
        uint64_t ticks = (uint64_t)(dkrt_blocks() - note->started) * 2u * note->bpm;
        if (ticks > UINT32_MAX)
            return;
        CaptureVoicing *detail = capture_voicing(t, i - 1u);
        uint8_t count = note->change_count;
        bool same_tick = count && ticks == detail->changes[count - 1u].ticks;
        uint8_t previous_count = (uint8_t)(count - same_tick);
        uint32_t previous;
        if (previous_count)
            previous = detail->changes[previous_count - 1u].voicing;
        else {
            TkRecipe opening = initial_voicing(note);
            previous = pack_voicing(&opening, note->pitch);
        }
        if (voicing == previous) {
            if (!same_tick)
                return;
            note->change_count = previous_count;
        } else {
            if (previous_count == TK_MAX_VOICING_CHANGES) {
                ++tk_capture_dropped;
                return;
            }
            TkCaptureGrid grid = {.step = UNKNOWN_STEP};
            if (tk_capture_grid_position)
                tk_capture_grid_position(pattern, track, &grid);
            if (!detail) {
                t->extra_voicings = capture_allocate(EXTRA_VOICING_BYTES);
                if (!t->extra_voicings) {
                    ++tk_capture_dropped;
                    return;
                }
                detail = capture_voicing(t, i - 1u);
            }
            detail->changes[previous_count] = (TkVoicingChange){(uint32_t)ticks, voicing};
            detail->grid[previous_count] = grid;
            note->change_count = (uint8_t)(previous_count + 1u);
        }
        rethink(track, note->step, note->group);
        return;
    }
}

void tk_capture_shape_changed(uint8_t track)
{
    if (!pattern || track >= TK_TRACKS)
        return;
    CaptureTrack *t = tracks[track];
    TkRecordedShape shape;
    if (!t || !tk_service_edit_shape(track, &shape))
        return;
    bool held = false;
    for (uint8_t i = 0; i < t->count; ++i)
        held |= t->inputs[i].group == t->group && !t->inputs[i].released;
    if (!held)
        return;
    uint32_t changed[TK_STEPS / 32] = {0};
    for (uint8_t i = 0; i < t->count; ++i) {
        Input *note = &t->inputs[i];
        if (note->group != t->group || note->full || note->shape.chord == TK_CHORD_BUILD ||
            note->tone)
            continue;
        note->shape = shape;
        if (note->step < TK_STEPS)
            changed[note->step / 32u] |= UINT32_C(1) << (note->step % 32u);
    }
    for (uint8_t step = 0; step < TK_STEPS; ++step)
        if (changed[step / 32u] & (UINT32_C(1) << (step % 32u)))
            rethink(track, step, t->group);
}

bool tk_capture_input(uint8_t track, uint8_t source, uint8_t channel, uint32_t id, uint8_t pitch,
                      uint8_t velocity, bool step_record)
{
    return tk_capture_input_at(track, source, channel, id, pitch, velocity, step_record,
                               dkrt_blocks());
}

void tk_capture_panel_press(uint32_t key, uint32_t track, uint32_t pitch, uint32_t velocity,
                            uint32_t step_record, uint32_t tone)
{
    if (key < 16 && track < TK_TRACKS && pitch <= UNKNOWN_PITCH && velocity && velocity <= 127)
        capture_input((uint8_t)track, TK_PANEL, 0, key, (uint8_t)pitch, (uint8_t)velocity,
                      step_record != 0, dkrt_blocks(), tone != 0);
}

void tk_capture_panel_release(uint32_t key)
{
    if (!pattern || key >= 16)
        return;
    uint32_t now = dkrt_blocks();
    for (uint8_t track = 0; track < TK_TRACKS; ++track)
        release(track, TK_PANEL, 0, key, now);
}

static void enqueue_commit(uint32_t note_table, uint32_t track, uint32_t step, uint32_t pitch,
                           uint32_t velocity, uintptr_t native_editor)
{
    if (track >= TK_TRACKS || step >= TK_STEPS || pitch > 127 || velocity > 255)
        return;
    uint32_t sr = dkrt_irq_mask();
    uint32_t owner = pattern;
    if (!owner || note_table != owner + NOTE_TABLE) {
        dkrt_irq_restore(sr);
        return;
    }
    uint8_t next = (uint8_t)((write_commit + 1u) % COMMIT_CAPACITY);
    if (next != read_commit) {
        commits[write_commit] = (Commit){
            .pattern = owner,
            .arrived = dkrt_blocks(),
            .native_editor = native_editor,
            .track = (uint8_t)track,
            .step = (uint8_t)step,
            .pitch = (uint8_t)pitch,
            .velocity = velocity && velocity <= 127 ? (uint8_t)velocity : 100,
        };
        write_commit = next;
    } else {
        ++tk_capture_dropped;
    }
    dkrt_irq_restore(sr);
}

void tk_capture_note_commit(uint32_t note_table, uint32_t track, uint32_t step, uint32_t pitch,
                            uint32_t velocity)
{
    enqueue_commit(note_table, track, step, pitch, velocity, 0);
}

void tk_capture_live_commit(uint32_t note_table, uint32_t track, uint32_t step, uint32_t pitch,
                            uint32_t velocity, uintptr_t editor)
{
    enqueue_commit(note_table, track, step, pitch, velocity, editor);
}

static void consume(const Commit *commit)
{
    CaptureTrack *t = tracks[commit->track];
    if (!t)
        return;
    for (uint8_t i = 0; i < t->count; ++i) {
        Input *note = &t->inputs[i];
        if (note->step != UNKNOWN_STEP ||
            (note->pitch != commit->pitch && note->pitch != UNKNOWN_PITCH) ||
            (int32_t)(commit->arrived - note->started) < -2 ||
            (note->released && (int32_t)(commit->arrived - note->released_at) > MATCH_BLOCKS))
            continue;
        uint8_t previous_step =
            tk_chord_literal(note->shape.chord) ? group_placement(t, i) : UNKNOWN_STEP;
        if (note->pitch == UNKNOWN_PITCH) {
            note->pitch = commit->pitch;
            note->velocity = commit->velocity;
        }
        note->native_live = commit->native_editor != 0;
        if (note->native_live)
            t->native_editor = commit->native_editor;
        uint16_t previous_group = t->step_group[commit->step];
        note->step = commit->step;
        t->step_group[commit->step] = note->group;
        if (!rethink(commit->track, commit->step, note->group)) {
            /* The native event has already been matched. Keep its key for
             * release, but never let it claim the next attack of this pitch. */
            note->step = REJECTED_STEP;
            t->step_group[commit->step] = previous_group;
        }
        if (previous_step != commit->step) {
            rethink(commit->track, previous_step, note->group);
        }
        return;
    }
}

void tk_capture_poll(uint32_t edit_pattern, uint16_t bpm)
{
    if (tk_valid_tempo(bpm))
        tempo = bpm;
    if (pattern != edit_pattern) {
        uint32_t sr = dkrt_irq_mask();
        uint32_t previous = pattern;
        pattern = 0;
        read_commit = write_commit;
        dkrt_irq_restore(sr);
        if (previous) {
            for (uint8_t track = 0; track < TK_TRACKS; ++track) {
                CaptureTrack *t = tracks[track];
                if (!t)
                    continue;
                /* The occupied prefix is empty; inputs initialize on append. */
                t->count = 0;
                t->group = 0;
                t->step_mode = false;
                t->native_editor = 0;
                memset(t->step_group, 0, sizeof t->step_group);
            }
        }
        pending_lengths = 0;
        pattern = edit_pattern;
    }
    if (!pattern)
        return;
    for (;;) {
        uint32_t sr = dkrt_irq_mask();
        if (read_commit == write_commit) {
            dkrt_irq_restore(sr);
            break;
        }
        Commit commit = commits[read_commit];
        read_commit = (uint8_t)((read_commit + 1u) % COMMIT_CAPACITY);
        dkrt_irq_restore(sr);
        if (commit.pattern == pattern)
            consume(&commit);
    }
    flush_lengths();
}
