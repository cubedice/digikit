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
