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
    TkNetTriangle from = tk_net_triangle(root, &start);
    assert(from.dir == (minor ? -1 : 1));
    /* P/L/R from C land on Cm, Em, Am. From Cm they land on C, Ab, Eb. */
    static const uint8_t manual[][3] = {{0, 4, 9}, {0, 8, 3}};
    for (uint8_t move = TK_NET_P; move <= TK_NET_R; ++move) {
        TkChordMemory v = start;
        uint8_t next = root;
        assert(tk_net_move(next, &v, move, &next, &v));
        assert(next == (root + manual[minor][move]) % 12);
        assert(next == tk_net_pad_root(root, pads.minor, move));
        TkNetCamera camera = tk_net_camera(from, tk_net_triangle(next, &v));
        assert(camera.motion == TK_NET_FOLD);
        assert(camera.dx == (move == TK_NET_P ? 0 : move == TK_NET_L ? from.dir : -from.dir));
        assert(camera.dy == (move == TK_NET_P ? 0 : from.dir));
        assert(!memcmp(&v, &other, sizeof v));
        assert(tk_net_move(next, &v, move, &next, &v));
        assert(next == root && !memcmp(&v, &start, sizeof v));
    }
}

static void camera_paths(void)
{
    /* Check the chosen copy against an independent search across the
     * repeated lattice for all 24 x 24 possible triad transitions. */
    for (int a = 0; a < 24; ++a)
        for (int b = 0; b < 24; ++b) {
            TkNetTriangle from = {a % 12, a < 12 ? 1 : -1};
            TkNetTriangle to = {b % 12, b < 12 ? 1 : -1};
            TkNetCamera camera = tk_net_camera(from, to);
            int x = camera.dx, y = camera.dy;
            assert((x - y) % 2 == 0);
            assert((from.root + 7 * ((x - y) / 2) + 4 * y + 120) % 12 == to.root);
            int h = 3 * y + to.dir - from.dir;
            int distance = 3 * x * x + h * h;
            for (int row = -5; row <= 5; ++row)
                for (int fifth = -6; fifth <= 6; ++fifth) {
                    if ((from.root + 7 * fifth + 4 * row + 120) % 12 != to.root)
                        continue;
                    int dx = 2 * fifth + row, dy = 3 * row + to.dir - from.dir;
                    assert(distance <= 3 * dx * dx + dy * dy);
                }
        }
    TkNetTriangle c = {0, 1};
    TkChordMemory seventh = net_voicing(false, TK_BUILD_M7, 1);
    assert(tk_net_camera(c, tk_net_triangle(0, &seventh)).motion == TK_NET_STILL);
    assert(tk_net_camera(c, (TkNetTriangle){7, 1}).motion == TK_NET_PAN);
    TkNetCamera jump = tk_net_camera(c, (TkNetTriangle){6, -1});
    assert(jump.motion == TK_NET_ZOOM && jump.dx == -2 && jump.dy == 2);
    assert(!tk_net_camera_advance(&jump, 2000, 500));
    assert(tk_net_camera_advance(&jump, 2000, 180) && jump.frame == 8);
    assert(!tk_net_camera_advance(&jump, 4000, 360) && jump.frame == 8);
    assert(tk_net_camera_advance(&jump, 2000, 12) && jump.frame == 15);
    jump.frame = 0;
    assert(!tk_net_camera_advance(&jump, 50, 10));
    assert(tk_net_camera_advance(&jump, 150, 50) && jump.frame == 8);
}

static void test_tonnetz(void)
{
    camera_paths();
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
    assert(tk_net_move(root, &v, TK_NET_R, &root, &v));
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
        assert(tk_net_triangle(6, chord).dir == (i == 0 ? 1 : i == 1 ? -1 : 0));
        assert(!tk_net_move(6, chord, TK_NET_R, &root, &v));
        assert(root == 6 && !memcmp(&v, chord, sizeof v));
    }
}
