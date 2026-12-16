#include <assert.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>

#include "../src/track-step-fw.c"

/* Track zero lives at the start of the native pattern. The real hooks read
 * its trig flags and seal it for undo, including the note and lock tables. */
volatile const uintptr_t tk_vec = 1;
static uint8_t native[NATIVE_PATTERN_SCALE + 12];
static uintptr_t descriptor[16];
static TkPattern pattern;
static uint32_t revision;
static bool fail_alloc;
static unsigned allocated;
static char toast[64];

void *tk_fw_alloc(uint32_t bytes)
{
    if (fail_alloc)
        return NULL;
    allocated += bytes;
    assert(allocated <= 34 * 1024);
    return malloc(bytes);
}

uint32_t dkrt_irq_mask(void)
{
    return 0;
}

void dkrt_irq_restore(uint32_t saved)
{
    (void)saved;
}

uint32_t dkrt_blocks(void)
{
    return 1;
}

uint8_t *dk_fw_window_ui_states(void)
{
    return NULL;
}

void dk_fw_window_toast(uint8_t *ui, const char *fmt, ...)
{
    (void)ui;
    va_list args;
    va_start(args, fmt);
    vsnprintf(toast, sizeof toast, fmt, args);
    va_end(args);
}

static uint32_t track_data(uintptr_t track)
{
    assert(track == (uintptr_t)descriptor);
    return (uint32_t)(uintptr_t)native;
}

uint32_t tk_pattern_fw_track_base(uint32_t address, uint8_t *track)
{
    assert(address == (uintptr_t)native);
    *track = 0;
    return address;
}

TkPattern *tk_pattern_fw_peek(uint32_t address)
{
    assert(address == (uintptr_t)native);
    return &pattern;
}

TkPattern *tk_pattern_fw_get(uint32_t address)
{
    return tk_pattern_fw_peek(address);
}

void tk_pattern_fw_changed(uint32_t address)
{
    assert(address == (uintptr_t)native);
    ++revision;
}

uint32_t tk_pattern_fw_revision(void)
{
    return revision;
}

/* Model the retained stock clipboard and its displaced undo slot. Only the
 * position and the two native trig bytes matter to the keyboard hooks. */
typedef struct {
    int32_t step;
    uint8_t bytes[NATIVE_CLIP_STEP - 4];
} Row;

typedef struct {
    uintptr_t vector[3];
    Row rows[TK_STEPS];
    unsigned refs;
} Clip;

static uintptr_t slots[5];

uintptr_t *tk_stock_step_clipboard(void)
{
    return slots;
}

void tk_stock_step_ref_copy(uintptr_t *target, const uintptr_t *source)
{
    *target = *source;
    if (*target)
        ++((Clip *)*target)->refs;
}

void tk_stock_step_ref_drop(uintptr_t *ref)
{
    Clip *clip = (Clip *)*ref;
    if (clip && !--clip->refs)
        free(clip);
    *ref = 0;
}

void tk_stock_step_clip_get(StockClip *out)
{
    *out = retain(slots + 1);
}

void tk_stock_step_clip_set(uintptr_t *clipboard, const StockClip *clip, uint32_t slot)
{
    uintptr_t *pair = clipboard + 1 + 2 * slot;
    tk_stock_step_ref_drop(pair + 1);
    pair[0] = clip->object;
    tk_stock_step_ref_copy(pair + 1, &clip->owner);
}

int32_t tk_stock_step_length(uintptr_t track)
{
    assert(track == (uintptr_t)descriptor);
    return TK_STEPS;
}

int32_t tk_stock_step_copy(uintptr_t track, const StockSteps *steps)
{
    assert(track == (uintptr_t)descriptor);
    Clip *clip = calloc(1, sizeof *clip);
    int32_t count = 0;
    for (const int32_t *p = steps->begin; p < steps->end; ++p) {
        if (!(native[2 * *p + 1] & 1))
            continue;
        Row *row = &clip->rows[count++];
        row->step = *p;
        memcpy(row->bytes, native + 2 * *p, 2);
    }
    clip->vector[1] = (uintptr_t)clip->rows;
    clip->vector[2] = (uintptr_t)(clip->rows + count);
    StockClip next = {(uintptr_t)clip->vector, (uintptr_t)clip};
    tk_stock_step_clip_set(slots, &next, 0);
    return count;
}

int32_t tk_stock_step_paste(uintptr_t track, int32_t step)
{
    Clip *clip = (Clip *)slots[2];
    int32_t offset = step - clip->rows[0].step;
    int32_t count = 0;
    for (Row *row = clip->rows; (uintptr_t)row < clip->vector[2]; ++row) {
        row->step = (row->step + offset) % tk_stock_step_length(track);
        memcpy(native + 2 * row->step, row->bytes, 2);
        ++count;
    }
    return count;
}

void tk_stock_step_toggle(uintptr_t track, int32_t step, uint32_t enabled)
{
    assert(track == (uintptr_t)descriptor && !enabled);
    memset(native + 2 * step, 0, 2);
}

int32_t tk_stock_step_clear(uintptr_t track, const StockSteps *steps)
{
    for (const int32_t *p = steps->begin; p < steps->end; ++p)
        tk_stock_step_toggle(track, *p, 0);
    return steps->end - steps->begin;
}

static void failed_snapshot(uintptr_t track)
{
    int32_t step = 0;
    StockSteps one = {&step, &step + 1, &step + 1};
    native[1] = 1;
    /* A lock on the same step of another track must not turn a plain
     * stock copy into an operation that requires a snapshot. */
    TkStepAttachment locked = {0};
    assert(tk_set_lock(&locked.locks, TK_CTL_GATE, 70));
    assert(tk_pattern_set_attachment(&pattern, 15, step, &locked));
    fail_alloc = true;
    assert(tk_step_copy(track, &one) == 1 && !allocated);
    uintptr_t original = slots[2];
    step = 127;
    native[254] = 42;
    native[255] = 1;
    assert(tk_pattern_set_attachment(&pattern, 0, step, &locked));
    assert(tk_step_copy(track, &one) == -1 && slots[2] == original);
    assert(tk_step_paste(track, step) == -1);
    assert(tk_step_clear(track, &one) == -1);
    assert(!strcmp(toast, "TRIG SNAPSHOT UNAVAILABLE"));
    assert(!revision && native[254] == 42 && native[255] == 1);
    assert(tk_pattern_step_attachment(&pattern, 0, step, &locked));
    assert(locked.locks.values[TK_CTL_GATE] == 70);
    fail_alloc = false;
}

/* Both sides fill all 32 seed slots. The source mixes unadorned trigs,
 * lock-only, seed-only and combined trigs. The destination locks every step. */
enum Selection { MIXED, ALL_LOCKED };

static TkStepAttachment entry(enum Selection kind, unsigned step)
{
    TkStepAttachment value = {0};
    if (kind == ALL_LOCKED || step % 5 == 0 || step == 127) {
        unsigned strum = step + (kind == MIXED ? 1 : 200);
        assert(tk_set_lock(&value.locks, TK_CTL_STRUM, strum));
    }
    if (step % 4 == (kind == MIXED ? 3u : 1u)) {
        value.seed.count = TK_NOTES;
        for (unsigned n = 0; n < TK_NOTES; ++n)
            value.seed.notes[n] = (TkSeedNote){48 + n, 96, n * 100, 1000 + step + n};
    }
    return value;
}

static void fill(enum Selection kind)
{
    tk_pattern_init(&pattern);
    for (unsigned i = 0; i < TK_STEPS; ++i) {
        native[2 * i] = (uint8_t)(kind * TK_STEPS + i);
        native[2 * i + 1] = 1;
        TkStepAttachment value = entry(kind, i);
        assert(tk_pattern_set_attachment(&pattern, 0, i, &value));
    }
}

static void check(enum Selection kind, unsigned offset)
{
    for (unsigned i = 0; i < TK_STEPS; ++i) {
        unsigned step = (i + offset) % TK_STEPS;
        assert(native[2 * step] == kind * TK_STEPS + i && native[2 * step + 1] == 1);
        TkStepAttachment actual, expected = entry(kind, i);
        bool present = expected.locks.mask || expected.seed.count;
        assert(tk_pattern_step_attachment(&pattern, 0, step, &actual) == present);
        assert(actual.locks.mask == expected.locks.mask);
        assert(actual.locks.values[TK_CTL_STRUM] == expected.locks.values[TK_CTL_STRUM]);
        assert(actual.seed.count == expected.seed.count);
        for (unsigned n = 0; n < actual.seed.count; ++n)
            assert(actual.seed.notes[n].gate_ticks == expected.seed.notes[n].gate_ticks);
    }
}

static void full_selection(uintptr_t track)
{
    int32_t steps[TK_STEPS];
    for (int i = 0; i < TK_STEPS; ++i)
        steps[i] = i;
    StockSteps all = {steps, steps + TK_STEPS, steps + TK_STEPS};
    fill(MIXED);
    assert(tk_step_copy(track, &all) == TK_STEPS);
    fill(ALL_LOCKED);
    assert(tk_step_paste(track, 1) == TK_STEPS);
    check(MIXED, 1);
    assert(tk_step_paste(track, 1) == -1 && !strcmp(toast, "UNDO TRIG PASTE"));
    check(ALL_LOCKED, 0);
    assert(tk_step_paste(track, 63) == TK_STEPS);
    check(MIXED, 63);
    assert(tk_step_clear(track, &all) == TK_STEPS);
    assert(!tk_pattern_has_track(&pattern, 0));
    assert(tk_step_clear(track, &all) == -1 && !strcmp(toast, "UNDO TRIG CLEAR"));
    check(MIXED, 63);

    /* Row 127 wrapped to 62. Replacing a lock-only row cannot free a seed. */
    for (int i = 0; i < TK_STEPS; ++i)
        steps[i] = 62;
    uint32_t before = revision;
    StockSteps one = {steps, steps + 1, steps + 1};
    assert(tk_step_copy(track, &one) == 1);
    assert(tk_step_paste(track, 5) == -1 && !strcmp(toast, "TRIG ATTACHMENTS FULL"));
    assert(revision == before);
    check(MIXED, 63);

    /* Repeating a recorded trig can outnumber the seed slots. Stock accepts
     * the copy but paste must reject the collision before touching the track. */
    assert(tk_step_copy(track, &all) == TK_STEPS);
    assert(tk_step_paste(track, 4) == -1 && !strcmp(toast, "TRIG POSITIONS OVERLAP"));
    assert(revision == before);
    check(MIXED, 63);
}

static void linked_trigs(uintptr_t track)
{
    tk_pattern_init(&pattern);
    memset(native, 0, NATIVE_TRACK_BYTES);
    native[5] = native[255] = 1;
    TkStepAttachment a = {.seed = {.count = 1, .next_step = 128, .notes = {{60, 99, 0, 0}}}};
    TkStepAttachment b = {.seed = {.count = 1, .previous_step = 3, .notes = {{64, 90, 0, 0}}}};
    assert(tk_pattern_set_attachment(&pattern, 0, 2, &a));
    assert(tk_pattern_set_attachment(&pattern, 0, 127, &b));
    /* The newest slot has the same step, on a different track. */
    assert(tk_pattern_set_attachment(&pattern, 15, 2, &b));
    int32_t steps[] = {0, 2, 127};
    StockSteps input = {steps, steps + 3, steps + 3};
    assert(tk_step_copy(track, &input) == 2);
    assert(tk_step_clear(track, &input) == 3);
    assert(tk_step_paste(track, 2) == 2);
    const TkSeed *seed = tk_pattern_seed(&pattern, 0, 2);
    assert(seed && seed->next_step == 128);
    seed = tk_pattern_seed(&pattern, 0, 127);
    assert(seed && seed->previous_step == 3);

    /* The empty selection row does not turn a single trig into a linked pair. */
    --input.end;
    assert(tk_step_copy(track, &input) == 1);
    assert(tk_step_paste(track, 127) == 1);
    seed = tk_pattern_seed(&pattern, 0, 127);
    assert(seed && seed->notes[0].pitch == 60 && !seed->previous_step && !seed->next_step);
    assert(tk_step_paste(track, 127) == -1);
    seed = tk_pattern_seed(&pattern, 0, 127);
    assert(seed && seed->notes[0].pitch == 64 && seed->previous_step == 3);
    seed = tk_pattern_seed(&pattern, 15, 2);
    assert(seed && seed->notes[0].pitch == 64 && seed->previous_step == 3);
}

int main(void)
{
    static uint32_t (*const vtable[])(uintptr_t) = {[0x28 / sizeof(uintptr_t)] = track_data};
    descriptor[0] = (uintptr_t)vtable;
    memset(native + NATIVE_NOTES, 0xff, sizeof native - NATIVE_NOTES);
    tk_pattern_init(&pattern);
    failed_snapshot((uintptr_t)descriptor);
    full_selection((uintptr_t)descriptor);
    linked_trigs((uintptr_t)descriptor);
    drop_undo();
    drop(&state->copied.owner);
    tk_stock_step_ref_drop(slots + 2);
    free(state);
}
