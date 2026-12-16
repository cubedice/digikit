#include "live-chord.h"
#include "track-memory.h"

static const TkKey *root_key(const TkState *s)
{
    for (unsigned i = s->key_count; i; --i) {
        const TkKey *k = &s->keys[i - 1];
        if (!k->tone && !k->stolen && k->source != TK_SEQUENCER)
            return k;
    }
    return NULL;
}

static TkRecipe voiced(const TkState *s, const TkKey *root)
{
    TkRecipe r = tk_row_chord(s, root);
    if (r.count)
        return r;
    if (s->params.chord == TK_CHORD_BUILD)
        return tk_held_build(s, root->pitch);
    if (s->params.chord == TK_CHORD_USER)
        return s->user;
    if (tk_fixed_chord_recipe(&s->params, root->pitch, &r))
        return r;
    return (TkRecipe){.count = 1};
}

/* A single bounded key, with the source's currently sounding inversion. Only
 * the chord crosses the link. The destination owns timing, strum and ARP. */
bool tk_follow_chord(TkState *dst, const TkState *src, bool held)
{
    const TkKey *root = src ? root_key(src) : NULL;
    if (!root || (!held && dst->key_count))
        return false;
    const TkPerformance *p = &dst->performance;
    TkRecipe r = voiced(src, root);
    if (!r.count)
        return false;
    unsigned start = 0, count = 1;
    int pitch = root->pitch + 12 * p->transpose;
    if (p->role == TK_FOLLOW_FIFTH)
        pitch += 7;
    else if (p->role != TK_FOLLOW_ROOT) {
        if (p->role == TK_FOLLOW_UPPER)
            start = r.count > 1;
        if (p->role == TK_FOLLOW_FULL || p->role == TK_FOLLOW_UPPER)
            count = r.count - start;
        else if (p->role == TK_FOLLOW_HIGH)
            start = r.count - 1;
        else if (p->role >= TK_FOLLOW_SECOND)
            start = (p->role - TK_FOLLOW_SECOND + 1u) % r.count;
        pitch += r.notes[start].interval;
    }
    TkChordMemory memory = {.count = 1};
    for (unsigned i = 1; i < count && memory.count < TK_BUILD_NOTES; ++i) {
        int interval = r.notes[start + i].interval - r.notes[start].interval;
        if (interval > memory.intervals[memory.count - 1] && interval <= 127)
            memory.intervals[memory.count++] = (int8_t)interval;
    }
    if (pitch < 0 || pitch > 127)
        return false;
    uint8_t velocity = p->gain ? p->gain : root->velocity;
    if (held) {
        TkKey *key = &dst->keys[0];
        if (key->pitch == pitch && key->velocity == velocity &&
            tk_bytes_equal(&key->memory, &memory, sizeof memory))
            return true;
        if (p->legato) {
            key->velocity = velocity;
            key->pitch = (uint8_t)pitch;
            key->memory.count = 0;
            tk_revoice_progression(dst, 12, &memory);
            return true;
        }
        tk_clear_source(dst, TK_PANEL, TK_FOLLOW_CHANNEL);
    }
    dst->params.chord = TK_CHORD_BUILD;
    tk_set_memory(dst, &memory);
    return tk_press(dst, TK_PANEL, TK_FOLLOW_CHANNEL, 0, pitch, velocity);
}

/* The two rows share a tonic. The lower row always chooses scale degrees.
 * The upper row can instead climb the last chord from its own root. */
int tk_split_note(const TkState *s, uint8_t last, uint8_t base, uint8_t pad)
{
    uint8_t key = s->build.key ? s->build.key : 1;
    unsigned tonic = (key - 1u) % 12u;
    uint16_t mask = tk_build_scale(key);
    if (pad < 8 && s->performance.split == TK_SPLIT_CHORD) {
        const TkKey *held = root_key(s);
        uint8_t pitch = held ? held->pitch : last < 128 ? last : (uint8_t)(60 + tonic);
        TkRecipe r = held              ? tk_held_build(s, pitch)
                     : s->memory.count ? tk_memory_chord(&s->memory, pitch, TK_BUILD_NOTES)
                                       : tk_build_chord(s->build, pitch, TK_BUILD_NOTES);
        tonic = pitch % 12u;
        mask = tk_recipe_classes(&r);
    } else
        mask = ((mask >> tonic) | (mask << (12 - tonic))) & 0xfffu;
    if (!mask)
        return -1;
    unsigned degree = pad % 8u;
    int start = base + (int)tonic + (pad < 8 ? 12 : 0);
    for (int i = start; i <= 127; ++i)
        if ((mask & (1u << ((i - start) % 12))) && !degree--)
            return i;
    return -1;
}

/* Temporary alterations retain the recalled register. Keep the root and
 * identifying third when the seventh and ninth need the fourth voice. */
static void insert(TkChordMemory *m, int interval)
{
    if (interval < -127 || interval > 127 || m->count == TK_BUILD_NOTES)
        return;
    unsigned i = 0;
    while (i < m->count && m->intervals[i] < interval)
        ++i;
    if (i < m->count && m->intervals[i] == interval)
        return;
    for (unsigned j = m->count; j > i; --j)
        m->intervals[j] = m->intervals[j - 1];
    m->intervals[i] = (int8_t)interval;
    ++m->count;
}

TkChordMemory tk_variant(const TkChordMemory *slot, uint8_t type, uint8_t extension, int inversion)
{
    TkChordMemory m = {0};
    for (unsigned i = 0; i < slot->count; ++i) {
        int note = slot->intervals[i], pc = (note + 132) % 12;
        if (extension && (pc == 2 || pc >= 9 || (pc == 7 && extension == TK_BUILD_9)))
            continue;
        if (type && pc >= 3 && pc <= 5)
            note += (type == TK_BUILD_MAJ ? 4 : type == TK_BUILD_SUS ? 5 : 3) - pc;
        if (type && (pc == 6 || pc == 7))
            note += (type == TK_BUILD_DIM ? 6 : 7) - pc;
        insert(&m, note);
    }
    if (extension) {
        if (extension == TK_BUILD_9)
            insert(&m, 10);
        insert(&m, extension == TK_BUILD_6    ? 9
                   : extension == TK_BUILD_7  ? 10
                   : extension == TK_BUILD_M7 ? 11
                                              : 14);
    }
    if (!m.count)
        return *slot;
    for (int i = inversion; i && m.count > 1; i += i > 0 ? -1 : 1) {
        int shift = i > 0 ? 12 : -12;
        unsigned j = i > 0 ? 0 : m.count - 1;
        int note = m.intervals[j] + shift;
        while ((i > 0 && note <= m.intervals[m.count - 1]) || (i < 0 && note >= m.intervals[0]))
            note += shift;
        if (note < -127 || note > 127)
            break;
        --m.count;
        for (; j < m.count; ++j)
            m.intervals[j] = m.intervals[j + 1];
        insert(&m, note);
    }
    return m;
}
