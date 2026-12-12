#include "../src/tonnetz.h"

#include <assert.h>
#include <string.h>

static TkChordMemory net_voicing(bool minor, uint8_t extension, int8_t inversion)
{
    TkBuild shape = {.type = minor ? TK_BUILD_MIN : TK_BUILD_MAJ,
                     .extension = minor && extension == TK_BUILD_M7 ? TK_BUILD_7 : extension,
                     .inversion = inversion};
    TkRecipe notes = tk_build_chord(shape, 60, TK_BUILD_NOTES);
    TkChordMemory v = {.count = notes.count};
    for (uint8_t i = 0; i < v.count; ++i)
        v.intervals[i] = notes.notes[i].interval;
    return v;
}

static void net_neighbours(uint8_t root, bool minor, uint8_t extension, int8_t inversion)
{
    const TkChordMemory start = net_voicing(minor, extension, inversion);
    const TkChordMemory other = net_voicing(!minor, extension, inversion);
    const TkNetPads pads = tk_net_pads(&start);
    assert(pads.minor == minor && !memcmp(&pads.other, &other, sizeof other));
    /* P/L/R from C land on Cm, Em, Am. From Cm they land on C, Ab, Eb. */
    static const uint8_t manual[][3] = {{0, 4, 9}, {0, 8, 3}};
    for (uint8_t move = TK_NET_P; move <= TK_NET_R; ++move) {
        TkChordMemory v = start;
        uint8_t next = root;
        assert(tk_net_move(next, &v, move, &next, &v));
        assert(next == (root + manual[minor][move]) % 12);
        assert(next == tk_net_pad_root(root, pads.minor, move));
        assert(!memcmp(&v, &other, sizeof v));
        assert(tk_net_move(next, &v, move, &next, &v));
        assert(next == root && !memcmp(&v, &start, sizeof v));
    }

    /* Expected roots around C and Cm, read from left to right on each path.
     * The shorter six-chord cycle has just seven positions, with the ends equal. */
    static const uint8_t roots[][2][9] = {
        [TK_NET_5TH] = {{10, 2, 5, 9, 0, 4, 7, 11, 2}, {10, 1, 5, 8, 0, 3, 7, 10, 2}},
        [TK_NET_MAJ3] = {{8, 8, 0, 0, 4, 4, 8}, {4, 8, 8, 0, 0, 4, 4}},
        [TK_NET_MIN3] = {{6, 6, 9, 9, 0, 0, 3, 3, 6}, {6, 9, 9, 0, 0, 3, 3, 6, 6}},
    };
    for (uint8_t path = TK_NET_5TH; path <= TK_NET_MIN3; ++path) {
        int radius = path == TK_NET_MAJ3 ? 3 : 4;
        for (int8_t pos = -radius; pos <= radius; ++pos) {
            TkChordMemory v;
            uint8_t next;
            assert(tk_net_shift(root, &start, path, pos, &next, &v));
            assert(next == (root + roots[path][minor][pos + radius]) % 12);
            assert(!memcmp(&v, pos % 2 ? &other : &start, sizeof v));
            assert(tk_net_shift(next, &v, path, -pos, &next, &v));
            assert(next == root && !memcmp(&v, &start, sizeof v));
        }
    }
}

static void test_tonnetz(void)
{
    for (uint8_t root = 0; root < 12; ++root)
        for (int8_t inv = -TK_BUILD_MAX_INV; inv <= TK_BUILD_MAX_INV; ++inv)
            for (uint8_t minor = 0; minor < 2; ++minor) {
                net_neighbours(root, minor, TK_BUILD_TRI, inv);
                net_neighbours(root, minor, TK_BUILD_M7, inv);
                net_neighbours(root, minor, TK_BUILD_ADD9, inv);
            }

    /* A played spread voicing is not necessarily one of the editor's inversions. */
    TkChordMemory v = {4, {-13, -5, 0, 16}};
    uint8_t root = 0;
    assert(tk_net_shift(root, &v, TK_NET_5TH, -1, &root, &v));
    assert(root == 9 && !memcmp(v.intervals, (int8_t[]){-14, -5, 0, 15}, 4));

    static const TkChordMemory hold[] = {
        {4, {0, 4, 7, 10}},  /* Dominant seventh. */
        {4, {-1, 0, 3, 7}},  /* Minor with a major seventh. */
        {3, {0, 5, 7}},      /* Suspended. */
        {3, {0, 3, 6}},      /* Diminished. */
        {4, {0, 3, 10, 14}}, /* Ninth without fifth. */
        {3, {-5, 0, 13}},    /* Unrecognised voicing. */
        {2, {0, 7}},         /* Missing third. */
    };
    for (unsigned i = 0; i < sizeof hold / sizeof hold[0]; ++i) {
        const TkChordMemory *chord = &hold[i];
        assert(!tk_net_move(6, chord, TK_NET_R, &root, &v));
        assert(root == 6 && !memcmp(&v, chord, sizeof v));
        assert(!tk_net_shift(2, chord, TK_NET_5TH, 2, &root, &v));
        assert(root == 2 && !memcmp(&v, chord, sizeof v));
    }
}
