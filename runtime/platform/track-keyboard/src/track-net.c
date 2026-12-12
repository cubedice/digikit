#include "track-net.h"
#include "tonnetz.h"
#include "track-memory.h"

typedef struct {
    TkPatternChord chord;
    uint8_t step;
    int8_t offset;
} Snapshot;

typedef struct {
    TkPatternChord rows[TK_PATTERN_CHORDS];
    uint8_t count; /* One past capacity means that the whole take must be refused. */
} Take;

static int32_t samples[TK_TRACKS];
static Snapshot now, previous, pending;
static const TkPattern *active;
static unsigned cycle_length;
static uint32_t boundary;
static bool prior, early, recording, collecting, reviewing;
static Take pass, complete;

void tk_service_net_mod(uint8_t track, int32_t sample)
{
    if (track < TK_TRACKS)
        samples[track] = tk_clamp(sample, -32768, 32768);
}

void tk_net_reset(bool discard_take)
{
    active = NULL;
    prior = early = collecting = false;
    if (discard_take) {
        complete.count = 0;
        reviewing = false;
    }
}

void tk_net_record(bool on)
{
    recording = on;
    if (on)
        tk_net_reset(false);
}

static bool same(const TkPatternChord *a, const TkPatternChord *b)
{
    return a->root == b->root && a->voicing.count == b->voicing.count &&
           tk_bytes_equal(a->voicing.intervals, b->voicing.intervals, a->voicing.count);
}

static void append(const TkPatternChord *chord, uint8_t step)
{
    if (pass.count < TK_PATTERN_CHORDS) {
        pass.rows[pass.count] = *chord;
        pass.rows[pass.count].step = step;
    }
    if (pass.count <= TK_PATTERN_CHORDS)
        ++pass.count;
}

static void capture(const TkPattern *p)
{
    if (!collecting || reviewing)
        return;
    /* Preserve even repeated written chords. They are editable reset points. */
    if (now.chord.voicing.count &&
        (now.chord.step == now.step || !pass.count || !same(&previous.chord, &now.chord)))
        append(&now.chord, now.step);
    if (now.step + 1u == cycle_length) {
        /* Shortening a pattern never deletes changes beyond its current end. */
        for (unsigned i = 0; i < p->chord_count; ++i)
            if (p->chords[i].step >= cycle_length)
                append(p->chords + i, p->chords[i].step);
        complete = pass;
        collecting = false;
    }
}

static void resolve(Snapshot *s, const TkPattern *p, uint8_t step, bool consecutive)
{
    *s = (Snapshot){.step = step};
    const TkPatternChord *anchor = tk_pattern_chord_at(p, step);
    if (!anchor)
        return;
    s->chord = *anchor;
    if (step == anchor->step)
        return;
    if (step & (p->net.grid - 1u)) {
        if (consecutive && step) {
            s->chord = now.chord;
            s->offset = now.offset;
        }
        return;
    }
    int sample = samples[p->net.source - 1u];
    if (!sample)
        return;
    int range = p->net.path == TK_NET_MAJ3 ? 3 : 4;
    int steps = (((sample < 0 ? -sample : sample) * range) + 16384) >> 15;
    int8_t offset = (int8_t)(sample < 0 ? -steps : steps);
    if (steps && tk_net_shift(anchor->root, &anchor->voicing, p->net.path, offset, &s->chord.root,
                              &s->chord.voicing))
        s->offset = offset;
}

int tk_net_tick(const TkPattern *p, uint8_t step, unsigned length, uint32_t serial)
{
    if (!p || !p->net.source || !p->chord_count || recording || step >= length ||
        !tk_net_config_valid(p->net))
        return TK_NET_BYPASS;
    prior = active == p && serial == boundary + 1u && length == cycle_length &&
            (step == now.step + 1u || (step == 0 && now.step + 1u == length));
    if (!prior)
        collecting = false;
    if (!step) {
        pass.count = 0;
        collecting = length <= TK_STEPS && !reviewing;
    }
    previous = now;
    /* Resolve into a separate snapshot, since a held step reads the last one. */
    if (!early || !prior || pending.step != step)
        resolve(&pending, p, step, prior);
    now = pending;
    early = false;
    active = p;
    boundary = serial;
    cycle_length = length;
    capture(p);
    return !prior || !same(&now.chord, &previous.chord) ? TK_NET_CHANGED : TK_NET_HELD;
}

const TkPatternChord *tk_net_at(const TkPattern *p, uint8_t step)
{
    if (p && p == active) {
        const Snapshot *s = NULL;
        if (now.step == step)
            s = &now;
        else if (now.step + 1u == step && step < cycle_length) {
            /* The onset callback can precede publication of the very same boundary.
             * Stage it once. Other tracks and the eventual tick reuse this decision. */
            if (!early) {
                resolve(&pending, p, step, true);
                early = true;
            }
            s = &pending;
        } else if (prior && previous.step == step)
            s = &previous;
        if (s)
            return s->chord.voicing.count ? &s->chord : NULL;
    }
    return tk_pattern_chord_at(p, step);
}

int tk_net_current(TkPatternChord *out)
{
    if (!active || !now.chord.voicing.count)
        return 99;
    *out = now.chord;
    return now.offset;
}

int tk_net_review(void)
{
    if (complete.count > TK_PATTERN_CHORDS)
        return -1;
    reviewing = complete.count != 0;
    if (reviewing)
        collecting = false;
    return complete.count;
}

bool tk_net_row(TkPatternChord *out)
{
    if (!reviewing || out->step >= complete.count)
        return false;
    *out = complete.rows[out->step];
    return true;
}

bool tk_net_accept(TkPattern *p)
{
    if (!reviewing || !p)
        return false;
    memcpy(p->chords, complete.rows, sizeof p->chords);
    p->chord_count = complete.count;
    p->net.source = 0;
    tk_net_reset(true);
    return true;
}

void tk_net_cancel(void)
{
    reviewing = false;
}
