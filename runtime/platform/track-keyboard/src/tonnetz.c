#include "tonnetz.h"

/* Each edge exchanges major and minor. The same edge in reverse undoes the move. */
static const int8_t root_delta[] = {[TK_NET_P] = 0, [TK_NET_L] = 4, [TK_NET_R] = -3};

bool tk_net_move(uint8_t root, const TkChordMemory *v, uint8_t move, uint8_t *out_root,
                 TkChordMemory *out)
{
    *out_root = root;
    *out = *v;
    if (root >= 12 || move > TK_NET_R || !tk_valid_memory(v))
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

    *out_root = tk_net_pad_root(root, minor, move);
    *out = flipped;
    return true;
}

uint8_t tk_net_pad_root(uint8_t root, bool minor, uint8_t move)
{
    if (move > TK_NET_R)
        return root;
    int delta = root_delta[move];
    return (uint8_t)((root + 12 + (minor ? -delta : delta)) % 12);
}

TkNetTriangle tk_net_triangle(uint8_t root, const TkChordMemory *voicing)
{
    TkRecipe recipe = tk_memory_recipe(voicing);
    unsigned mask = tk_recipe_classes(&recipe);
    unsigned base = 1u | (1u << 7);
    unsigned triad = mask & (base | (1u << 3) | (1u << 4));
    return (TkNetTriangle){root, triad == (base | (1u << 4))   ? 1
                                 : triad == (base | (1u << 3)) ? -1
                                                               : 0};
}

TkNetCamera tk_net_camera(TkNetTriangle from, TkNetTriangle to)
{
    TkNetCamera camera = {.from = from, .to = to};
    if (!from.dir || !to.dir)
        return camera;
    /* A fifth moves (2,0), a major third (1,1). For interval n this
     * gives 7x + y = 2n modulo 24. Choose the closest copy on each row,
     * then compare the two triangle centres on an equilateral lattice.
     * Rows beyond +/-3 cannot beat the worst nearest distance (52). */
    int n = (to.root + 12 - from.root) % 12;
    int best = 1000;
    static const int8_t rows[] = {0, 1, -1, 2, -2, 3, -3};
    for (unsigned i = 0; i < sizeof rows; ++i) {
        int y = rows[i], x = (14 * n - 7 * y + 132) % 24 - 12;
        int height = 3 * y + to.dir - from.dir;
        int score = 3 * x * x + height * height;
        if (score < best) {
            camera.dx = (int8_t)x;
            camera.dy = (int8_t)y;
            best = score;
        }
    }
    camera.motion = best == 0    ? TK_NET_STILL
                    : best == 4  ? TK_NET_FOLD
                    : best == 12 ? TK_NET_PAN
                                 : TK_NET_ZOOM;
    return camera;
}

/* Sample the final part of the sounding chord. Keep at least a third
 * of short chords still, and never rewind the camera on a tempo cut. */
bool tk_net_camera_advance(TkNetCamera *camera, unsigned duration_ms, unsigned remaining_ms)
{
    unsigned window = camera->motion == TK_NET_ZOOM ? 360u : 210u;
    if (window > duration_ms * 2 / 3)
        window = duration_ms * 2 / 3;
    if (!camera->motion || window < 50 || remaining_ms >= window)
        return false;
    unsigned frame = (window - remaining_ms) * 16 / window;
    if (frame <= camera->frame)
        return false;
    camera->frame = (uint8_t)frame;
    return true;
}

/* Use the established pairs first, including maj7 ↔ m7.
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
