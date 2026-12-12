#include "tonnetz.h"

/* Each edge exchanges major and minor. The same edge in reverse undoes the move. */
static const int8_t root_delta[] = {[TK_NET_P] = 0, [TK_NET_L] = 4, [TK_NET_R] = -3};

static bool walk(uint8_t root, const TkChordMemory *v, uint8_t from_major, uint8_t from_minor,
                 unsigned distance, uint8_t *out_root, TkChordMemory *out)
{
    *out_root = root;
    *out = *v;
    if (root >= 12 || !tk_valid_memory(v))
        return false;

    /* Work from intervals even when the third is below the root. Move just
     * the third and (for maj7/m7) seventh in place to preserve the inversion. */
    TkChordMemory flipped = *v;
    unsigned classes = 0;
    for (uint8_t i = 0; i < v->count; ++i) {
        unsigned note = (v->intervals[i] + 132) % 12;
        classes |= 1u << note;
        if (note == 4 || note == 11)
            --flipped.intervals[i];
        if (note == 3 || note == 10)
            ++flipped.intervals[i];
    }
    bool minor = (classes & (1u << 3)) != 0;
    unsigned triad = 1u | (1u << (minor ? 3 : 4)) | (1u << 7);
    if (classes != triad && classes != (triad | (1u << 2)) &&
        classes != (triad | (1u << (minor ? 10 : 11))))
        return false;

    int next = root;
    for (unsigned i = 0; i < distance; ++i) {
        next += minor ? -root_delta[from_minor] : root_delta[from_major];
        minor = !minor;
    }
    *out_root = (uint8_t)((next + 24) % 12);
    if (distance & 1u)
        *out = flipped;
    return true;
}

bool tk_net_move(uint8_t root, const TkChordMemory *v, uint8_t move, uint8_t *out_root,
                 TkChordMemory *out)
{
    if (move > TK_NET_R) {
        *out_root = root;
        *out = *v;
        return false;
    }
    return walk(root, v, move, move, 1, out_root, out);
}

uint8_t tk_net_pad_root(uint8_t root, bool minor, uint8_t move)
{
    if (move > TK_NET_R)
        return root;
    int delta = root_delta[move];
    return (uint8_t)((root + 12 + (minor ? -delta : delta)) % 12);
}

/* Explicit pad presses can resolve chords that automatic modulation must
 * leave untouched. Use the established pairs first, including maj7 ↔ m7.
 * For a 6, dominant 7 or 9, move just the third in its original register.
 * A voicing without a clear third or with an altered fifth gets a triad
 * on the other side. A lone minor third puts the original on the minor side. */
TkNetPads tk_net_pads(const TkChordMemory *voicing)
{
    if (!tk_valid_memory(voicing))
        return (TkNetPads){0};
    unsigned classes = 0;
    for (unsigned i = 0; i < voicing->count; ++i)
        classes |= 1u << ((voicing->intervals[i] + 132) % 12);
    unsigned thirds = classes & ((1u << 3) | (1u << 4));
    bool minor = thirds == (1u << 3);
    TkNetPads pads = {.minor = minor};
    uint8_t unused;
    if (tk_net_move(0, voicing, TK_NET_P, &unused, &pads.other))
        return pads;
    if ((classes & 1u) && (minor || thirds == (1u << 4)) && !(classes & ((1u << 6) | (1u << 8)))) {
        for (unsigned i = 0; i < pads.other.count; ++i) {
            int interval = pads.other.intervals[i];
            if ((interval + 132) % 12 == (minor ? 3 : 4))
                pads.other.intervals[i] = (int8_t)(interval + (minor ? 1 : -1));
        }
    } else {
        pads.other = (TkChordMemory){3, {0, minor ? 4 : 3, 7}};
    }
    return pads;
}

bool tk_net_shift(uint8_t root, const TkChordMemory *v, uint8_t path, int8_t offset,
                  uint8_t *out_root, TkChordMemory *out)
{
    /* Two edges return to the same quality a fifth, major third or minor third
     * away. Swap their order to go in the opposite direction. */
    static const uint8_t edges[][2] = {
        [TK_NET_5TH] = {TK_NET_L, TK_NET_R},
        [TK_NET_MAJ3] = {TK_NET_L, TK_NET_P},
        [TK_NET_MIN3] = {TK_NET_P, TK_NET_R},
    };
    unsigned distance = offset < 0 ? -offset : offset;
    if (path > TK_NET_MIN3 || distance > (path == TK_NET_MAJ3 ? 3u : 4u)) {
        *out_root = root;
        *out = *v;
        return false;
    }
    const uint8_t *pair = edges[path];
    return walk(root, v, pair[offset < 0], pair[offset >= 0], distance, out_root, out);
}
