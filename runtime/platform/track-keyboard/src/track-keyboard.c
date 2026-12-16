#include "track-keyboard.h"

#include "performance-engine.h"
#include "track-memory.h"

void tk_init(TkState *s, TkOutput output, void *context)
{
    memset(s, 0, sizeof *s);
    s->params = tk_defaults();
    s->rng = 0x41c64e6du;
    s->voice_limit = 1;
    s->output = output;
    s->context = context;
}

static uint8_t find_pitch(const TkPitch *notes, uint8_t count, uint8_t pitch)
{
    for (uint8_t i = 0; i < count; ++i)
        if (notes[i].pitch == pitch)
            return i;
    return count;
}

static void append(TkPitch *notes, uint8_t *count, uint8_t limit, int pitch, uint8_t velocity,
                   uint8_t ticket)
{
    if (pitch < 0 || pitch > 127 || *count == limit ||
        find_pitch(notes, *count, (uint8_t)pitch) != *count)
        return;
    notes[(*count)++] = (TkPitch){(uint8_t)pitch, velocity, ticket};
}

static void unsend(TkState *s, TkVoice *voice)
{
    if (!voice->sent)
        return;
    TkNoteEvent off = voice->note;
    off.on = 0;
    off.velocity = 0;
    s->output(s->context, &off);
    voice->sent = false;
}

static void stop(TkState *s, TkVoice *voice)
{
    unsend(s, voice);
    *voice = (TkVoice){0};
}

static void start_event(TkState *s, TkVoice *voice, TkNoteEvent event)
{
    if (!s->output)
        return;
    s->serial = (s->serial + 1u) & 0x7fffffffu;
    if (!s->serial)
        s->serial = 1;
    event.token = s->serial;
    if (s->muted || s->output(s->context, &event))
        *voice = (TkVoice){.note = event, .order = ++s->voice_order, .sent = !s->muted};
}

static bool live_input(const TkState *s);
static const TkKey *chord_root(const TkState *s, bool live);

static bool row_key(const TkKey *key)
{
    return key && key->source == TK_PANEL && key->channel == TK_SPLIT_CHANNEL;
}

static bool split_chord(const TkState *s, bool live, const TkKey *root)
{
    return live ? s->params.chord == TK_CHORD_BUILD && root && !root->tone && !row_key(root)
                : (s->seed.change_count || s->seed.previous_step || s->seed.next_step) &&
                      s->params.chord == TK_CHORD_USER;
}

static TkNoteEvent note_event(const TkState *s, TkPitch pitch, uint8_t lane)
{
    TkNoteEvent event = {.pitch = pitch.pitch,
                         .velocity = pitch.velocity,
                         .glide_ticket = pitch.glide_ticket,
                         .lane = lane,
                         .on = 1,
                         .lanes = s->params.poly | s->params.arp << 1};
    if (lane == TK_DIRECT) {
        bool live = live_input(s);
        event.independent_chord = split_chord(s, live, live ? chord_root(s, true) : NULL);
        if (s->direct_copies) {
            event.copies = s->direct_copies;
            memcpy(event.intervals, s->direct_intervals, sizeof event.intervals);
        }
    } else
        event.arp_pattern = s->performance.pattern != TK_PATTERN_OFF;
    return event;
}

static void start(TkState *s, TkVoice *voice, TkPitch pitch, uint8_t lane)
{
    start_event(s, voice, note_event(s, pitch, lane));
}

/* Stock sample machines can sound a simultaneous group with a single
 * envelope. The packed voice uses one velocity and signed 6-bit intervals. */
static bool packed_chord(const TkState *s, const TkPitch *notes, uint8_t count,
                         int8_t intervals[TK_COPIES])
{
    if (count < 2 || count > s->copies + 1u)
        return false;
    for (unsigned i = 1; i < count; ++i) {
        int delta = notes[i].pitch - notes[0].pitch;
        if (delta < -32 || delta > 31 || notes[i].velocity != notes[0].velocity)
            return false;
        intervals[i - 1] = (int8_t)delta;
    }
    return true;
}

void tk_manual_retrig_voice(TkState *s, TkVoice *voice, uint8_t pitch, uint8_t velocity)
{
    stop(s, voice);
    if (velocity) {
        TkNoteEvent note = {
            .pitch = pitch, .velocity = velocity, .on = 1, .lanes = 1, .manual_retrig = true};
        start_event(s, voice, note);
    }
}

void tk_mute_output(TkState *s, bool muted)
{
    if (s->muted == muted)
        return;
    s->muted = muted;
    if (muted) {
        for (uint8_t i = 0; i < TK_NOTES; ++i)
            unsend(s, &s->voices[i]);
        unsend(s, &s->arp_voice);
        for (uint8_t i = 0; i < s->arp_extras; ++i)
            unsend(s, &s->arp_extra[i]);
        return;
    }
    if (s->output)
        for (uint8_t i = 0; i < TK_NOTES; ++i)
            if (s->voices[i].note.token)
                s->voices[i].sent = s->output(s->context, &s->voices[i].note);
}

void tk_retire_arp(TkState *s)
{
    stop(s, &s->arp_voice);
    while (s->arp_extras)
        stop(s, &s->arp_extra[--s->arp_extras]);
    s->tied = false;
}

static bool live_input(const TkState *s)
{
    for (uint8_t i = 0; i < s->key_count; ++i)
        if (s->keys[i].source != TK_SEQUENCER)
            return true;
    return false;
}

static bool selected(TkKey key, bool live)
{
    return (key.source != TK_SEQUENCER) == live;
}

static bool split_keyboard(const TkState *s)
{
    return s->params.chord == TK_CHORD_BUILD && (s->performance.zone || s->performance.split);
}

/* Fold normally switches between a full chord and the note pool. In a split
 * the melody can play alongside the root, without changing its chord or arp. */
static const TkKey *chord_root(const TkState *s, bool live)
{
    if (live || s->params.chord != TK_CHORD_PLAY)
        for (uint8_t i = s->key_count; i > 0; --i) {
            const TkKey *key = &s->keys[i - 1u];
            if (live && row_key(key) && (!key->stolen || s->params.arp))
                return key;
            if (s->params.chord == TK_CHORD_PLAY)
                continue;
            if (live && key->tone && split_keyboard(s))
                continue;
            if (selected(*key, live) && (!key->tone || !key->stolen || s->params.arp))
                return key;
        }
    return NULL;
}

static const uint8_t *scale_steps(uint8_t key)
{
    static const uint8_t major[] = {0, 2, 4, 5, 7, 9, 11};
    static const uint8_t minor[] = {0, 2, 3, 5, 7, 8, 10};
    return key < TK_BUILD_MINOR_C ? major : minor;
}

static uint8_t scale_tonic(uint8_t key)
{
    return (uint8_t)((key - 1u) % 12u);
}

uint16_t tk_build_scale(uint8_t key)
{
    if (!key)
        return 0xfff;
    if (key > TK_BUILD_LAST_KEY)
        return 0;
    uint16_t notes = 0;
    const uint8_t *scale = scale_steps(key);
    uint8_t tonic = scale_tonic(key);
    for (uint8_t i = 0; i < 7; ++i)
        notes |= (uint16_t)(1u << ((tonic + scale[i]) % 12u));
    return notes;
}

static void sort_build_notes(int8_t *offsets, uint8_t count)
{
    for (uint8_t i = 1; i < count; ++i) {
        int8_t offset = offsets[i];
        uint8_t j = i;
        for (; j && offsets[j - 1] > offset; --j)
            offsets[j] = offsets[j - 1];
        offsets[j] = offset;
    }
}

static int8_t scale_interval(const uint8_t *scale, uint8_t degree, uint8_t distance)
{
    uint8_t target = degree + distance;
    return (int8_t)(scale[target % 7] + 12 * (target / 7) - scale[degree]);
}

TkRecipe tk_build_chord(TkBuild build, uint8_t root, uint8_t limit)
{
    static const int8_t thirds[] = {4, 3, 3, 4, 5};
    TkRecipe recipe = {0};
    if (!tk_valid_build(build) || root > 127 || !limit)
        return recipe;

    int8_t third = thirds[build.type];
    int8_t fifth = build.type == TK_BUILD_DIM ? 6 : 7;
    int8_t sixth = 9, seventh = 10, ninth = 14;
    if (build.type == TK_BUILD_AUTO && build.key) {
        const uint8_t *scale = scale_steps(build.key);
        uint8_t position = (uint8_t)((root + 12u - scale_tonic(build.key)) % 12u);
        uint8_t degree = 0;
        while (degree < 7 && scale[degree] != position)
            ++degree;
        if (degree == 7) {
            recipe.count = 1;
            return recipe;
        }
        third = scale_interval(scale, degree, 2);
        fifth = scale_interval(scale, degree, 4);
        sixth = scale_interval(scale, degree, 5);
        seventh = scale_interval(scale, degree, 6);
        ninth = scale_interval(scale, degree, 8);
    }

    /* Keep the root and identifying tone first when the destination has fewer voices.
     * Extensions outrank a perfect fifth, while an altered fifth defines the quality. */
    int8_t offsets[5] = {0};
    uint8_t count = 1;
    if (fifth != 7)
        offsets[count++] = fifth;
    offsets[count++] = third;
    const int8_t extensions[] = {0, sixth, seventh, 11, ninth, ninth};
    if (build.extension != TK_BUILD_TRI)
        offsets[count++] = extensions[build.extension];
    if (build.extension == TK_BUILD_9)
        offsets[count++] = seventh;
    if (fifth == 7)
        offsets[count++] = fifth;
    if (limit > TK_BUILD_NOTES)
        limit = TK_BUILD_NOTES;
    if (count > limit)
        count = limit;

    sort_build_notes(offsets, count);
    if (count > 1 && build.inversion != TK_BUILD_AUTO_INV) {
        int direction = build.inversion < 0 ? -1 : 1;
        for (int i = build.inversion; i; i -= direction) {
            offsets[direction > 0 ? 0 : count - 1] += (int8_t)(12 * direction);
            sort_build_notes(offsets, count);
        }
    }
    for (uint8_t i = 0; i < count; ++i) {
        int pitch = root + offsets[i];
        if (pitch >= 0 && pitch <= 127)
            recipe.notes[recipe.count++].interval = offsets[i];
    }
    if (!recipe.count)
        recipe.count = 1;
    return recipe;
}

/* With already shared pitches removed, match the smaller ordered set to
 * the larger one. Skip unmatched notes when a voicing gains or loses voices. */
static unsigned voice_motion(const uint8_t *a, unsigned na, const uint8_t *b, unsigned nb)
{
    if (na > nb)
        return voice_motion(b, nb, a, na);

    unsigned cost[TK_BUILD_NOTES + 1] = {0};
    for (unsigned i = 1; i <= na; ++i)
        cost[i] = UINT16_MAX;
    for (unsigned j = 0; j < nb; ++j) {
        unsigned matched = na < j + 1 ? na : j + 1;
        for (unsigned i = matched; i > 0; --i) {
            int delta = a[i - 1] - b[j];
            unsigned move = cost[i - 1] + (unsigned)(delta < 0 ? -delta : delta);
            if (move < cost[i])
                cost[i] = move;
        }
    }
    return cost[na];
}

static unsigned shared_pitches(const TkRecipe *recipe, uint8_t root,
                               const TkVoicingReference *reference, unsigned *motion)
{
    uint8_t a[TK_BUILD_NOTES], b[TK_BUILD_NOTES];
    unsigned na = 0, nb = 0, shared = 0;
    unsigned i = 0, j = 0;
    while (i < recipe->count && j < reference->count) {
        uint8_t pitch = (uint8_t)(root + recipe->notes[i].interval);
        uint8_t previous = reference->pitches[j];
        if (pitch == previous) {
            ++shared;
            ++i;
            ++j;
        } else if (pitch < previous) {
            a[na++] = pitch;
            ++i;
        } else {
            b[nb++] = previous;
            ++j;
        }
    }
    while (i < recipe->count)
        a[na++] = (uint8_t)(root + recipe->notes[i++].interval);
    while (j < reference->count)
        b[nb++] = reference->pitches[j++];
    *motion = voice_motion(a, na, b, nb);
    return shared;
}

TkBuild tk_resolve_build(TkBuild build, uint8_t root, uint8_t limit,
                         const TkVoicingReference *reference)
{
    if (build.inversion != TK_BUILD_AUTO_INV)
        return build;

    TkBuild best = build;
    best.inversion = 0;
    unsigned best_count = 0, best_shared = 0, best_motion = UINT16_MAX;
    /* Visit smaller inversions first. Keep the first candidate on an exact tie. */
    static const int8_t inversions[] = {0, -1, 1, -2, 2, -3, 3};
    for (unsigned i = 0; i < sizeof inversions; ++i) {
        build.inversion = inversions[i];
        TkRecipe candidate = tk_build_chord(build, root, limit);
        if (candidate.count < best_count)
            continue;
        unsigned motion;
        unsigned shared = shared_pitches(&candidate, root, reference, &motion);
        if (candidate.count > best_count || shared > best_shared ||
            (shared == best_shared && motion < best_motion)) {
            best = build;
            best_count = candidate.count;
            best_shared = shared;
            best_motion = motion;
        }
    }
    return best;
}

TkRecipe tk_memory_chord(const TkChordMemory *memory, uint8_t root, uint8_t limit)
{
    TkRecipe recipe = {0};
    if (!memory->count || memory->count > TK_BUILD_NOTES || root > 127 || !limit)
        return recipe;
    for (uint8_t i = 0; i < memory->count && recipe.count < limit; ++i) {
        int pitch = root + memory->intervals[i];
        if (pitch >= 0 && pitch <= 127)
            recipe.notes[recipe.count++].interval = memory->intervals[i];
    }
    if (!recipe.count)
        recipe.count = 1;
    return recipe;
}

static uint8_t build_direct_limit(const TkState *s, bool packed)
{
    uint8_t voices = s->voice_limit;
    if (packed && !s->params.strum_ms && s->copies && voices && voices < s->copies + 1u)
        voices = (uint8_t)(s->copies + 1u);
    return voices < s->params.voices ? voices : s->params.voices;
}

uint8_t tk_build_limit(const TkState *s)
{
    return s->params.arp ? TK_BUILD_NOTES : build_direct_limit(s, false);
}

TkRecipe tk_held_build(const TkState *s, uint8_t root)
{
    if (s->params.chord == TK_CHORD_BUILD)
        for (uint8_t i = s->key_count; i > 0; --i) {
            const TkKey *key = &s->keys[i - 1];
            if (key->source != TK_SEQUENCER && !key->tone && key->pitch == root)
                return key->memory.count ? tk_memory_chord(&key->memory, root, tk_build_limit(s))
                                         : tk_build_chord(key->build, root, tk_build_limit(s));
        }
    return (TkRecipe){0};
}

void tk_set_build(TkState *s, TkBuild build)
{
    if (tk_valid_build(build))
        s->build = build;
}

void tk_set_memory(TkState *s, const TkChordMemory *memory)
{
    if (memory && tk_valid_memory(memory))
        s->memory = *memory;
    else
        s->memory = (TkChordMemory){0};
}

static uint8_t fixed_chord(const TkParams *params, TkKey root, TkPitch *notes)
{
    static const int8_t shape[TK_CHORD_COUNT][4] = {
        [TK_CHORD_MAJ] = {0, 4, 7, -1},  [TK_CHORD_MAJ6] = {0, 4, 7, 9},
        [TK_CHORD_SUS2] = {0, 2, 7, -1}, [TK_CHORD_MIN6] = {0, 3, 7, 9},
        [TK_CHORD_MIN] = {0, 3, 7, -1},  [TK_CHORD_SUS4] = {0, 5, 7, -1},
        [TK_CHORD_ADD9] = {0, 4, 7, 14}, [TK_CHORD_DOM7] = {0, 4, 7, 10},
        [TK_CHORD_DIM] = {0, 3, 6, -1},  [TK_CHORD_MIN7] = {0, 3, 7, 10},
        [TK_CHORD_MAJ7] = {0, 4, 7, 11}, [TK_CHORD_AUG] = {0, 4, 8, -1},
    };
    uint8_t n = 0;
    const int8_t *intervals = shape[params->chord];
    uint8_t size = intervals[3] < 0 ? 3 : 4;
    uint8_t inv = params->voicing == TK_VOICE_INV1 || params->voicing == TK_VOICE_INV2
                      ? (uint8_t)(params->voicing - TK_VOICE_INV1 + 1)
                      : 0;
    for (uint8_t i = 0; i < size; ++i) {
        uint8_t j = params->voicing == TK_VOICE_OPEN
                        ? (i == 0 ? 0 : (i == size - 1 ? 1 : (uint8_t)(i + 1)))
                        : (uint8_t)((i + inv) % size);
        int offset =
            intervals[j] + (j < inv || (params->voicing == TK_VOICE_OPEN && j == 1) ? 12 : 0);
        append(notes, &n, TK_NOTES, root.pitch + offset, root.velocity, root.glide_ticket);
    }
    return n;
}

bool tk_fixed_chord_recipe(const TkParams *params, uint8_t root, TkRecipe *out)
{
    if (!tk_valid(params) || root > 127 || params->chord == TK_CHORD_PLAY ||
        params->chord == TK_CHORD_USER || params->chord >= TK_CHORD_BUILD)
        return false;
    TkPitch pitches[TK_BUILD_NOTES];
    *out = (TkRecipe){.count = fixed_chord(params, (TkKey){.pitch = root}, pitches)};
    for (uint8_t i = 0; i < out->count; ++i)
        out->notes[i].interval = (int8_t)(pitches[i].pitch - root);
    return out->count != 0;
}

/* A Split row gives its key the chord, whatever CHRD the track has. */
TkRecipe tk_row_chord(const TkState *s, const TkKey *key)
{
    if (!row_key(key) || !key->memory.count)
        return (TkRecipe){0};
    return tk_memory_chord(&key->memory, key->pitch,
                           s->params.arp ? TK_BUILD_NOTES : build_direct_limit(s, true));
}

static uint8_t chord(const TkState *s, TkKey root, bool direct, TkPitch *notes)
{
    uint8_t n = 0;
    TkRecipe built;
    const TkRecipe *recipe = &s->user;
    if (row_key(&root) || s->params.chord == TK_CHORD_BUILD) {
        uint8_t limit = direct
                            ? build_direct_limit(s, root.source == TK_SEQUENCER || row_key(&root))
                            : TK_BUILD_NOTES;
        built = root.memory.count ? tk_memory_chord(&root.memory, root.pitch, limit)
                                  : tk_build_chord(root.build, root.pitch, limit);
        recipe = &built;
    }
    if (row_key(&root) || s->params.chord == TK_CHORD_USER || s->params.chord == TK_CHORD_BUILD) {
        for (uint8_t i = 0; i < recipe->count; ++i) {
            TkRecipeNote note = recipe->notes[i];
            append(notes, &n, TK_NOTES, root.pitch + note.interval,
                   note.velocity ? note.velocity : root.velocity, root.glide_ticket);
        }
        return n;
    }
    return fixed_chord(&s->params, root, notes);
}

static uint8_t single_input(const TkState *s, bool live, bool direct, bool tones, TkPitch *notes)
{
    uint8_t n = 0;
    for (uint8_t i = 0; i < s->key_count; ++i) {
        TkKey key = s->keys[i];
        if (selected(key, live) && (!tones || key.tone) && (!direct || !key.stolen))
            append(notes, &n, TK_NOTES, key.pitch, key.velocity, key.glide_ticket);
    }
    return n;
}

static uint8_t input(const TkState *s, const TkKey *root, bool live, bool direct, TkPitch *notes)
{
    if (root && !root->tone)
        return chord(s, *root, direct, notes);
    if (root || s->params.chord == TK_CHORD_PLAY)
        return single_input(s, live, direct, root != NULL, notes);
    return 0;
}

/* Resolve the same unexpanded voicing for the rhythm editor and its player.
 * The traversal candidates may already include several extra octaves. */
uint8_t tk_pattern_pitches(const TkState *s, TkPitch notes[TK_NOTES])
{
    bool live = live_input(s);
    return input(s, chord_root(s, live), live, false, notes);
}

static uint8_t duration_count(const TkState *s)
{
    if (s->performance.pattern) {
        int spread = s->params.octaves;
        return (uint8_t)(16 * (1 + (spread < 0 ? -spread : spread)));
    }
    uint8_t n = s->candidate_count;
    return s->params.order == TK_ORDER_UPDN && n > 1 ? (uint8_t)(2u * n - 2u) : n;
}

static void rebuild_arp(TkState *s, const TkPitch *input_notes, uint8_t n, bool restart,
                        bool keep_gate)
{
    unsigned layers =
        s->params.octaves < 0 ? (unsigned)-s->params.octaves : (unsigned)s->params.octaves;
    int sign = s->params.octaves < 0 ? -1 : 1;
    s->candidate_count = 0;
    for (unsigned layer = 0; layer <= layers; ++layer)
        for (uint8_t i = 0; i < n; ++i)
            append(s->candidates, &s->candidate_count, TK_CANDIDATES,
                   input_notes[i].pitch + sign * 12 * (int)layer, input_notes[i].velocity,
                   input_notes[i].glide_ticket);
    if (s->params.order == TK_ORDER_UP || s->params.order == TK_ORDER_DOWN ||
        s->params.order == TK_ORDER_UPDN) {
        for (uint8_t i = 1; i < s->candidate_count; ++i) {
            TkPitch pitch = s->candidates[i];
            uint8_t j = i;
            while (j &&
                   (s->params.order == TK_ORDER_DOWN ? s->candidates[j - 1].pitch < pitch.pitch
                                                     : s->candidates[j - 1].pitch > pitch.pitch)) {
                s->candidates[j] = s->candidates[j - 1];
                --j;
            }
            s->candidates[j] = pitch;
        }
    }
    if (!s->params.arp || !s->candidate_count) {
        s->playing = false;
        tk_retire_arp(s);
        return;
    }
    if (!keep_gate && !s->performance.pattern && s->arp_voice.note.token &&
        find_pitch(s->candidates, s->candidate_count, s->arp_voice.note.pitch) ==
            s->candidate_count)
        tk_retire_arp(s);
    if (!s->playing || (restart && (!s->performance.pattern || s->params.reset == TK_RESET_TRIG))) {
        uint8_t count = duration_count(s);
        if (s->params.reset == TK_RESET_TRIG ||
            (s->params.reset == TK_RESET_PATTERN && !s->have_cycle))
            s->cursor = 0;
        else if (s->params.reset == TK_RESET_PATTERN) {
            uint8_t num, den;
            if (!tk_rate_division(s->params.rate, &num, &den))
                return;
            uint64_t span = (uint64_t)TK_TICKS_PER_QUARTER * num;
            uint64_t elapsed = s->clock - s->cycle;
            s->cursor = (uint8_t)(((elapsed % (span * count)) * den / span) % count);
        }
        s->swung = false;
        s->interval_remainder = 0;
        s->next = s->clock;
        s->playing = true;
    }
}

static void strum(TkState *s, bool immediate, uint8_t resume)
{
    while (s->strum_index < s->direct_count) {
        if (s->strum_index == s->free_notes && s->strum_index < resume) {
            s->strum_index = resume;
            s->strum_due = tk_sweep_delay(s);
            continue;
        }
        if (!immediate && s->time_us - s->strum_start < s->strum_due)
            break;
        uint8_t i = s->strum_index++;
        if (s->reverse && i >= s->free_notes)
            i = (uint8_t)(s->direct_count - 1u - (i - s->free_notes));
        if (!immediate)
            s->strum_due = tk_sweep_delay(s);
        uint8_t free_slot = TK_NOTES;
        bool already_playing = false;
        uint8_t limit = s->params.voices < s->voice_limit ? s->params.voices : s->voice_limit;
        bool recycle = s->direct_count > limit;
        uint8_t active = 0, oldest = TK_NOTES;
        for (uint8_t j = 0; j < TK_NOTES; ++j) {
            const TkNoteEvent *note = &s->voices[j].note;
            if (!note->token)
                free_slot = j;
            else if (note->pitch == s->direct[i].pitch)
                already_playing = true;
            else if (recycle) {
                ++active;
                if ((oldest == TK_NOTES || s->voices[j].order < s->voices[oldest].order) &&
                    find_pitch(s->direct, s->free_notes, note->pitch) == s->free_notes)
                    oldest = j;
            }
        }
        if (already_playing)
            continue;
        /* Multi-octave harps rotate the chord voices; melody notes stay held. */
        if (recycle && active >= limit) {
            if (oldest == TK_NOTES)
                continue;
            stop(s, &s->voices[oldest]);
            free_slot = oldest;
        }
        if (free_slot < TK_NOTES)
            start(s, &s->voices[free_slot], s->direct[i], TK_DIRECT);
    }
}

/* Reserve the newest melody pitches first. A melody note shared with a
 * chord keeps a single voice until both owners have released it. */
static uint8_t add_melody(const TkState *s, TkPitch *notes, uint8_t *count, uint8_t limit)
{
    TkPitch mixed[TK_NOTES];
    uint8_t melody = 0;
    for (unsigned i = s->key_count; i && melody < limit; --i) {
        const TkKey *key = &s->keys[i - 1u];
        if (key->source != TK_SEQUENCER && key->tone)
            append(mixed, &melody, limit, key->pitch, key->velocity, key->glide_ticket);
    }
    if (melody) {
        uint8_t n = melody;
        if (s->params.strum_ms && s->performance.style == TK_STYLE_HARP && s->performance.span) {
            /* A harp rotates voices. Keep every source pitch (including a shared
             * melody pitch) so playing the melody doesn't reorder its sweep. */
            for (unsigned i = 0; i < *count && n < TK_NOTES; ++i)
                mixed[n++] = notes[i];
        } else {
            for (unsigned i = 0; i < *count; ++i)
                append(mixed, &n, limit, notes[i].pitch, notes[i].velocity, notes[i].glide_ticket);
        }
        memcpy(notes, mixed, n * sizeof mixed[0]);
        *count = n;
    }
    return melody;
}

static void remember_build(TkState *s, const TkPitch *notes, uint8_t count)
{
    if (count > TK_BUILD_NOTES)
        count = TK_BUILD_NOTES;
    if (count) {
        s->build_reference.count = count;
        for (uint8_t i = 0; i < count; ++i)
            s->build_reference.pitches[i] = notes[i].pitch;
    }
}

static void rebuild_output(TkState *s, bool restart, bool revoice)
{
    bool live = live_input(s);
    const TkKey *root = chord_root(s, live);
    bool row = row_key(root);
    bool play = (!row && s->params.chord == TK_CHORD_PLAY) || (root && root->tone);
    bool split = split_chord(s, live, root);
    bool live_build = live && split;
    TkPitch notes[TK_NOTES];
    uint8_t n = input(s, root, live, false, notes);
    rebuild_arp(s, notes, n, restart, revoice);
    if (live_build && s->params.arp)
        remember_build(s, notes, n);
    n = 0;
    if ((s->params.poly && (!s->params.arp || s->blend)) || (row && !s->params.arp && !play))
        n = input(s, root, live, true, notes);
    else if (live && !s->params.arp) {
        /* A stock mono track can play the other row without enabling POLY
         * on its own keyboard or changing how the sequencer plays it. */
        for (unsigned i = s->key_count; i; --i) {
            const TkKey *k = &s->keys[i - 1];
            if (row_key(k) || (k->source == TK_PANEL && k->channel == TK_LEAD_CHANNEL)) {
                append(notes, &n, 1, k->pitch, k->velocity, k->glide_ticket);
                play = true;
                break;
            }
        }
    }
    uint8_t copies = 0;
    int8_t intervals[TK_COPIES] = {0};
    if (live_build && !s->params.arp)
        remember_build(s, notes, n);
    if (n > 1 && s->copies && !play && !s->params.strum_ms && !split) {
        /* A chord without strum on a backend that copies a voice: its first note, the others as copies of that note's voice (one voice, no
         * helper). VOIC still limits the notes. A chord with more notes, a velocity of its own or an interval past -32 .. 31 keeps a voice per note. */
        uint8_t keep = n < s->params.voices ? n : s->params.voices;
        if (packed_chord(s, notes, keep, intervals)) {
            copies = (uint8_t)(keep - 1u);
            n = 1;
        } else {
            memset(intervals, 0, sizeof intervals);
        }
    }
    uint8_t limit = s->params.voices < s->voice_limit ? s->params.voices : s->voice_limit;
    if (n > limit && play) {
        while (n > limit) {
            uint8_t cut = 0;
            uint64_t oldest = UINT64_MAX;
            for (uint8_t i = 0; i < TK_NOTES; ++i) {
                TkVoice voice = s->voices[i];
                uint8_t j = find_pitch(notes, n, voice.note.pitch);
                if (voice.note.token && j < n && voice.order < oldest) {
                    oldest = voice.order;
                    cut = j;
                }
            }
            for (uint8_t i = 0; i < s->key_count; ++i)
                if (selected(s->keys[i], live) && (!root || s->keys[i].tone) &&
                    s->keys[i].pitch == notes[cut].pitch)
                    s->keys[i].stolen = true;
            --n;
            for (uint8_t i = cut; i < n; ++i)
                notes[i] = notes[i + 1];
        }
    } else if (n > limit) {
        n = limit;
    }
    uint8_t free_notes = 0;
    if (live && !row && split_keyboard(s) && (s->params.poly || s->params.arp))
        free_notes = add_melody(s, notes, &n, limit);
    if (!play && s->params.strum_ms && s->performance.style && n > free_notes) {
        uint8_t count =
            tk_prepare_sweep(&s->performance, notes + free_notes, (uint8_t)(n - free_notes),
                             (uint8_t)(TK_NOTES - free_notes));
        n = (uint8_t)(free_notes + count);
    }
    bool melody_change =
        s->direct_count > s->free_notes && n > free_notes &&
        (free_notes != s->free_notes ||
         (free_notes && !tk_bytes_equal(notes, s->direct, free_notes * sizeof notes[0]))) &&
        s->direct[s->free_notes].pitch == notes[free_notes].pitch;
    uint8_t resume = 0;
    if (melody_change && s->performance.style == TK_STYLE_HARP && s->strum_index > s->free_notes &&
        (s->direct_count > limit || n > limit)) {
        /* Replaying the whole prefix would restrike notes already retired
         * by the voice limit. Only the new melody is due immediately. */
        resume = (uint8_t)(free_notes + s->strum_index - s->free_notes);
        if (resume > n || s->strum_index == s->direct_count)
            resume = n;
    }
    for (uint8_t i = 0; i < TK_NOTES; ++i) {
        TkNoteEvent *voice = &s->voices[i].note;
        if (!voice->token)
            continue;
        uint8_t next = find_pitch(notes, n, voice->pitch);
        /* Releasing a melody can expose an expired or still upcoming harp pitch. */
        if (next == n ||
            (resume && next >= free_notes && (next >= resume || next + limit < resume))) {
            stop(s, &s->voices[i]);
        } else if (!play && notes[next].glide_ticket &&
                   voice->glide_ticket != notes[next].glide_ticket) {
            if (live_build &&
                (s->memory.count || s->build.inversion == TK_BUILD_AUTO_INV || next < free_notes ||
                 find_pitch(s->direct, s->free_notes, voice->pitch) < s->free_notes))
                voice->glide_ticket =
                    notes[next].glide_ticket; /* Future retrigs follow the new root. */
            else
                stop(s, &s->voices[i]);
        }
    }
    if (copies != s->direct_copies ||
        !tk_bytes_equal(intervals, s->direct_intervals, sizeof intervals)) {
        /* Another shape for the same first note: its voice starts again with the new copies. */
        for (uint8_t i = 0; i < TK_NOTES; ++i)
            if (s->voices[i].note.token)
                stop(s, &s->voices[i]);
        s->direct_copies = copies;
        memcpy(s->direct_intervals, intervals, sizeof intervals);
        s->direct_count = 0;
    }
    if (n != s->direct_count || free_notes != s->free_notes ||
        !tk_bytes_equal(notes, s->direct, n * sizeof notes[0])) {
        if (!melody_change) {
            bool sweeping = !play && s->params.strum_ms;
            s->reverse = sweeping && s->performance.style == TK_STYLE_DOWN;
            if (sweeping && !revoice && n > free_notes && s->performance.style == TK_STYLE_ALT) {
                s->reverse = s->alternate;
                s->alternate = !s->alternate;
            }
            s->strum_start = s->time_us;
        }
        memcpy(s->direct, notes, n * sizeof notes[0]);
        s->direct_count = n;
        s->free_notes = free_notes;
        s->strum_index = 0;
        s->strum_due = 0;
    } else {
        revoice = false;
    }
    /* A held voicing changes now. STRM times the attack of a new root. */
    strum(s, play || revoice, resume);
}

static void rebuild(TkState *s, bool restart)
{
    rebuild_output(s, restart, false);
}

void tk_revoice_build(TkState *s)
{
    if (s->params.chord != TK_CHORD_BUILD)
        return;
    bool changed = false;
    for (uint8_t i = 0; i < s->key_count; ++i) {
        TkKey *key = &s->keys[i];
        if (key->source == TK_SEQUENCER || key->tone || row_key(key))
            continue;
        TkBuild build = s->memory.count ? s->build
                                        : tk_resolve_build(s->build, key->pitch, tk_build_limit(s),
                                                           &s->build_reference);
        if (!tk_bytes_equal(&key->build, &build, sizeof build) ||
            !tk_bytes_equal(&key->memory, &s->memory, sizeof s->memory)) {
            key->build = build;
            key->memory = s->memory;
            changed = true;
        }
    }
    if (changed)
        rebuild_output(s, false, true);
}

TkChordMemory tk_window_memory(uint16_t pitch_classes, uint8_t floor)
{
    TkChordMemory memory = {0};
    for (uint8_t offset = 0; offset < 12u && memory.count < TK_BUILD_NOTES; ++offset)
        if (pitch_classes & (1u << ((floor + offset) % 12u)))
            memory.intervals[memory.count++] = (int8_t)offset;
    if (!memory.count)
        memory.count = 1;
    return memory;
}

void tk_revoice_window(TkState *s, uint16_t pitch_classes)
{
    bool changed = false;
    for (uint8_t i = 0; i < s->key_count; ++i) {
        TkKey *key = &s->keys[i];
        if (key->source == TK_SEQUENCER || key->tone || row_key(key))
            continue;
        TkChordMemory memory = tk_window_memory(pitch_classes, key->pitch);
        if (!tk_bytes_equal(&key->memory, &memory, sizeof memory)) {
            key->memory = memory;
            changed = true;
        }
    }
    if (changed)
        rebuild_output(s, false, true);
}

void tk_revoice_progression(TkState *s, uint8_t tonic, const TkChordMemory *memory)
{
    tk_set_memory(s, memory);
    bool changed = false;
    for (uint8_t i = 0; i < s->key_count; ++i) {
        TkKey *key = &s->keys[i];
        if (key->source == TK_SEQUENCER || key->tone || row_key(key))
            continue;
        uint8_t pitch = key->pitch;
        if (tonic < 12) {
            pitch = (uint8_t)(12 * (pitch / 12) + tonic);
            if (pitch > 127)
                pitch -= 12;
        }
        if (pitch != key->pitch || !tk_bytes_equal(&key->memory, &s->memory, sizeof s->memory)) {
            key->pitch = pitch;
            key->memory = s->memory;
            changed = true;
        }
    }
    if (changed)
        rebuild_output(s, false, true);
}

bool tk_retrig_live(TkState *s, uint8_t root)
{
    if (!s->params.poly || s->params.arp || !s->direct_count)
        return false;
    const TkKey *key = chord_root(s, true);
    bool play = s->params.chord == TK_CHORD_PLAY || (key && key->tone);
    if (!play && (!key || key->pitch != root))
        return false;
    TkNoteEvent notes[TK_NOTES];
    uint8_t count = 0;
    for (uint8_t i = 0; i < TK_NOTES; ++i) {
        TkVoice *voice = &s->voices[i];
        if (voice->note.token && (!play || voice->note.pitch == root)) {
            notes[count++] = voice->note;
            stop(s, voice);
        }
    }
    uint8_t n = 0;
    for (uint8_t i = 0; i < TK_NOTES && n < count; ++i)
        if (!s->voices[i].note.token)
            start_event(s, &s->voices[i], notes[n++]);
    return count != 0;
}

void tk_set_backend(TkState *s, uint8_t max_voices, bool blend)
{
    s->voice_limit = max_voices <= TK_NOTES ? max_voices : TK_NOTES;
    s->blend = blend;
    rebuild(s, false);
}

void tk_set_copies(TkState *s, uint8_t copies)
{
    copies = copies <= TK_COPIES ? copies : TK_COPIES;
    if (s->copies == copies)
        return;
    s->copies = copies;
    rebuild(s, false);
}

bool tk_configure(TkState *s, const TkParams *params, const TkRecipe *user)
{
    if (!tk_valid(params) || tk_chord_follows(params->chord) || !tk_valid_recipe(user))
        return false;
    if (s->params.rate != params->rate)
        s->interval_remainder = 0;
    if (!s->params.poly && params->poly)
        for (uint8_t i = 0; i < s->key_count; ++i)
            s->keys[i].stolen = false;
    if (s->params.chord != params->chord)
        s->build_reference.count = 0;
    s->params = *params;
    s->user = *user;
    rebuild(s, false);
    return true;
}

void tk_arp_traversal(TkState *s, const TkParams *params)
{
    /* The next onset uses the new gate. The sounding note keeps its deadline. */
    s->params.gate = params->gate;
    if (s->params.rate != params->rate) {
        s->params.rate = params->rate;
        s->interval_remainder = 0;
    }
    if (s->params.order == params->order && s->params.octaves == params->octaves)
        return;
    s->params.order = params->order;
    s->params.octaves = params->octaves;
    if (s->playing) {
        TkPitch notes[TK_NOTES];
        bool live = live_input(s);
        uint8_t count = input(s, chord_root(s, live), live, false, notes);
        rebuild_arp(s, notes, count, false, true);
    }
}

static uint8_t key_index(TkState *s, uint8_t source, uint8_t channel, uint32_t id)
{
    for (uint8_t i = 0; i < s->key_count; ++i)
        if (s->keys[i].source == source && s->keys[i].channel == channel && s->keys[i].id == id)
            return i;
    return s->key_count;
}

static void remove_key(TkState *s, uint8_t i)
{
    --s->key_count;
    for (; i < s->key_count; ++i)
        s->keys[i] = s->keys[i + 1];
}

static void remove_seed(TkState *s)
{
    for (uint8_t i = s->key_count; i > 0; --i)
        if (s->keys[i - 1].source == TK_SEQUENCER)
            remove_key(s, (uint8_t)(i - 1));
    s->seed.count = s->seed.change_count = 0;
    s->seed.previous_step = s->seed.next_step = 0;
    s->seed_started = 0;
    s->seed_change = 0;
}

static bool advance_voicing(TkState *s, uint64_t ticks)
{
    if (s->seed_change == s->seed.change_count)
        return false;
    uint64_t gate = s->seed.notes[0].gate_ticks;
    if (gate && ticks >= gate)
        return false;
    uint8_t first = s->seed_change;
    while (s->seed_change < s->seed.change_count &&
           s->seed.revoice.changes[s->seed_change].ticks <= ticks)
        ++s->seed_change;
    if (s->seed_change == first)
        return false;
    uint32_t voicing = s->seed.revoice.changes[s->seed_change - 1u].voicing;
    s->user = (TkRecipe){.count = (uint8_t)tk_voicing_count(voicing)};
    for (uint8_t i = 0; i < s->user.count; ++i)
        s->user.notes[i].interval = (int8_t)(tk_voicing_pitch(voicing, i) - s->seed.notes[0].pitch);
    return true;
}

static void advance_seed(TkState *s, bool fresh, bool handoff)
{
    if (!s->seed.count)
        return;
    uint64_t ticks = s->clock - s->seed_start;
    uint64_t elapsed_us = s->time_us - s->seed_time_us;
    /* The due-event poll may follow the clock tick at the seam between two
     * linked trigs. Bound the extra hold if the successor was muted or removed. */
    uint64_t deadline = s->seed.length_ticks;
    if (deadline && s->seed.next_step && !s->params.arp)
        deadline += TK_TICKS_PER_QUARTER / 32u;
    if (deadline && ticks >= deadline) {
        remove_seed(s);
        rebuild(s, false);
        return;
    }
    bool changed = fresh;
    for (uint8_t i = 0; i < s->seed.count; ++i) {
        TkSeedNote note = s->seed.notes[i];
        uint16_t bit = (uint16_t)(1u << i);
        if (elapsed_us < note.delay_us)
            continue;
        if (!(s->seed_started & bit)) {
            if (note.gate_ticks && ticks >= note.gate_ticks) {
                s->seed_started |= bit;
                continue;
            }
            if (s->key_count == TK_KEYS)
                continue;
            s->keys[s->key_count++] = (TkKey){
                .source = TK_SEQUENCER,
                .id = i,
                .pitch = note.pitch,
                .velocity = note.velocity,
                .down = true,
                .build = s->build,
                .memory = s->memory,
            };
            s->seed_started |= bit;
            changed = true;
        } else if (note.gate_ticks && ticks >= note.gate_ticks) {
            uint8_t j = key_index(s, TK_SEQUENCER, 0, i);
            if (j < s->key_count) {
                remove_key(s, j);
                changed = true;
            }
        }
    }
    bool revoice = advance_voicing(s, ticks);
    if ((changed || revoice) && !live_input(s))
        rebuild_output(s, fresh && !handoff, handoff || (revoice && !fresh));
}

bool tk_seed(TkState *s, const TkSeed *seed)
{
    if (!tk_seed_valid(seed) || (s->params.chord != TK_CHORD_PLAY && seed->count != 1) ||
        (seed->change_count && s->params.chord != TK_CHORD_USER))
        return false;
    bool handoff = s->seed.count && s->seed.next_step && seed->previous_step &&
                   s->params.chord == TK_CHORD_USER && !s->params.arp;
    if (!live_input(s) && !handoff) {
        for (uint8_t i = 0; i < TK_NOTES; ++i)
            stop(s, &s->voices[i]);
        if (!s->performance.pattern || s->params.reset == TK_RESET_TRIG)
            tk_retire_arp(s);
        s->direct_count = 0;
        s->free_notes = 0;
        s->strum_index = 0;
    }
    remove_seed(s);
    s->seed = *seed;
    s->seed_start = s->clock;
    s->seed_time_us = s->time_us;
    advance_seed(s, true, handoff);
    return true;
}

void tk_stop_seed(TkState *s)
{
    remove_seed(s);
    rebuild(s, false);
}

void tk_stop_transport(TkState *s)
{
    s->have_cycle = false;
    tk_stop_seed(s);
}
bool tk_press(TkState *s, uint8_t source, uint8_t channel, uint32_t id, int pitch, int velocity)
{
    return tk_press_gesture(s, source, channel, id, pitch, velocity, 0, -1);
}

static bool press_gesture(TkState *s, uint8_t source, uint8_t channel, uint32_t id, int pitch,
                          int velocity, uint8_t ticket, int8_t retrig_rate, bool tone,
                          const TkChordMemory *row)
{
    if (source >= TK_SEQUENCER || channel > 15 || pitch < 0 || pitch > 127 || velocity < 1 ||
        velocity > 127)
        return false;
    uint8_t i = key_index(s, source, channel, id);
    if (i < s->key_count && s->keys[i].down)
        return false;
    /* Retain independent input owners while reserving room for a seed. */
    uint8_t live_keys = 0;
    for (uint8_t j = 0; j < s->key_count; ++j)
        if (s->keys[j].source != TK_SEQUENCER)
            ++live_keys;
    if (i == s->key_count && live_keys == TK_INPUT_KEYS)
        return false;
    bool live = live_input(s);
    if (tone || s->params.chord == TK_CHORD_PLAY) {
        TkPitch pitches[TK_NOTES];
        uint8_t n = single_input(s, true, false, s->params.chord != TK_CHORD_PLAY, pitches);
        if (n == TK_NOTES && find_pitch(pitches, n, (uint8_t)pitch) == n)
            return false;
    }
    if (i < s->key_count)
        remove_key(s, i);
    s->keys[s->key_count++] = (TkKey){
        .source = source,
        .channel = channel,
        .id = id,
        .pitch = (uint8_t)pitch,
        .velocity = (uint8_t)velocity,
        .glide_ticket = ticket,
        .retrig_rate = retrig_rate,
        .down = true,
        .tone = tone,
        .build =
            !tone && s->params.chord == TK_CHORD_BUILD && !s->memory.count
                ? tk_resolve_build(s->build, (uint8_t)pitch, tk_build_limit(s), &s->build_reference)
                : s->build,
        .memory = row ? *row : s->memory,
    };
    rebuild(s, !live);
    return true;
}

bool tk_press_gesture(TkState *s, uint8_t source, uint8_t channel, uint32_t id, int pitch,
                      int velocity, uint8_t ticket, int8_t retrig_rate)
{
    return press_gesture(s, source, channel, id, pitch, velocity, ticket, retrig_rate, false, NULL);
}

bool tk_press_tone(TkState *s, uint8_t source, uint8_t channel, uint32_t id, int pitch,
                   int velocity, uint8_t ticket, int8_t retrig_rate)
{
    return press_gesture(s, source, channel, id, pitch, velocity, ticket, retrig_rate, true, NULL);
}

/* The row resolves harmony once per press. Releasing a newer root restores
 * the previous voicing, even if the destination normally plays single notes. */
bool tk_press_row(TkState *s, uint32_t id, uint8_t pitch, uint8_t velocity,
                  const TkChordMemory *chord)
{
    return chord && tk_valid_memory(chord) &&
           press_gesture(s, TK_PANEL, TK_SPLIT_CHANNEL, id, pitch, velocity, 0, -1, !chord->count,
                         chord);
}

void tk_release(TkState *s, uint8_t source, uint8_t channel, uint32_t id)
{
    uint8_t i = key_index(s, source, channel, id);
    if (i == s->key_count)
        return;
    if (source < TK_SEQUENCER && (s->pedal[source] & (1u << channel)))
        s->keys[i].down = false;
    else
        remove_key(s, i);
    rebuild(s, false);
}

void tk_pedal(TkState *s, uint8_t source, uint8_t channel, bool down)
{
    if (source >= TK_SEQUENCER || channel > 15)
        return;
    uint16_t bit = (uint16_t)(1u << channel);
    if (down) {
        s->pedal[source] |= bit;
        return;
    }
    s->pedal[source] &= (uint16_t)~bit;
    for (uint8_t i = s->key_count; i > 0; --i) {
        TkKey key = s->keys[i - 1];
        if (key.source == source && key.channel == channel && !key.down)
            remove_key(s, (uint8_t)(i - 1));
    }
    rebuild(s, false);
}

void tk_clear_source(TkState *s, uint8_t source, uint8_t channel)
{
    if (channel > 15)
        return;
    if (source < TK_SEQUENCER)
        s->pedal[source] &= (uint16_t)~(1u << channel);
    for (uint8_t i = s->key_count; i > 0; --i)
        if (s->keys[i - 1].source == source && s->keys[i - 1].channel == channel)
            remove_key(s, (uint8_t)(i - 1));
    rebuild(s, false);
}

void tk_panic(TkState *s)
{
    remove_seed(s);
    s->key_count = 0;
    s->build_reference.count = 0;
    memset(s->pedal, 0, sizeof s->pedal);
    s->cursor = 0;
    s->have_last = false;
    s->alternate = false;
    rebuild(s, false);
}

void tk_pattern_boundary(TkState *s)
{
    s->have_cycle = true;
    s->cycle = s->clock;
    if (s->params.reset == TK_RESET_PATTERN)
        s->cursor = 0;
}

static uint32_t random_draw(TkState *s)
{
    s->rng ^= s->rng << 13;
    s->rng ^= s->rng >> 17;
    s->rng ^= s->rng << 5;
    return s->rng;
}

static uint8_t arp_index(TkState *s)
{
    uint8_t n = s->candidate_count, count = duration_count(s);
    uint8_t i = s->cursor % count;
    s->cursor = (uint8_t)((i + 1u) % count);
    if (s->params.order == TK_ORDER_RANDOM) {
        random_draw(s);
        uint8_t prev = s->have_last ? find_pitch(s->candidates, n, s->last_pitch) : n;
        if (n > 1 && prev < n) {
            i = (uint8_t)(s->rng % (n - 1u));
            return i >= prev ? (uint8_t)(i + 1u) : i;
        }
        return (uint8_t)(s->rng % n);
    }
    return i < n ? i : (uint8_t)(count - i);
}

static bool plays(TkState *s, TkHit hit)
{
    return !hit.chance || hit.chance == 100 || random_draw(s) % 100u < hit.chance;
}

/* BLOOM adds a voice on each beat. Only carry a prefix that still belongs
 * to this chord, so a revoicing cannot leave a previously held note behind. */
static bool bloom_prefix(const TkState *s, const TkPitch *notes, unsigned n)
{
    if (!s->tied || !s->arp_voice.note.token || s->arp_voice.note.copies || n > s->voice_limit ||
        n <= s->arp_extras || s->arp_voice.note.pitch != notes[0].pitch)
        return false;
    for (unsigned i = 0; i < s->arp_extras; ++i)
        if (!s->arp_extra[i].note.token || s->arp_extra[i].note.pitch != notes[i + 1].pitch)
            return false;
    return true;
}

static void pattern_onset(TkState *s, bool skipped)
{
    uint8_t count = duration_count(s), step = s->cursor % count;
    s->cursor = (uint8_t)((step + 1u) % count);
    TkHit hit = tk_performance_hit(&s->performance, step);
    /* Decide ties one step ahead so even a short GATE reaches the next pulse.
     * A late poll must not resurrect a note across a missed rest. */
    bool sustain = hit.action == TK_HIT_TIE && s->tied && !skipped;
    /* The growing voicing belongs to each hit. Detaching BLOOM into an
     * editable USER pattern must preserve its held notes and timing. */
    bool bloom = tk_hit_add(hit.action);
    if (!sustain) {
        if (hit.action == TK_HIT_REST || hit.action == TK_HIT_TIE || !plays(s, hit)) {
            tk_retire_arp(s);
            return;
        }
        TkPitch notes[TK_NOTES];
        uint8_t n = tk_pattern_pitches(s, notes);
        int offset = (step / 16) * (s->params.octaves < 0 ? -12 : 12);
        uint8_t limit = s->params.voices;
        if (bloom) {
            uint8_t voices = (uint8_t)(hit.action - TK_HIT_ADD2 + 2);
            if (voices < limit)
                limit = voices;
            hit.action = TK_HIT_ALL;
        }
        n = tk_performance_pitches(notes, n, hit, offset);
        if (n > limit)
            n = limit;
        if (!bloom || skipped || !bloom_prefix(s, notes, n)) {
            tk_retire_arp(s);
            if (!n || !s->voice_limit)
                return;
            TkNoteEvent first = note_event(s, notes[0], TK_ARP);
            if ((!bloom || n > s->voice_limit) && packed_chord(s, notes, n, first.intervals)) {
                first.copies = (uint8_t)(n - 1u);
                n = 1;
            } else if (n > s->voice_limit)
                n = s->voice_limit;
            start_event(s, &s->arp_voice, first);
        }
        for (unsigned i = 1u + s->arp_extras; i < n; ++i)
            start(s, &s->arp_extra[s->arp_extras++], notes[i], TK_ARP);
        s->last_pitch = notes[0].pitch;
        s->have_last = true;
    }
    TkHit next = tk_performance_hit(&s->performance, s->cursor);
    s->tied = tk_hit_add(next.action) || (next.action == TK_HIT_TIE && plays(s, next));
}

bool tk_valid_tempo(uint16_t bpm)
{
    return bpm >= 30u * 120u && bpm <= 300u * 120u;
}

void tk_tick(TkState *s, uint32_t elapsed_us, uint16_t bpm)
{
    s->time_us += elapsed_us;
    if (tk_valid_tempo(bpm))
        s->bpm = bpm;
    /* 21.6M ticks per quarter; bpm is 120 times BPM. Carry fractional ticks. */
    if (elapsed_us) {
        uint32_t scale = (uint32_t)s->bpm * 3u;
        /* At up to 300 BPM, ordinary polls fit in a native 32-bit divide.
         * Long catch-up intervals still use the same exact tick arithmetic. */
        if (elapsed_us <= (UINT32_MAX - 999u) / (36000u * 3u)) {
            uint32_t advance = elapsed_us * scale + s->remainder;
            s->clock += advance / 1000u;
            s->remainder = advance % 1000u;
        } else {
            uint64_t advance = (uint64_t)elapsed_us * scale + s->remainder;
            s->clock += advance / 1000u;
            s->remainder = (uint32_t)(advance % 1000u);
        }
    }
    advance_seed(s, false, false);
    strum(s, false, 0);
    if (!s->playing || !s->bpm)
        return;
    if (!s->tied && (s->arp_voice.note.token || s->arp_extras) && s->clock >= s->arp_off)
        tk_retire_arp(s);
    if (s->clock < s->next)
        return;
    uint8_t num, den;
    if (!tk_rate_division(s->params.rate, &num, &den))
        return;
    uint64_t span = (uint64_t)TK_TICKS_PER_QUARTER * num;
    unsigned deviation =
        s->params.legacy_swing ? s->params.legacy_swing : 2u * (s->params.swing - 50u);
    unsigned weight = s->swung ? 100u - deviation : 100u + deviation;
    uint32_t divisor = den * 100u;
    uint64_t scaled = span * weight + s->interval_remainder;
    uint64_t duration = scaled / divisor;
    uint64_t due = s->next;
    uint64_t late = s->clock - due;
    bool skipped = late >= duration;
    if (skipped) {
        /* Two swings always add to two straight intervals. Skip elapsed
         * pairs in one step and retain their fractional ticks. */
        uint64_t pair = span * 200u;
        uint64_t pairs = (late * divisor + divisor - 1u - s->interval_remainder) / pair;
        uint64_t skipped = pairs * pair + s->interval_remainder;
        due += skipped / divisor;
        scaled = span * weight + skipped % divisor;
        duration = scaled / divisor;
        uint8_t count = duration_count(s);
        unsigned cursor = s->cursor + 2u * (unsigned)(pairs % count);
        if (s->clock - due >= duration) {
            due += duration;
            scaled = span * (200u - weight) + scaled % divisor;
            duration = scaled / divisor;
            s->swung = !s->swung;
            ++cursor;
        }
        s->cursor = (uint8_t)(cursor % count);
    }
    s->interval_remainder = (uint32_t)(scaled % divisor);
    s->swung = !s->swung;
    s->next = due + duration;
    uint64_t gate = duration * s->params.gate / 100u;
    s->arp_off = due + gate;
    if (s->clock >= s->arp_off) {
        /* Give a late onset a gate without moving the next grid deadline. */
        uint64_t off = s->clock + gate;
        s->arp_off = off < s->next ? off : s->next;
    }
    if (s->performance.pattern) {
        pattern_onset(s, skipped);
        return;
    }
    tk_retire_arp(s);
    TkPitch pitch = s->candidates[arp_index(s)];
    start(s, &s->arp_voice, pitch, TK_ARP);
    s->last_pitch = pitch.pitch;
    s->have_last = true;
}
