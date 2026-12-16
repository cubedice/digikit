#include "track-snapshot.h"
#include "track-memory.h"

enum { LEGACY_HEADER = 12, HEADER = TK_PATTERN_HEADER, STEP_BYTES = 64 };
enum { TRACK_MASK = 12, SEED_COUNT = 14 };
enum {
    PROGRESSION_VERSION = 5,
    PROGRESSION_HEADER = 2,
    NET_VERSION = 6,
    NET_BYTES = 3,
    PERFORMANCE_VERSION = 7,
    SPLIT_VERSION = 8
};
/* Twelve lock words, one for each control a step can lock. OCT has the word that was
 * kept for VCES and never used. */
enum { LOCK_WORDS = 12, VALUES = 4, NOTE_COUNT = VALUES + 2 * LOCK_WORDS, NOTES = NOTE_COUNT + 1 };
_Static_assert((int)TK_CTL_VOICES == LOCK_WORDS, "pattern lock words");
_Static_assert(NOTES + 2 * TK_NOTES <= STEP_BYTES, "pattern lock record");

static unsigned read16(const uint8_t *p)
{
    return (unsigned)p[0] << 8 | p[1];
}

static void write16(uint8_t *p, unsigned value)
{
    p[0] = (uint8_t)(value >> 8);
    p[1] = (uint8_t)value;
}

static uint32_t checksum(const uint8_t *p, size_t n)
{
    const uint32_t prime = 16777619u;
    uint32_t hash = 2166136261u;
    /* The fixed-width lock rows contain long zero runs. Four zero bytes
     * multiply the FNV-1a state by the fourth power of the prime. */
    for (; n >= 4; n -= 4, p += 4) {
        uint32_t a = p[0], b = p[1], c = p[2], d = p[3];
        if (a | b | c | d) {
            hash = (hash ^ a) * prime;
            hash = (hash ^ b) * prime;
            hash = (hash ^ c) * prime;
            hash = (hash ^ d) * prime;
        } else {
            hash *= prime * prime * prime * prime;
        }
    }
    while (n--)
        hash = (hash ^ *p++) * prime;
    return hash;
}

static bool saved_track(const TkTrackConfig *config)
{
    if (config->override || config->user.count || config->helpers || config->canopy_mix ||
        config->params.legacy_swing || config->selector_octave != -1 ||
        config->selector_channel != -1 || config->build.type || config->build.key ||
        config->build.extension || config->build.inversion || tk_config_has_memories(config))
        return true;
    TkParams defaults = tk_defaults();
    for (enum TkControl control = TK_CTL_ARP; control < TK_CONTROL_COUNT; ++control) {
        int actual, initial;
        tk_get_control(&config->params, control, &actual);
        tk_get_control(&defaults, control, &initial);
        if (actual != initial)
            return true;
    }
    return false;
}

static uint16_t saved_tracks(const TkPattern *p)
{
    uint16_t mask = 0;
    for (uint8_t track = 0; track < TK_TRACKS; ++track)
        if (saved_track(&p->tracks[track]))
            mask |= (uint16_t)(1u << track);
    return mask;
}

/* A track with only a split or a follower need not carry a whole TKEY. */
static uint16_t performance_tracks(const TkPattern *p)
{
    uint16_t mask = 0;
    for (unsigned i = 0; i < TK_TRACKS; ++i)
        if (tk_performance_used(&p->tracks[i].performance))
            mask |= (uint16_t)(1u << i);
    return mask;
}

static bool belongs(uint16_t index, uint8_t track)
{
    return index > track * TK_STEPS && index <= (track + 1u) * TK_STEPS;
}

bool tk_pattern_step_attachment(const TkPattern *p, uint8_t track, uint8_t step,
                                TkStepAttachment *out)
{
    memset(out, 0, sizeof *out);
    if (!p || track >= TK_TRACKS || step >= TK_STEPS)
        return false;
    uint16_t index = (uint16_t)(track * TK_STEPS + step + 1u);
    for (unsigned i = 0; i < TK_LOCKED_STEPS; ++i)
        if (p->steps[i].index == index) {
            out->locks = p->steps[i].locks;
            break;
        }
    const TkSeed *seed = tk_pattern_seed(p, track, step);
    if (seed)
        out->seed = *seed;
    return out->locks.mask || out->seed.count;
}

static bool selected(uint16_t index, uint8_t track, const uint32_t positions[4])
{
    unsigned step = index - (unsigned)track * TK_STEPS - 1u;
    return step < TK_STEPS && (positions[step / 32u] & (1u << (step % 32u)));
}

/* The caller supplies validated stock positions. Index once instead of
 * scanning every attachment for each of up to 128 rows with IRQs masked.
 * Repeated positions are rejected by the paste preflight. */
void tk_pattern_snapshot(const TkPattern *p, uint8_t track, const int32_t *steps, uint8_t count,
                         TkStepSnapshot *out)
{
    uint8_t rows[TK_STEPS] = {0};
    for (unsigned i = 0; i < count; ++i) {
        rows[steps[i]] = (uint8_t)(i + 1u);
        out->locks[i].mask = 0;
        out->seed_slot[i] = 0;
    }
    if (!p)
        return;
    for (unsigned i = 0; i < TK_LOCKED_STEPS; ++i) {
        unsigned step = p->steps[i].index - (unsigned)track * TK_STEPS - 1u;
        if (step < TK_STEPS && rows[step])
            out->locks[rows[step] - 1u] = p->steps[i].locks;
    }
    for (unsigned i = 0; i < TK_RECORDED_STEPS; ++i) {
        unsigned step = p->seeds[i].index - (unsigned)track * TK_STEPS - 1u;
        if (step < TK_STEPS && rows[step]) {
            out->seed_slot[rows[step] - 1u] = (uint8_t)(i + 1u);
            out->seeds[i] = p->seeds[i].seed;
        }
    }
}

/* Live recording passes one or two dense rows across the service seam.
 * Clipboard rows stay compact through the same preflight and commit. */
typedef struct {
    const TkStepLocks *locks;
    const TkSeed *seed;
} AttachmentRow;

static AttachmentRow attachment_row(const TkStepAttachment *dense, const TkStepSnapshot *snapshot,
                                    unsigned i)
{
    if (dense)
        return (AttachmentRow){&dense[i].locks, &dense[i].seed};
    uint8_t slot = snapshot->seed_slot[i];
    return (AttachmentRow){&snapshot->locks[i], slot ? &snapshot->seeds[slot - 1u] : NULL};
}

static enum TkAttachmentResult attach_batch(TkPattern *p, uint8_t track, const int32_t *steps,
                                            uint8_t count, const TkStepAttachment *dense,
                                            const TkStepSnapshot *snapshot, bool commit,
                                            bool *changed)
{
    bool attachments = dense || snapshot;
    if (track >= TK_TRACKS || !steps || !count || count > TK_STEPS)
        return TK_ATTACH_INVALID;
    uint32_t positions[4] = {0};
    unsigned needed_locks = 0, needed_seeds = 0;
    for (uint8_t i = 0; i < count; ++i) {
        if (steps[i] < 0 || steps[i] >= TK_STEPS)
            return TK_ATTACH_INVALID;
        unsigned step = (unsigned)steps[i];
        uint32_t bit = 1u << (step % 32u);
        if (attachments && (positions[step / 32u] & bit))
            return TK_ATTACH_INVALID;
        positions[step / 32u] |= bit;
        if (attachments) {
            AttachmentRow row = attachment_row(dense, snapshot, i);
            needed_locks += row.locks->mask != 0;
            needed_seeds += row.seed && row.seed->count;
        }
    }
    *changed = false;
    if (!p)
        return needed_locks || needed_seeds ? TK_ATTACH_FULL : TK_ATTACH_OK;
    unsigned available_locks = 0, available_seeds = 0;
    for (unsigned i = 0; i < TK_LOCKED_STEPS; ++i) {
        uint16_t index = p->steps[i].index;
        bool replace = selected(index, track, positions);
        available_locks += !index || replace;
        *changed |= replace;
    }
    for (unsigned i = 0; i < TK_RECORDED_STEPS; ++i) {
        uint16_t index = p->seeds[i].index;
        bool replace = selected(index, track, positions);
        available_seeds += !index || replace;
        *changed |= replace;
    }
    if (available_locks < needed_locks || available_seeds < needed_seeds)
        return TK_ATTACH_FULL;
    *changed |= needed_locks || needed_seeds;
    if (!commit || !*changed)
        return TK_ATTACH_OK;

    for (unsigned i = 0; i < TK_LOCKED_STEPS; ++i)
        if (selected(p->steps[i].index, track, positions))
            p->steps[i].index = 0;
    for (unsigned i = 0; i < TK_RECORDED_STEPS; ++i)
        if (selected(p->seeds[i].index, track, positions))
            p->seeds[i].index = 0;
    for (unsigned i = 0, lock = 0, seed = 0; attachments && i < count; ++i) {
        uint16_t index = (uint16_t)(track * TK_STEPS + steps[i] + 1u);
        AttachmentRow row = attachment_row(dense, snapshot, i);
        if (row.locks->mask) {
            while (p->steps[lock].index)
                ++lock;
            p->steps[lock++] = (TkPatternStep){.index = index, .locks = *row.locks};
        }
        if (row.seed && row.seed->count) {
            while (p->seeds[seed].index)
                ++seed;
            p->seeds[seed++] = (TkPatternSeed){.index = index, .seed = *row.seed};
        }
    }
    return TK_ATTACH_OK;
}

enum TkAttachmentResult tk_pattern_attach_batch(TkPattern *p, uint8_t track, const int32_t *steps,
                                                uint8_t count, const TkStepAttachment *attachments,
                                                bool commit, bool *changed)
{
    return attach_batch(p, track, steps, count, attachments, NULL, commit, changed);
}

enum TkAttachmentResult tk_pattern_attach_snapshot(TkPattern *p, uint8_t track,
                                                   const int32_t *steps, uint8_t count,
                                                   const TkStepSnapshot *snapshot, bool commit,
                                                   bool *changed)
{
    return attach_batch(p, track, steps, count, NULL, snapshot, commit, changed);
}

bool tk_pattern_set_attachment(TkPattern *p, uint8_t track, uint8_t step,
                               const TkStepAttachment *attachment)
{
    int32_t address = step;
    bool changed;
    return tk_pattern_attach_batch(p, track, &address, 1, attachment, true, &changed) ==
           TK_ATTACH_OK;
}

bool tk_pattern_has_track(const TkPattern *p, uint8_t track)
{
    if (!p || track >= TK_TRACKS)
        return false;
    if (saved_track(&p->tracks[track]) || tk_performance_used(&p->tracks[track].performance))
        return true;
    for (unsigned i = 0; i < TK_LOCKED_STEPS; ++i)
        if (belongs(p->steps[i].index, track))
            return true;
    for (unsigned i = 0; i < TK_RECORDED_STEPS; ++i)
        if (belongs(p->seeds[i].index, track))
            return true;
    return false;
}

bool tk_pattern_can_copy_track(const TkPattern *dst, uint8_t to, const TkPattern *src, uint8_t from)
{
    if (to >= TK_TRACKS || from >= TK_TRACKS)
        return false;
    if (!dst || (dst == src && to == from))
        return true;
    unsigned steps = 0, seeds = 0, free_steps = 0, free_seeds = 0;
    for (unsigned i = 0; i < TK_LOCKED_STEPS; ++i) {
        steps += src && belongs(src->steps[i].index, from);
        free_steps += !dst->steps[i].index || belongs(dst->steps[i].index, to);
    }
    for (unsigned i = 0; i < TK_RECORDED_STEPS; ++i) {
        seeds += src && belongs(src->seeds[i].index, from);
        free_seeds += !dst->seeds[i].index || belongs(dst->seeds[i].index, to);
    }
    return steps <= free_steps && seeds <= free_seeds;
}

bool tk_pattern_copy_track(TkPattern *dst, uint8_t to, const TkPattern *src, uint8_t from)
{
    if (!dst || !tk_pattern_can_copy_track(dst, to, src, from))
        return false;
    if (dst == src && to == from)
        return true;
    dst->tracks[to] = src ? src->tracks[from] : tk_track_defaults();
    for (unsigned i = 0; i < TK_LOCKED_STEPS; ++i)
        if (belongs(dst->steps[i].index, to))
            dst->steps[i].index = 0;
    for (unsigned i = 0; i < TK_RECORDED_STEPS; ++i)
        if (belongs(dst->seeds[i].index, to))
            dst->seeds[i].index = 0;
    if (!src)
        return true;
    int offset = ((int)to - from) * TK_STEPS;
    for (unsigned i = 0, out = 0; i < TK_LOCKED_STEPS; ++i) {
        if (!belongs(src->steps[i].index, from))
            continue;
        while (dst->steps[out].index)
            ++out;
        dst->steps[out] = src->steps[i];
        dst->steps[out++].index = (uint16_t)(src->steps[i].index + offset);
    }
    for (unsigned i = 0, out = 0; i < TK_RECORDED_STEPS; ++i) {
        if (!belongs(src->seeds[i].index, from))
            continue;
        while (dst->seeds[out].index)
            ++out;
        dst->seeds[out] = src->seeds[i];
        dst->seeds[out++].index = (uint16_t)(src->seeds[i].index + offset);
    }
    return true;
}

const TkPatternChord *tk_pattern_chord_at(const TkPattern *p, uint8_t step)
{
    if (!p || step >= TK_STEPS || p->chord_count > TK_PATTERN_CHORDS)
        return NULL;
    for (uint8_t i = p->chord_count; i > 0; --i)
        if (p->chords[i - 1u].step <= step)
            return &p->chords[i - 1u];
    return NULL;
}

const TkPatternChord *tk_pattern_chord_exact(const TkPattern *p, uint8_t step)
{
    const TkPatternChord *chord = tk_pattern_chord_at(p, step);
    return chord && chord->step == step ? chord : NULL;
}

static bool valid_chord(const TkPatternChord *chord)
{
    const TkChordMemory *voicing = &chord->voicing;
    return chord->step < TK_STEPS && chord->root < 12u && voicing->count &&
           tk_valid_memory(voicing);
}

bool tk_pattern_set_chord(TkPattern *p, uint8_t step, uint8_t root, const TkChordMemory *voicing)
{
    if (!p || step >= TK_STEPS || p->chord_count > TK_PATTERN_CHORDS)
        return false;
    uint8_t i = 0;
    while (i < p->chord_count && p->chords[i].step < step)
        ++i;
    bool found = i < p->chord_count && p->chords[i].step == step;
    if (!voicing) {
        if (found) {
            --p->chord_count;
            for (; i < p->chord_count; ++i)
                p->chords[i] = p->chords[i + 1u];
            p->chords[i] = (TkPatternChord){0};
        }
        return true;
    }
    TkPatternChord chord = {.step = step, .root = root, .voicing = *voicing};
    if (!valid_chord(&chord) || (!found && p->chord_count == TK_PATTERN_CHORDS))
        return false;
    for (uint8_t j = chord.voicing.count; j < TK_BUILD_NOTES; ++j)
        chord.voicing.intervals[j] = 0;
    if (!found)
        for (uint8_t j = p->chord_count; j > i; --j)
            p->chords[j] = p->chords[j - 1u];
    p->chords[i] = chord;
    if (!found)
        ++p->chord_count;
    return true;
}

static size_t varint_size(uint64_t value)
{
    size_t n = 1;
    for (; value >= 128; value >>= 7)
        ++n;
    return n;
}

static uint8_t *write_varint(uint8_t *out, uint64_t value)
{
    while (value >= 128) {
        *out++ = (uint8_t)(value | 0x80);
        value >>= 7;
    }
    *out++ = (uint8_t)value;
    return out;
}

static bool read_varint(const uint8_t **in, const uint8_t *end, uint64_t *value)
{
    *value = 0;
    for (unsigned shift = 0; shift < 64 && *in < end; shift += 7) {
        unsigned b = *(*in)++;
        if (shift == 63 && b > 1)
            return false;
        *value |= (uint64_t)(b & 127) << shift;
        if (!(b & 128))
            return !shift || b != 0;
    }
    return false;
}

/* A high count bit distinguishes a timeline on one root from regular notes. */
enum { SEED_LINKED = 0x40, SEED_REVOICE = 0x80 };

static size_t seed_bytes(const TkSeed *seed)
{
    if (seed->count > TK_NOTES || seed->change_count > TK_MAX_VOICING_CHANGES)
        return 0;
    size_t n = seed->previous_step || seed->next_step ? 5 : 3;
    for (uint8_t i = 0; i < seed->count; ++i)
        n += 2 + varint_size(seed->notes[i].delay_us) + varint_size(seed->notes[i].gate_ticks);
    for (uint8_t i = 0; i < seed->change_count; ++i) {
        TkVoicingChange change = seed->revoice.changes[i];
        n += varint_size(change.ticks) + varint_size(change.voicing);
    }
    return n;
}

static uint8_t *encode_seed(const TkPatternSeed *entry, uint8_t *out)
{
    write16(out, entry->index);
    out[2] = entry->seed.change_count ? (uint8_t)(SEED_REVOICE | entry->seed.change_count)
                                      : entry->seed.count;
    if (entry->seed.previous_step || entry->seed.next_step)
        out[2] |= SEED_LINKED;
    out += 3;
    if (entry->seed.previous_step || entry->seed.next_step) {
        *out++ = entry->seed.previous_step;
        *out++ = entry->seed.next_step;
    }
    for (uint8_t i = 0; i < entry->seed.count; ++i) {
        const TkSeedNote *note = &entry->seed.notes[i];
        *out++ = note->pitch;
        *out++ = note->velocity;
        out = write_varint(out, note->delay_us);
        out = write_varint(out, note->gate_ticks);
    }
    for (uint8_t i = 0; i < entry->seed.change_count; ++i) {
        TkVoicingChange change = entry->seed.revoice.changes[i];
        out = write_varint(out, change.ticks);
        out = write_varint(out, change.voicing);
    }
    return out;
}

static const uint8_t *decode_seed(TkPatternSeed *entry, const uint8_t *in, const uint8_t *end)
{
    if (end - in < 3)
        return NULL;
    bool revoice = (in[2] & SEED_REVOICE) != 0;
    bool linked = (in[2] & SEED_LINKED) != 0;
    uint8_t count = in[2] & (SEED_LINKED - 1u);
    if (!count || count > (revoice ? TK_MAX_VOICING_CHANGES : TK_NOTES))
        return NULL;
    *entry = (TkPatternSeed){
        .index = (uint16_t)read16(in),
        .seed = {.count = revoice ? 1 : count, .change_count = revoice ? count : 0}};
    in += 3;
    if (linked) {
        if (end - in < 2)
            return NULL;
        entry->seed.previous_step = *in++;
        entry->seed.next_step = *in++;
        if (!entry->seed.previous_step && !entry->seed.next_step)
            return NULL;
    }
    for (uint8_t i = 0; i < entry->seed.count; ++i) {
        if (end - in < 2)
            return NULL;
        TkSeedNote *note = &entry->seed.notes[i];
        note->pitch = *in++;
        note->velocity = *in++;
        uint64_t delay;
        if (!read_varint(&in, end, &delay) || delay > UINT32_MAX ||
            !read_varint(&in, end, &note->gate_ticks))
            return NULL;
        note->delay_us = (uint32_t)delay;
    }
    for (uint8_t i = 0; i < entry->seed.change_count; ++i) {
        uint64_t ticks, voicing;
        if (!read_varint(&in, end, &ticks) || ticks > UINT32_MAX ||
            !read_varint(&in, end, &voicing) || voicing > UINT32_MAX)
            return NULL;
        entry->seed.revoice.changes[i] = (TkVoicingChange){(uint32_t)ticks, (uint32_t)voicing};
    }
    return in;
}

static unsigned pattern_track_bytes(const TkPattern *pattern)
{
    bool uses_build = false;
    for (unsigned track = 0; track < TK_TRACKS; ++track) {
        const TkTrackConfig *config = &pattern->tracks[track];
        if (tk_config_has_memories(config))
            return TK_CONFIG_BYTES;
        const TkBuild *build = &config->build;
        uses_build |= config->params.chord == TK_CHORD_BUILD || build->type || build->extension ||
                      build->key || build->inversion;
    }
    if (uses_build)
        return TK_CONFIG_V3_BYTES;
    for (unsigned i = 0; i < TK_LOCKED_STEPS; ++i) {
        const TkPatternStep *step = &pattern->steps[i];
        if (step->index && (step->locks.mask & (1u << TK_CTL_CHORD)) &&
            step->locks.values[TK_CTL_CHORD] == TK_CHORD_BUILD)
            return TK_CONFIG_V3_BYTES;
    }
    return TK_CONFIG_V2_BYTES;
}

/* Keep emitting the old record for patterns using the defaults. */
static bool has_net_settings(const TkPattern *pattern)
{
    return pattern->net.source || pattern->net.path || pattern->net.grid != 4;
}

static bool pattern_uses_progression(const TkPattern *pattern)
{
    if (pattern->chord_count || has_net_settings(pattern))
        return true;
    for (unsigned track = 0; track < TK_TRACKS; ++track)
        if (tk_chord_follows(pattern->tracks[track].params.chord))
            return true;
    for (unsigned i = 0; i < TK_LOCKED_STEPS; ++i) {
        const TkPatternStep *step = &pattern->steps[i];
        if (step->index && (step->locks.mask & (1u << TK_CTL_CHORD)) &&
            tk_chord_follows((uint8_t)step->locks.values[TK_CTL_CHORD]))
            return true;
    }
    return false;
}

size_t tk_pattern_encoded_size(const TkPattern *pattern)
{
    uint16_t performance = performance_tracks(pattern);
    bool split = tk_split_used(&pattern->split);
    size_t n = HEADER + (split ? TK_SPLIT_BYTES : 0);
    if (split || performance || has_net_settings(pattern))
        n += NET_BYTES;
    if (split || performance || pattern_uses_progression(pattern))
        n += PROGRESSION_HEADER + pattern->chord_count * TK_PATTERN_CHORD_BYTES;
    if (split || performance) {
        n += 2;
        for (unsigned i = 0; i < TK_TRACKS; ++i)
            if (performance & (1u << i))
                n += tk_performance_size(&pattern->tracks[i].performance);
    }
    unsigned track_bytes = pattern_track_bytes(pattern);
    uint16_t mask = saved_tracks(pattern);
    for (; mask; mask &= (uint16_t)(mask - 1))
        n += track_bytes;
    for (unsigned i = 0; i < TK_LOCKED_STEPS; ++i)
        if (pattern->steps[i].index)
            n += STEP_BYTES;
    for (unsigned i = 0; i < TK_RECORDED_STEPS; ++i)
        if (pattern->seeds[i].index)
            n += seed_bytes(&pattern->seeds[i].seed);
    return n;
}

static bool seen_step(uint8_t *bitmap, unsigned index)
{
    if (!index || index > TK_TRACKS * TK_STEPS)
        return true;
    --index;
    uint8_t *word = &bitmap[index / 8];
    uint8_t bit = (uint8_t)(1u << (index % 8));
    if (*word & bit)
        return true;
    *word |= bit;
    return false;
}

static bool encode_step(const TkTrackConfig *base, const TkPatternStep *step, uint8_t *bytes)
{
    TkParams ignored;
    TkRecipe other;
    const TkStepLocks *l = &step->locks;
    if (!l->mask || !tk_resolve_step(base, l, &ignored, &other))
        return false;
    memset(bytes, 0, STEP_BYTES);
    write16(bytes, step->index);
    write16(bytes + 2, l->mask);
    for (enum TkControl id = TK_CTL_ARP; id < TK_CTL_VOICES; ++id) {
        if (l->mask & (1u << id)) {
            int v = l->values[id] + (id == TK_CTL_OCTAVES ? 3 : 0);
            write16(bytes + VALUES + 2 * id, (unsigned)v);
        }
    }
    bytes[NOTE_COUNT] = other.count;
    for (uint8_t i = 0; i < other.count; ++i) {
        bytes[NOTES + 2 * i] = (uint8_t)(other.notes[i].interval + 127);
        bytes[NOTES + 2 * i + 1] = other.notes[i].velocity;
    }
    return true;
}

/* The root's byte is a MIDI pitch, of which only the note counts: records from before the
 * root lost its octave hold any. Those builds read a chord only if every note of its voicing
 * is a MIDI pitch from that byte, so it is written in an octave where they are: that of
 * middle C, or the nearest one. */
static uint8_t root_byte(const TkPatternChord *chord)
{
    const TkChordMemory *voicing = &chord->voicing;
    int root = 60 + chord->root;
    if (!voicing->count)
        return (uint8_t)root;
    while (root >= 12 && root + voicing->intervals[voicing->count - 1u] > 127)
        root -= 12;
    while (root + 12 <= 127 && root + voicing->intervals[0] < 0)
        root += 12;
    return (uint8_t)root;
}

static void encode_chord(const TkPatternChord *chord, uint8_t *bytes)
{
    memset(bytes, 0, TK_PATTERN_CHORD_BYTES);
    bytes[0] = chord->step;
    bytes[1] = root_byte(chord);
    bytes[2] = chord->voicing.count;
    for (uint8_t i = 0; i < chord->voicing.count; ++i)
        bytes[3 + i] = (uint8_t)(chord->voicing.intervals[i] + 127);
}

/* V8 inserts a single pattern-wide Split after the Net settings. The V7
 * performance mask follows and can now be empty. Each row takes three bytes
 * for mode/track, transpose/octave (both biased by three), and velocity. */
static void encode_split(const TkSplitConfig *s, uint8_t *bytes)
{
    *bytes++ = (uint8_t)(s->enabled | s->link << 1 | s->record << 2);
    *bytes++ = s->point;
    for (unsigned i = 0; i < 2; ++i) {
        const TkSplitRow *r = &s->row[i];
        *bytes++ = (uint8_t)(r->mode << 4 | r->track);
        *bytes++ = (uint8_t)((s->transpose[i] + 3) << 4 | (r->octave + 3));
        *bytes++ = r->velocity;
    }
}

static bool decode_split(TkSplitConfig *s, const uint8_t *bytes)
{
    uint8_t flags = *bytes++;
    s->enabled = flags & 1;
    s->link = (flags >> 1) & 1;
    s->record = flags >> 2; /* Reserved high bits fail validation. */
    s->point = *bytes++;
    for (unsigned i = 0; i < 2; ++i) {
        TkSplitRow *r = &s->row[i];
        uint8_t route = *bytes++, pitch = *bytes++;
        r->track = route & 15;
        r->mode = route >> 4;
        r->octave = (int8_t)((pitch & 15) - 3);
        s->transpose[i] = (int8_t)((pitch >> 4) - 3);
        r->velocity = *bytes++;
    }
    return tk_split_valid(s) && tk_split_used(s);
}

size_t tk_pattern_encode_into(const TkPattern *pattern, uint8_t *data, size_t capacity)
{
    if (!data || capacity < HEADER)
        return 0;
    /* An incomplete write carries no magic and cannot be read as a pattern. */
    memset(data, 0, HEADER);
    uint8_t *next = data + HEADER;
    const uint8_t *end = data + capacity;
    unsigned track_bytes = pattern_track_bytes(pattern);
    uint8_t track_version = track_bytes == TK_CONFIG_BYTES      ? 4
                            : track_bytes == TK_CONFIG_V3_BYTES ? 3
                                                                : 2;
    uint8_t chords = pattern->chord_count;
    uint16_t performance = performance_tracks(pattern);
    TkSplitConfig split = pattern->split;
    bool use_split = tk_split_used(&split);
    bool net = use_split || performance || has_net_settings(pattern);
    bool progression = net || chords || pattern_uses_progression(pattern);
    if (progression) {
        if (chords > TK_PATTERN_CHORDS || end - next < PROGRESSION_HEADER)
            return 0;
        /* Keep the existing compact per-track widths. The record checksum
         * covers this version and count along with the progression itself. */
        *next++ = track_version;
        *next++ = chords;
        if (net) {
            if (end - next < NET_BYTES || !tk_net_config_valid(pattern->net))
                return 0;
            *next++ = pattern->net.source;
            *next++ = pattern->net.path;
            *next++ = pattern->net.grid;
        }
    }
    if (use_split) {
        if (end - next < TK_SPLIT_BYTES || !tk_split_valid(&split))
            return 0;
        encode_split(&split, next);
        next += TK_SPLIT_BYTES;
    }
    if (use_split || performance) {
        if (end - next < 2)
            return 0;
        write16(next, performance);
        next += 2;
        for (unsigned track = 0; track < TK_TRACKS; ++track) {
            if (!(performance & (1u << track)))
                continue;
            TkPerformance row = pattern->tracks[track].performance;
            size_t n = tk_performance_encode(&row, next, (size_t)(end - next));
            if (!n || (row.source && !tk_follow_valid(pattern->tracks, track, row.source)))
                return 0;
            next += n;
        }
    }
    uint16_t mask = saved_tracks(pattern);
    for (uint8_t track = 0; track < TK_TRACKS; ++track) {
        if (!(mask & (1u << track)))
            continue;
        if ((size_t)(end - next) < track_bytes ||
            !tk_config_encode(&pattern->tracks[track], next, track_bytes) ||
            (pattern->tracks[track].helpers & (1u << track)))
            return 0;
        next += track_bytes;
    }
    uint8_t seen[(TK_TRACKS * TK_STEPS) / 8] = {0};
    unsigned count = 0;
    const TkTrackConfig base = {.params = tk_defaults()};
    for (unsigned i = 0; i < TK_LOCKED_STEPS; ++i) {
        const TkPatternStep *step = &pattern->steps[i];
        if (!step->index)
            continue;
        if ((size_t)(end - next) < STEP_BYTES || seen_step(seen, step->index) ||
            !encode_step(&base, step, next))
            return 0;
        next += STEP_BYTES;
        ++count;
    }
    memset(seen, 0, sizeof seen);
    unsigned seeds = 0;
    for (unsigned i = 0; i < TK_RECORDED_STEPS; ++i) {
        if (!pattern->seeds[i].index)
            continue;
        /* The working-copy writer can be preempted by an edit. Size and write
         * the same seed snapshot, then let the caller check its generation. */
        TkPatternSeed entry = pattern->seeds[i];
        if (seen_step(seen, entry.index) || entry.seed.length_ticks ||
            !tk_seed_valid(&entry.seed) || (size_t)(end - next) < seed_bytes(&entry.seed))
            return 0;
        next = encode_seed(&entry, next);
        ++seeds;
    }
    int previous = -1;
    for (uint8_t i = 0; i < chords; ++i) {
        const TkPatternChord chord = pattern->chords[i];
        if (end - next < TK_PATTERN_CHORD_BYTES || !valid_chord(&chord) || chord.step <= previous)
            return 0;
        encode_chord(&chord, next);
        next += TK_PATTERN_CHORD_BYTES;
        previous = chord.step;
    }
    data[4] = use_split     ? SPLIT_VERSION
              : performance ? PERFORMANCE_VERSION
              : net         ? NET_VERSION
              : progression ? PROGRESSION_VERSION
                            : track_version;
    write16(data + 6, count);
    write16(data + SEED_COUNT, seeds);
    write16(data + TRACK_MASK, mask);
    size_t size = (size_t)(next - data);
    uint32_t hash = checksum(data + LEGACY_HEADER, size - LEGACY_HEADER);
    write16(data + 8, hash >> 16);
    write16(data + 10, hash);
    memcpy(data, "TKPT", 4);
    return size;
}

bool tk_pattern_encode(const TkPattern *pattern, uint8_t *data, size_t size)
{
    return data && size == tk_pattern_encoded_size(pattern) &&
           tk_pattern_encode_into(pattern, data, size) == size;
}

static int lock_value(const uint8_t *bytes, enum TkControl id)
{
    return (int)read16(bytes + VALUES + 2 * id) - (id == TK_CTL_OCTAVES ? 3 : 0);
}

static bool valid_step(const uint8_t *bytes)
{
    unsigned mask = read16(bytes + 2);
    if (!mask || (mask & ~(TK_RECIPE_OVERRIDE | ((1u << TK_CTL_VOICES) - 1u))))
        return false;
    TkStepLocks locks = {0};
    for (enum TkControl id = TK_CTL_ARP; id < TK_CTL_VOICES; ++id) {
        if (mask & (1u << id)) {
            if (!tk_set_lock(&locks, id, lock_value(bytes, id)))
                return false;
        } else if (read16(bytes + VALUES + 2 * id)) {
            return false;
        }
    }
    uint8_t count = bytes[NOTE_COUNT];
    if (count > TK_NOTES || (count && !(mask & TK_RECIPE_OVERRIDE)))
        return false;
    for (uint8_t i = 0; i < TK_NOTES; ++i) {
        uint8_t offset = bytes[NOTES + i * 2], velocity = bytes[NOTES + i * 2 + 1];
        if (i < count) {
            if (offset == UINT8_MAX || velocity > 127)
                return false;
        } else if (offset || velocity) {
            return false;
        }
    }
    for (unsigned i = NOTES + 2 * TK_NOTES; i < STEP_BYTES; ++i)
        if (bytes[i])
            return false;
    return true;
}

/* The first pass has verified every field. The destination is already zeroed. */
static void read_step(TkPatternStep *step, const uint8_t *bytes)
{
    unsigned mask = read16(bytes + 2);
    step->index = (uint16_t)read16(bytes);
    step->locks.mask = (uint16_t)mask;
    for (enum TkControl id = TK_CTL_ARP; id < TK_CTL_VOICES; ++id)
        if (mask & (1u << id))
            step->locks.values[id] = (int16_t)lock_value(bytes, id);
    uint8_t count = bytes[NOTE_COUNT];
    step->locks.user.count = count;
    for (uint8_t i = 0; i < count; ++i)
        step->locks.user.notes[i] =
            (TkRecipeNote){(int8_t)(bytes[NOTES + 2 * i] - 127), bytes[NOTES + 2 * i + 1]};
}

static bool decode_chord(TkPatternChord *chord, const uint8_t *bytes)
{
    uint8_t count = bytes[2];
    if (!count || count > TK_BUILD_NOTES || bytes[1] > 127)
        return false;
    *chord = (TkPatternChord){
        .step = bytes[0], .root = (uint8_t)(bytes[1] % 12u), .voicing.count = count};
    for (uint8_t i = 0; i < TK_BUILD_NOTES; ++i) {
        uint8_t interval = bytes[3 + i];
        if (i < count) {
            if (interval == UINT8_MAX)
                return false;
            chord->voicing.intervals[i] = (int8_t)(interval - 127);
        } else if (interval) {
            return false;
        }
    }
    return valid_chord(chord);
}

bool tk_pattern_decode(TkPattern *pattern, const uint8_t *data, size_t size)
{
    if (!data || size < LEGACY_HEADER || !tk_bytes_equal(data, "TKPT", 4) || data[5])
        return false;
    uint8_t version = data[4];
    bool legacy = version == 1;
    bool progression = version >= PROGRESSION_VERSION;
    unsigned header = legacy ? LEGACY_HEADER : HEADER + (progression ? PROGRESSION_HEADER : 0);
    TkNetConfig net = {.grid = 4};
    if (version >= NET_VERSION) {
        if (size < header + NET_BYTES)
            return false;
        net = (TkNetConfig){data[header], data[header + 1], data[header + 2]};
        if (!tk_net_config_valid(net))
            return false;
        header += NET_BYTES;
    }
    TkSplitConfig split = {0};
    if (version == SPLIT_VERSION) {
        if (size < header + TK_SPLIT_BYTES || !decode_split(&split, data + header))
            return false;
        header += TK_SPLIT_BYTES;
    }
    if (size < header || !version || version > SPLIT_VERSION)
        return false;
    unsigned count = read16(data + 6);
    unsigned seeds = legacy ? 0 : read16(data + SEED_COUNT);
    uint8_t track_version = progression ? data[HEADER] : version;
    unsigned chords = progression ? data[HEADER + 1] : 0;
    if ((progression && (track_version < 2 || track_version > 4)) || chords > TK_PATTERN_CHORDS)
        return false;
    unsigned track_bytes = legacy               ? TK_CONFIG_V1_BYTES
                           : track_version == 2 ? TK_CONFIG_V2_BYTES
                           : track_version == 3 ? TK_CONFIG_V3_BYTES
                                                : TK_CONFIG_BYTES;
    unsigned mask = legacy ? UINT16_MAX : read16(data + TRACK_MASK);
    size_t expected = header + count * STEP_BYTES + chords * TK_PATTERN_CHORD_BYTES;
    for (unsigned bits = mask; bits; bits &= bits - 1)
        expected += track_bytes;
    if (count > TK_LOCKED_STEPS || seeds > TK_RECORDED_STEPS || size < expected ||
        checksum(data + LEGACY_HEADER, size - LEGACY_HEADER) !=
            (read16(data + 8) << 16 | read16(data + 10)))
        return false;
    const uint8_t *next = data + header;
    const uint8_t *first_performance = NULL;
    unsigned performance = 0;
    if (version >= PERFORMANCE_VERSION) {
        if (size - expected < 2)
            return false;
        performance = read16(next);
        if (!performance && version == PERFORMANCE_VERSION)
            return false;
        next += 2;
        first_performance = next;
        /* Leave space for every fixed-width TKEY, lock and chord. The seed
         * decoder below requires exactly the rest of the variable bytes. */
        size_t room = size - expected - 2;
        uint8_t sources[TK_TRACKS] = {0};
        for (unsigned i = 0; i < TK_TRACKS; ++i) {
            if (!(performance & (1u << i)))
                continue;
            TkPerformance row;
            size_t n = tk_performance_decode(&row, next, room);
            if (!n || !tk_follow_path_valid(sources, i, row.source))
                return false;
            sources[i] = row.source;
            next += n;
            room -= n;
        }
    }
    const uint8_t *first_track = next;
    TkTrackConfig config;
    for (uint8_t track = 0; track < TK_TRACKS; ++track) {
        if (!(mask & (1u << track)))
            continue;
        if (!tk_config_decode(&config, next, track_bytes) || (config.helpers & (1u << track)))
            return false;
        next += track_bytes;
    }
    uint8_t seen[(TK_TRACKS * TK_STEPS) / 8] = {0};
    for (unsigned i = 0; i < count; ++i, next += STEP_BYTES)
        if (seen_step(seen, read16(next)) || !valid_step(next))
            return false;
    const uint8_t *first_seed = next;
    const uint8_t *first_chord = data + size - chords * TK_PATTERN_CHORD_BYTES;
    memset(seen, 0, sizeof seen);
    TkPatternSeed entry;
    for (unsigned i = 0; i < seeds; ++i) {
        next = decode_seed(&entry, next, first_chord);
        if (!next || seen_step(seen, entry.index) || !tk_seed_valid(&entry.seed))
            return false;
    }
    if (next != first_chord)
        return false;
    int previous = -1;
    for (unsigned i = 0; i < chords; ++i, next += TK_PATTERN_CHORD_BYTES) {
        TkPatternChord chord;
        if (!decode_chord(&chord, next) || chord.step <= previous)
            return false;
        previous = chord.step;
    }
    /* Validate the entire record before exposing any of it to playback. */
    memset(pattern, 0, sizeof *pattern);
    next = first_track;
    for (uint8_t track = 0; track < TK_TRACKS; ++track) {
        if (!(mask & (1u << track))) {
            pattern->tracks[track] = tk_track_defaults();
            continue;
        }
        tk_config_decode(&pattern->tracks[track], next, track_bytes);
        next += track_bytes;
    }
    if (performance) {
        const uint8_t *row = first_performance;
        for (unsigned i = 0; i < TK_TRACKS; ++i)
            if (performance & (1u << i))
                row += tk_performance_decode(&pattern->tracks[i].performance, row,
                                             (size_t)(first_track - row));
    }
    for (unsigned i = 0; i < count; ++i, next += STEP_BYTES)
        read_step(&pattern->steps[i], next);
    next = first_seed;
    for (unsigned i = 0; i < seeds; ++i)
        next = decode_seed(&pattern->seeds[i], next, first_chord);
    pattern->net = net;
    pattern->split = split;
    pattern->chord_count = (uint8_t)chords;
    for (unsigned i = 0; i < chords; ++i, next += TK_PATTERN_CHORD_BYTES)
        decode_chord(&pattern->chords[i], next);
    return true;
}
