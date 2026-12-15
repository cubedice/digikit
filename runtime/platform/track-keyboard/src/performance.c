#include "performance-engine.h"

TkHit tk_performance_hit(const TkPerformance *p, unsigned step)
{
    /* A fixed rhythm, even across chords of different sizes. Missing upper
     * members play the top note. All presets inherit the player's velocity. */
    enum {
        R = TK_HIT_ROOT,
        B = TK_HIT_SECOND,
        C = TK_HIT_THIRD,
        D = TK_HIT_FOURTH,
        H = TK_HIT_TOP,
        A = TK_HIT_ALL,
        T = TK_HIT_TIE
    };
    static const uint8_t hits[TK_PATTERN_USER][16] = {
        [TK_PATTERN_BROKEN] = {R, T, B, C, H, T, C, B, R, T, C, B, H, T, B, C},
        [TK_PATTERN_POCKET] = {A, T, 0, A, 0, 0, H, T, 0, A, T, 0, B, 0, A, 0},
        [TK_PATTERN_PULSE] = {A, 0, A, 0, A, 0, A, 0, A, 0, A, 0, A, 0, A, 0},
        [TK_PATTERN_PICK] = {R, 0, H, B, R, 0, C, B, R, 0, H, B, R, 0, C, H},
        [TK_PATTERN_CASCADE] = {R, B, C, D, H, C, B, R, B, C, D, H, C, B, R, T},
        [TK_PATTERN_WALTZ] = {R, T, T, T, A, 0, A, 0, R, T, T, T, A, 0, A, 0},
        [TK_PATTERN_SKIP] = {0, 0, A, 0, 0, H, 0, 0, 0, 0, A, T, 0, 0, B, 0},
        [TK_PATTERN_BLOOM] = {R, T, T, T, TK_HIT_ADD2, T, T, T, TK_HIT_ADD3, T, T, T, TK_HIT_ADD4,
                              T, T, T},
    };
    unsigned i = (step - p->rotation) & 15u;
    if (p->pattern == TK_PATTERN_USER)
        return p->hit[i];
    return (TkHit){.action = p->pattern < TK_PATTERN_USER ? hits[p->pattern][i] : TK_HIT_REST};
}

static void sort(TkPitch *notes, uint8_t count)
{
    for (unsigned i = 1; i < count; ++i) {
        TkPitch pitch = notes[i];
        unsigned j = i;
        while (j && notes[j - 1].pitch > pitch.pitch) {
            notes[j] = notes[j - 1];
            --j;
        }
        notes[j] = pitch;
    }
}

uint8_t tk_performance_pitches(TkPitch *notes, uint8_t count, TkHit hit, int offset)
{
    if (!count || hit.action == TK_HIT_REST || hit.action == TK_HIT_TIE || tk_hit_add(hit.action) ||
        hit.action > TK_HIT_SIXTEENTH)
        return 0;
    sort(notes, count);
    if (hit.action != TK_HIT_ALL) {
        unsigned member = hit.action - TK_HIT_ROOT;
        if (hit.action >= TK_HIT_FIFTH)
            member = 4u + hit.action - TK_HIT_FIFTH;
        if (hit.action == TK_HIT_TOP || member >= count)
            member = count - 1u;
        notes[0] = notes[member];
        count = 1;
    }
    if (count > TK_BUILD_NOTES)
        count = TK_BUILD_NOTES;
    /* Move a whole voicing together at the MIDI boundaries. */
    while (notes[0].pitch + offset < 0)
        offset += 12;
    while (notes[count - 1].pitch + offset > 127)
        offset -= 12;
    for (unsigned i = 0; i < count; ++i) {
        notes[i].pitch = (uint8_t)(notes[i].pitch + offset);
        if (hit.velocity)
            notes[i].velocity = hit.velocity;
    }
    return count;
}

/* A chord seeds its own gesture. Replaying a captured voicing gets the same
 * attack regardless of block size, previously played notes or the arp RNG. */
static uint32_t random_word(uint32_t x)
{
    x ^= x >> 16;
    x *= UINT32_C(0x7feb352d);
    x ^= x >> 15;
    x *= UINT32_C(0x846ca68b);
    return x ^ (x >> 16);
}

uint8_t tk_prepare_sweep(const TkPerformance *p, TkPitch *notes, uint8_t count, uint8_t capacity)
{
    if (!count)
        return 0;
    sort(notes, count);
    if (p->style == TK_STYLE_HARP) {
        uint8_t original = count;
        for (unsigned layer = 1; layer <= p->span && count < capacity; ++layer)
            for (unsigned i = 0; i < original && count < capacity; ++i) {
                TkPitch pitch = notes[i];
                unsigned higher = pitch.pitch + 12 * layer;
                if (higher > 127)
                    break;
                unsigned j = 0;
                while (j < count && notes[j].pitch != higher)
                    ++j;
                if (j == count) {
                    pitch.pitch = (uint8_t)higher;
                    notes[count++] = pitch;
                }
            }
        sort(notes, count);
    } else if (p->style == TK_STYLE_ROLL) {
        uint32_t seed = notes[0].pitch + 1u;
        for (unsigned i = count; i > 1; --i) {
            seed = random_word(seed + notes[i - 1].pitch);
            unsigned j = seed % i;
            TkPitch swap = notes[i - 1];
            notes[i - 1] = notes[j];
            notes[j] = swap;
        }
    } else if (p->style == TK_STYLE_SLOP && p->velocity) {
        for (unsigned i = 0; i < count; ++i) {
            int scale = (int)(random_word(notes[i].pitch + 1u) % (2u * p->velocity + 1u));
            notes[i].velocity = (uint8_t)tk_clamp(notes[i].velocity + scale - p->velocity, 1, 127);
        }
    }
    return count;
}

uint32_t tk_sweep_delay(const TkState *s)
{
    unsigned i = s->strum_index;
    if (i <= s->free_notes || i >= s->direct_count || !s->params.strum_ms)
        return 0;
    unsigned gaps = s->direct_count - s->free_notes - 1u;
    uint32_t span = (uint32_t)s->params.strum_ms * 1000u;
    uint32_t due = (i - s->free_notes) * span / gaps;
    if (s->performance.style == TK_STYLE_SLOP && s->performance.jitter) {
        /* Leave the first note on the beat. Moving interior notes by less
         * than half a gap keeps them ordered, even at maximum jitter. */
        int scatter = (int)(random_word(s->direct[i].pitch + 257u) % 97u) - 48;
        if (i + 1u == s->direct_count && scatter > 0)
            scatter = -scatter;
        int delta = (int)(span / gaps * s->performance.jitter / 100u) * scatter / 100;
        due = (uint32_t)((int)due + delta);
    }
    return due;
}
